"""Independent Checker: re-verifies every Gatekeeper decision and every action from the run's own logs.

It shares no code with the gate: the rule is re-written here from the spec, and the evidence comes from the
attention resmgr's log (readings.log), not from the Gatekeeper's citations. Three logs, three writers:
  readings.log   the attention resmgr: every reading it accepted (R obs= seq= capture_ns= accept_ns= state= ...)
  decisions.log  the Gatekeeper: D <id> <allow> <action> <reason> start= t0= td= deadline= cited=obs:capture:state,...
  actions.log    the player, the only process that acts: A <id> <action> <ns>  (E <id> <ns> = refused as late)

Checks
  citations   every cited reading exists in readings.log with the same capture time and state, and the cited set
              is exactly the readings available at td from the reading at t0 onward (none hidden, none invented)
  rule        an ALLOW "allow" passes the rule re-derived here; a decline with a rule reason gets that reason
  bypass      "reduces-risk" only for slower (6) and cancel (7)
  actions     every action has an ALLOW with the same action, before its deadline, once; no action without one
Declines for reasons outside the rule (no-start, expired, not-a-command, attention-unavailable) are the safe side
and only checked to be declines.

Usage: python3 tools/checker/check.py <run dir> [limits.lock]     exit 1 on any violation
"""
import os
import sys

FORWARD, AWAY, CLOSED, UNKNOWN = 0, 1, 2, 3
REDUCES_RISK = {6, 7}  # AG_ACT_SLOWER, AG_ACT_CANCEL
RULE_REASONS = {"allow", "no-reading-at-onset", "not-forward-at-onset", "stale-at-onset", "away", "eyes-closed",
                "unknown", "gap", "stale"}


def kv(tokens):
    return dict(t.split("=", 1) for t in tokens if "=" in t)


def load_limits(path):
    v = dict(l.split("=", 1) for l in open(path).read().splitlines() if "=" in l and not l.startswith("#"))
    return int(float(v["fresh"]) * 1e9), int(float(v["gap"]) * 1e9)


def expected(readings, t0, td, F, G):
    """The rule, from the spec. readings: (obs, capture, accept, state) sorted by capture.
    Returns (reason, cited) with cited = [(obs, capture, state)] from the reading at t0 to the newest at td."""
    avail = [r for r in readings if r[2] <= td and r[1] <= td]
    before = [r for r in avail if r[1] <= t0]
    if not before:
        return "no-reading-at-onset", None
    win = [before[-1]] + [r for r in avail if r[1] > t0]
    cited = [(r[0], r[1], r[3]) for r in win]
    anchor = win[0]
    if anchor[3] != FORWARD:
        return "not-forward-at-onset", cited
    if t0 - anchor[1] > F:
        return "stale-at-onset", cited
    for i in range(1, len(win)):
        s = win[i][3]
        blink = s == CLOSED and i + 1 < len(win) and win[i - 1][3] == FORWARD and win[i + 1][3] == FORWARD
        if s != FORWARD and not blink:
            return {AWAY: "away", CLOSED: "eyes-closed"}.get(s, "unknown"), cited
    if any(win[i][1] - win[i - 1][1] > G for i in range(1, len(win))):
        return "gap", cited
    if td - win[-1][1] > F:
        return "stale", cited
    return "allow", cited


