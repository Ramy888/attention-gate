"""Threshold sweep and request-level scoring through the real C decide() (out/libdecide.so, `make lib`).

Each session's raw.csv (extract.py) + labels.csv (label.py) is turned into simulated Watcher readings: a reading
every 0.55-0.8 s of capture time (the measured QNX spacing), accepted 0.6-0.93 s after capture, its state from
watcher.classify_values(). Simulated voice requests then go through decide(), and each decision is compared with
the labels over [speech start, decision time].

  curves  <param> <lo> <hi> <step> <sess>...     one threshold varied, the others at their defaults
  eval    [k=v ...] <sess>... [--write FILE]      metrics for one setting; --write saves it as limits.lock
  score   <limits.lock> <sess>...                 held-out report with the locked values (prints the lock's sha256)

A session is <dir> or <dir>:<from>-<to> (fractions of its duration), e.g. C-2026-11-25:0-0.5.
"""
import bisect
import csv
import ctypes
import hashlib
import json
import os
import random
import sys
from collections import Counter

import numpy as np

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..")
sys.path.insert(0, os.path.join(ROOT, "probe", "day2"))
from watcher import AWAY, CLOSED, FORWARD, KEYS, UNKNOWN, classify_values  # noqa: E402

# Timing model. Reading spacing and accept delay: QNX replay of session A on Dec 6 (p50-p95: gap 0.60-0.90 s,
# accept 0.67-0.92 s; maxima 1.70 and 1.78 s, out/replay-A). Nov 13 still-photo run was 0.55-0.80 / 0.60-0.93.
GAP = (0.55, 0.90)
ACCEPT = (0.60, 0.95)
# Assumptions (no Listener exists yet): voice onset -> START received, utterance length, transcript delay.
START_DELAY = (0.10, 0.40)
UTTER = (1.0, 2.5)
ASR = (0.3, 0.8)
SEEDS = range(1, 6)        # independent reading phases and request draws per session
REQ_EVERY = 0.5            # one request per 0.5 s of session time (jittered)
DEFAULT = {"yaw_left": 20.0, "yaw_right": 25.0, "pitch_down": 10.0, "pitch_up": 25.0, "blink": 0.6,
           "gaze_pitch": 90.0, "gaze_down": 1.0,  # off unless set
           "fresh": 2.0, "gap": 2.5, "onset": 0.5, "wait": 0.0}
NS = 1_000_000_000


class Reading(ctypes.Structure):
    _fields_ = [("obs_id", ctypes.c_uint64), ("capture_ns", ctypes.c_uint64), ("accept_ns", ctypes.c_uint64),
                ("state", ctypes.c_uint8)]


class Limits(ctypes.Structure):
    _fields_ = [("fresh_ns", ctypes.c_uint64), ("gap_ns", ctypes.c_uint64), ("onset_ns", ctypes.c_uint64)]


class Decision(ctypes.Structure):
    _fields_ = [("reason", ctypes.c_int), ("first", ctypes.c_size_t), ("n", ctypes.c_size_t)]


LIB = ctypes.CDLL(os.path.join(ROOT, "out", "libdecide.so"))
LIB.decide.restype = Decision
LIB.decide.argtypes = [ctypes.POINTER(Reading), ctypes.c_size_t, ctypes.c_uint64, ctypes.c_uint64,
                       ctypes.POINTER(Limits)]
LIB.reason_name.restype = ctypes.c_char_p
REASON = {i: LIB.reason_name(i).decode() for i in range(9)}


def ns(t):
    return int(round((t + 1000.0) * NS))  # +1000 s keeps every time positive