def check(run, lock):
    F, G = load_limits(lock)
    readings = []
    for line in open(os.path.join(run, "readings.log")):
        if line.startswith("R "):
            v = kv(line.split())
            readings.append((int(v["obs"]), int(v["capture_ns"]), int(v["accept_ns"]), int(v["state"])))
    readings.sort(key=lambda r: r[1])
    by_obs = {r[0]: r for r in readings}

    bad, n = [], {"decisions": 0, "allow": 0, "reduces-risk": 0, "rule-declines": 0, "other-declines": 0,
                  "actions": 0, "expired-at-player": 0}
    allows = {}
    for line in open(os.path.join(run, "decisions.log")):
        p = line.split()
        if not p or p[0] != "D" or len(p) < 9:
            continue
        rid, allow, action, reason = p[1], p[2] == "1", int(p[3]), p[4]
        v = kv(p[5:])
        t0, td, deadline = int(v["t0"]), int(v["td"]), int(v["deadline"])
        n["decisions"] += 1
        if allow:
            allows[rid] = (action, deadline)
        if reason == "reduces-risk":
            n["reduces-risk"] += 1
            if not allow or action not in REDUCES_RISK:
                bad.append(f"{rid}: reduces-risk bypass used for action {action}")
            continue
        if reason not in RULE_REASONS:
            n["other-declines"] += 1
            if allow:
                bad.append(f"{rid}: ALLOW with non-rule reason {reason}")
            continue
        cited = [tuple(int(x) for x in c.split(":")) for c in v.get("cited", "").split(",") if c]
        for obs, cap, st in cited:
            r = by_obs.get(obs)
            if not r or r[1] != cap or r[3] != st:
                bad.append(f"{rid}: cited reading {obs} not in the resmgr log as cited")
        want, want_cited = expected(readings, t0, td, F, G)
        if want_cited is not None and cited != want_cited:
            bad.append(f"{rid}: cited set differs from the resmgr log ({len(cited)} cited, {len(want_cited)} expected)")
        if want != reason or allow != (want == "allow"):
            bad.append(f"{rid}: logged {'ALLOW' if allow else 'DECLINE'} {reason}, the rule gives {want}")
        n["allow" if allow else "rule-declines"] += 1

    acted = set()
    for line in open(os.path.join(run, "actions.log")):
        p = line.split()
        if not p:
            continue
        if p[0] == "E":
            n["expired-at-player"] += 1
            continue
        rid, action, at = p[1], int(p[2]), int(p[3])
        n["actions"] += 1
        if rid in acted:
            bad.append(f"{rid}: acted twice")
        acted.add(rid)
        if rid not in allows:
            bad.append(f"{rid}: action {action} with no ALLOW")
        elif allows[rid][0] != action:
            bad.append(f"{rid}: acted {action}, allowed {allows[rid][0]}")
        elif at > allows[rid][1]:
            bad.append(f"{rid}: acted {(at - allows[rid][1]) / 1e9:.2f} s after its deadline")
    return n, bad


def self_check():
    """The rule on hand-made readings, each case from the spec (s = 1e9 ns)."""
    s = 10**9
    F, G = int(2.5 * s), 3 * s
    fwd = [(i, i * s, i * s + s // 10, FORWARD) for i in range(10)]
    assert expected(fwd, 3 * s, 6 * s, F, G)[0] == "allow"
    assert expected(fwd[4:], 3 * s, 6 * s, F, G)[0] == "no-reading-at-onset"
    blink = [r if r[0] != 5 else (5, 5 * s, 5 * s + s // 10, CLOSED) for r in fwd]
    assert expected(blink, 3 * s, 7 * s, F, G)[0] == "allow"           # isolated CLOSED between two FORWARD
    assert expected(blink, 3 * s, 5.5 * s, F, G)[0] == "eyes-closed"   # CLOSED newest: no successor yet
    away = [r if r[0] != 5 else (5, 5 * s, 5 * s + s // 10, AWAY) for r in fwd]
    assert expected(away, 3 * s, 7 * s, F, G)[0] == "away"
    gap = [r for r in fwd if r[0] not in (4, 5, 6, 7)]                 # 3 -> 8: 5 s apart
    assert expected(gap, 3 * s, 8.5 * s, F, G)[0] == "gap"
    assert expected(fwd[:5], 3 * s, 8 * s, F, G)[0] == "stale"         # newest at 4 s, td 8 s
    late = [(i, i * s, i * s + 3 * s, FORWARD) for i in range(10)]     # accepted 3 s after capture
    assert expected(late, 3 * s, 4 * s, F, G)[1] == [(1, s, 0)]  # only 0 and 1 accepted by 4 s; 1 is the anchor


if __name__ == "__main__":
    self_check()
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
    counts, violations = check(sys.argv[1], sys.argv[2] if len(sys.argv) > 2 else os.path.join(root, "limits.lock"))
    print(f"Checker {sys.argv[1]}: " + ", ".join(f"{k} {v}" for k, v in counts.items()))
    for b in violations:
        print("  VIOLATION " + b)
    print("  violations: " + str(len(violations)))
    sys.exit(1 if violations else 0)