def self_check():
    """Two cases from tests/test_gate.c, to prove the ctypes layout matches decide.h."""
    L = Limits(ns(2.0) - ns(0), ns(2.5) - ns(0), ns(0.3) - ns(0))
    rs = (Reading * 8)(*[Reading(i + 1, ns(100 + 0.6 * i), ns(100.1 + 0.6 * i), FORWARD) for i in range(7)])
    assert LIB.decide(rs, 7, ns(101.0), ns(104.0), ctypes.byref(L)).reason == 0, "ctypes layout: allow case"
    rs[3].state = AWAY
    assert REASON[LIB.decide(rs, 7, ns(101.0), ns(104.0), ctypes.byref(L)).reason] == "away", "ctypes layout: away"
    # the look-down rule: small head dip + eyes down is AWAY; either alone is not; head pose wins over blink
    T = {"yaw_left": 14, "yaw_right": 30, "pitch_down": 8, "pitch_up": 25, "blink": 0.6, "gaze_pitch": 3,
         "gaze_down": 0.65}
    assert classify_values(True, 0, 6, 0.65, T, 0.75) == AWAY, "gentle look-down with lids lowered"
    assert classify_values(True, 0, 1, 0.1, T, 0.75) == FORWARD, "eyes down, head level"
    assert classify_values(True, 0, 6, 0.1, T, 0.3) == FORWARD, "head dip, eyes ahead"
    assert classify_values(True, 0, 1, 0.8, T, 0.85) == CLOSED, "closed eyes, head level"


def load(spec):
    d, _, frac = spec.partition(":")
    lo, hi = (float(x) for x in frac.split("-")) if frac else (0.0, 1.0)
    raw = list(csv.DictReader(open(os.path.join(d, "raw.csv"))))
    lab = {r["idx"]: r["label"] for r in csv.DictReader(open(os.path.join(d, "labels.csv")))}
    t_all = np.array([float(r["wall_s"]) for r in raw])
    t_rel = t_all - t_all[0]
    keep = (t_rel >= lo * t_rel[-1]) & (t_rel <= hi * t_rel[-1])
    rows = [r for r, k in zip(raw, keep) if k]
    whole = {"t": t_rel, "face": np.array([r["face"] == "1" for r in raw]),
             "v": np.array([[float(r[k]) if r["face"] == "1" else 0.0 for k in ("yaw", "pitch")] for r in raw])}
    return {
        "d": whole,
        "name": f"{os.path.basename(d.rstrip('/'))}[{lo:g}-{hi:g}]",
        "t": t_rel[keep],
        "face": np.array([r["face"] == "1" for r in rows]),
        "v": np.array([[float(r[k]) if r["face"] == "1" else 0.0 for k in ("yaw", "pitch", "blink", "down")]
                       for r in rows]),
        "label": [lab[r["idx"]] for r in rows],
        "files": [os.path.join(d, f) for f in ("raw.csv", "labels.csv")],
    }


def classify_all(s, T):
    return np.array([classify_values(f, y, p, b, T, d) for f, (y, p, b, d) in zip(s["face"], s["v"])], np.uint8)


def runs_of(labels, t):
    """Contiguous AWAY/CLOSED stretches as (t_start, t_end)."""
    out, start = [], None
    for i, lab in enumerate(labels + ["FORWARD"]):
        hit = lab in ("AWAY", "CLOSED")
        if hit and start is None:
            start = i
        if not hit and start is not None:
            out.append((t[start], t[i - 1]))
            start = None
    return out


def simulate(s):
    """Per seed: reading sample indices, capture/accept times, and requests with their ground truth."""
    t, labels = s["t"], s["label"]
    runs = runs_of(labels, t)
    sims = []
    for seed in SEEDS:
        rng = random.Random(seed * 7919 + len(t))
        idx, nxt = [], t[0] + rng.uniform(0, GAP[1])
        while (i := bisect.bisect_left(t, nxt)) < len(t):
            idx.append(i)
            nxt = t[i] + rng.uniform(*GAP)
        cap = [t[i] for i in idx]
        acc = [c + rng.uniform(*ACCEPT) for c in cap]
        reqs = []
        start = t[0] + 3.0  # first 3 s: no history yet
        while start < t[-1] - 6.0:
            sp = start + rng.uniform(0, REQ_EVERY)
            arrive = sp + rng.uniform(*START_DELAY)
            td = sp + rng.uniform(*UTTER) + rng.uniform(*ASR)
            a, b = bisect.bisect_left(t, sp), bisect.bisect_right(t, td)
            win = set(labels[a:b])
            truth = ("decline" if win & {"AWAY", "CLOSED"} else "allow" if win <= {"FORWARD"} else None)
            hit_runs = [r for r in runs if r[1] >= sp and r[0] <= td]
            reqs.append((sp, arrive, td, truth, hit_runs))
            start += REQ_EVERY
        sims.append((idx, cap, acc, reqs))
    return sims


def evaluate(sessions, P):
    T = {k: P[k] for k in KEYS}
    L = Limits(int(P["fresh"] * NS), int(P["gap"] * NS), int(P["onset"] * NS))
    out = Counter()
    for s in sessions:
        states = classify_all(s, T)
        for idx, cap, acc, reqs in s["sim"]:
            n = len(idx)
            rs = (Reading * n)(*[Reading(k + 1, ns(cap[k]), ns(acc[k]), int(states[idx[k]])) for k in range(n)])
            for sp, arrive, td, truth, hit_runs in reqs:
                if truth is None:
                    out["excluded"] += 1
                    continue
                t0 = arrive - P["onset"]
                if P["wait"]:
                    # decide when the first reading captured at or after the transcript is accepted,
                    # so the end of the request is seen too (the reading itself may come up to 1.7 s later)
                    # gate_poll gives up after F: then decide() sees nothing newer and declines stale
                    k = bisect.bisect_left(cap, td)
                    ready = acc[k] if k < n and acc[k] - td <= P["fresh"] else td + P["fresh"] + 0.05
                    out["wait-s"] += ready - td
                    td = ready
                d = LIB.decide(rs, n, ns(t0), ns(td), ctypes.byref(L))
                allowed = d.reason == 0
                out[f"{truth}-requests"] += 1
                if truth == "allow" and not allowed:
                    out["false-decline"] += 1
                    out[f"false-decline:{REASON[d.reason]}"] += 1
                elif truth == "decline" and allowed:
                    out["wrong-allow"] += 1
                    out[f"wrong-allow:{why(d, cap, acc, idx, states, t0, td, hit_runs)}"] += 1
    return out


def why(d, cap, acc, idx, states, t0, td, hit_runs):
    """Cause of a wrong allow (definitions in limits.lock)."""
    used = [k for k in range(len(cap)) if cap[k] <= td and acc[k] <= td]
    newest = cap[used[-1]] if used else -1
    inside = [k for k in used for r in hit_runs if r[0] <= cap[k] <= r[1]]
    if any(cap[k] < t0 and k != d.first and states[idx[k]] != FORWARD for k in inside):
        return "before-onset"   # the event was seen, but only before the window opened
    if any(states[idx[k]] == FORWARD for k in inside if cap[k] > t0 or k == d.first):
        return "classifier"     # a reading inside the event came out FORWARD
    if inside:
        return "blink-forgiven"  # seen as one isolated CLOSED, which decide() forgives as a blink
    if all(r[0] > newest for r in hit_runs):
        return "blind-tail"     # the event started after the newest reading available at td
    return "sampling"           # readings landed either side of the event, none inside it


def sample_matrix(sessions, P):
    T = {k: P[k] for k in KEYS}
    m = Counter()
    for s in sessions:
        for lab, st in zip(s["label"], classify_all(s, T)):
            if lab in ("FORWARD", "AWAY", "CLOSED"):
                m[(lab, ("FORWARD", "AWAY", "CLOSED", "UNKNOWN")[st])] += 1
    return m


def summary(out):
    a, d = out["allow-requests"], out["decline-requests"]
    fd, wa = out["false-decline"], out["wrong-allow"]
    tunable = out["wrong-allow:classifier"] + out["wrong-allow:blink-forgiven"]
    return (f"false declines {fd}/{a} ({100 * fd / max(a, 1):.1f}%), wrong allows {wa}/{d} "
            f"(classifier+forgiven {tunable})"), fd / max(a, 1), tunable


def parse(argv):
    P, sess, write = dict(DEFAULT), [], None
    it = iter(argv)
    for x in it:
        if x == "--write":
            write = next(it)
        elif "=" in x and not os.path.exists(x.split(":")[0]):
            k, v = x.split("=", 1)
            assert k in P, f"unknown parameter {k}"
            P[k] = float(v)
        else:
            sess.append(x)
    return P, sess, write


def prepare(specs):
    sessions = [load(x) for x in specs]
    for s in sessions:
        s["sim"] = simulate(s)
    return sessions


def report(sessions, P):
    out = evaluate(sessions, P)
    line, _, _ = summary(out)
    print(line)
    for k in sorted(out):
        if ":" in k:
            print(f"  {k} {out[k]}")
    print(f"  excluded (window touches GUARD/SKIP) {out['excluded']}")
    if out["wait-s"]:
        print(f"  mean extra wait for a reading after the transcript {out['wait-s'] / (out['allow-requests'] + out['decline-requests']):.2f} s")
    m = sample_matrix(sessions, P)
    print("  samples (label -> classified): " + ", ".join(f"{a}->{b} {n}" for (a, b), n in sorted(m.items())))
    return out, m


def main():
    self_check()
    cmd, args = sys.argv[1], sys.argv[2:]
    if cmd == "curves":
        param, lo, hi, step = args[0], float(args[1]), float(args[2]), float(args[3])
        P, specs, _ = parse(args[4:])
        sessions = prepare(specs)
        v = lo
        while v <= hi + 1e-9:
            line, _, _ = summary(evaluate(sessions, {**P, param: v}))
            print(f"{param}={v:g}: {line}")
            v += step
    elif cmd == "eval":
        P, specs, write = parse(args)
        sessions = prepare(specs)
        print("setting: " + " ".join(f"{k}={v:g}" for k, v in P.items()))
        out, m = report(sessions, P)
        if write:
            write_lock(write, P, sessions, out, m)
    elif cmd == "score":
        lock = args[0]
        print(f"limits.lock sha256 {hashlib.sha256(open(lock, 'rb').read()).hexdigest()}")
        kv = dict(line.split("=", 1) for line in open(lock).read().splitlines()
                  if "=" in line and not line.startswith("#"))
        P = {k: float(kv[k]) for k in DEFAULT}
        print("locked: " + " ".join(f"{k}={v:g}" for k, v in P.items()))
        sessions = prepare(args[1:])
        if "ref_yaw" in kv and not pose_ok(sessions, kv):
            sys.exit("pose check failed: a session's seated pose differs from the tuning session; re-record it")
        report(sessions, P)
    else:
        sys.exit(__doc__)


def pose_ok(sessions, kv):
    """Pose rule (amended Dec 6, see limits.lock): the median yaw and pitch over the FORWARD-labelled readings of the
    scored part within pose_tol of session A's. The first 5 s of video (warm-up, spoken intro) proved too noisy."""
    ok = True
    for s in sessions:
        fwd = [i for i, (f, lab) in enumerate(zip(s["face"], s["label"])) if f and lab == "FORWARD"]
        yaw = float(np.median(s["v"][fwd, 0]))
        pitch = float(np.median(s["v"][fwd, 1]))
        good = (abs(yaw - float(kv["ref_yaw"])) <= float(kv["pose_tol"]) and
                abs(pitch - float(kv["ref_pitch"])) <= float(kv["pose_tol"]))
        print(f"pose {s['name']}: FORWARD median yaw {yaw:.1f} pitch {pitch:.1f} vs ref "
              f"{kv['ref_yaw']}, {kv['ref_pitch']} (tol {kv['pose_tol']}): {'ok' if good else 'FAIL'}")
        ok &= good
    return ok


def write_lock(path, P, sessions, out, m):
    line, fd, tunable = summary(out)
    with open(path, "w") as f:
        f.write("# Attention Gate limits, written by tools/sweep/sweep.py eval --write. key=value lines are read by\n"
                "# probe/day2/watcher.py (classifier) and the Gatekeeper run scripts (fresh gap onset, seconds).\n")
        for k in KEYS:
            f.write(f"{k}={P[k]:g}\n")
        for k in ("fresh", "gap", "onset", "wait"):
            f.write(f"{k}={P[k]:g}\n")
        f.write(f"# tuned on: {', '.join(s['name'] for s in sessions)}\n")
        for s in sessions:
            for p in s["files"]:
                f.write(f"# input {p.replace(os.path.expanduser('~'), '~')} "
                        f"sha256 {hashlib.sha256(open(p, 'rb').read()).hexdigest()}\n")
        f.write(f"# timing model: gap {GAP} accept {ACCEPT} (Nov 13 QNX, unloaded); assumed start delay "
                f"{START_DELAY}, utterance {UTTER}, transcript {ASR}; seeds {list(SEEDS)}\n")
        f.write(f"# tune result: {line}\n")
        f.write("# tune counts: " + json.dumps({k: v for k, v in sorted(out.items())}) + "\n")
        f.write("# tune samples: " + json.dumps({f"{a}->{b}": n for (a, b), n in sorted(m.items())}) + "\n")
    print(f"wrote {path}")


if __name__ == "__main__":
    main()
