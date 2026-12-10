"""Scores a QNX replay run (tests/qnx/run_replay.sh) against the session's labels.

Frame index k on QNX = raw.csv/labels.csv row k (tools/replay/export.py). From the logs:
  frames.out    FRAME <index> <seq> <capture_ns>        -> which frame was current at any QNX time
  watcher.out   READING ... idx=<k> <STATE> yaw= pitch= blink= -> per-reading accuracy, QNX vs Mac values
  readings.log  R obs= seq= capture_ns= accept_ns=      -> reading spacing and accept delay
  requests.out  REQ <id> <start> <transcript> <decided> <decision> <reason>
  decisions.log D <id> ... start=<ns> t0= td=<ns>       -> wait after the transcript (td - transcript)
A request's truth is the labels of the frames shown during [START sent, TRANSCRIPT sent], as in sweep.py.
Usage: python3 tools/replay/score.py <rrun dir> <session dir> [limits.lock] [from-to fraction of the session]"""
import bisect
import csv
import os
import re
import sys
from collections import Counter

REDUCES_RISK = {"slower", "cancel"}  # as ag_reduces_risk() in src/gate.c: allowed even when not looking


def pct(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(q * len(v)))] if v else float("nan")


def stats(name, v, unit="s"):
    top = max(v) if v else float("nan")
    print(f"  {name}: n={len(v)} p50 {pct(v, .5):.2f} p95 {pct(v, .95):.2f} max {top:.2f} {unit}")


def main():
    run, sess = sys.argv[1], sys.argv[2]
    F = None
    if len(sys.argv) > 3:
        kv = dict(l.split("=", 1) for l in open(sys.argv[3]).read().splitlines() if "=" in l and l[0] != "#")
        F = float(kv["fresh"])
    lo, hi = (float(x) for x in sys.argv[4].split("-")) if len(sys.argv) > 4 else (0.0, 1.0)
    raw = list(csv.DictReader(open(os.path.join(sess, "raw.csv"))))
    labels = [r["label"] for r in csv.DictReader(open(os.path.join(sess, "labels.csv")))]
    assert len(raw) == len(labels)
    in_part = lambda k: lo * len(labels) <= k <= hi * len(labels)  # noqa: E731  rows are on a 10 fps grid

    fcap, fidx = [], []
    for line in open(os.path.join(run, "frames.out")):
        if line.startswith("FRAME"):
            _, i, _, c = line.split()
            if fidx and int(i) < fidx[-1]:
                break  # the file looped: score one pass only
            fidx.append(int(i))
            fcap.append(int(c))
    print(f"run {run}: {len(fidx)} frames shown (rows {fidx[0]}-{fidx[-1]}); part {lo:g}-{hi:g}")

    # readings: accuracy against labels, and QNX (0.10.26, sparse) vs Mac (0.10.30, dense) values
    conf, diffs = Counter(), {"yaw": [], "pitch": [], "blink": []}
    for line in open(os.path.join(run, "watcher.out")):
        if not line.startswith("READING"):
            continue
        m = dict(re.findall(r"(\w+)=(-?[\d.]+)", line))
        st = line.split()[4]
        k = int(m["idx"])
        if k >= len(labels) or not in_part(k):
            continue
        conf[(labels[k], st)] += 1
        if "yaw" in m and raw[k]["face"] == "1":
            for key in diffs:
                diffs[key].append(abs(float(m[key]) - float(raw[k][key])))
    print("readings (label -> QNX state): " + ", ".join(f"{a}->{b} {n}" for (a, b), n in sorted(conf.items())))
    print("QNX vs Mac values on the same frame:")
    for key, v in diffs.items():
        stats(key, v, "" if key == "blink" else "deg")

    R = [dict(re.findall(r"(\w+)=(\d+)", l)) for l in open(os.path.join(run, "readings.log")) if l.startswith("R ")]
    caps = [int(r["capture_ns"]) for r in R]
    print("timing (whole run):")
    stats("capture gap between readings", [(b - a) / 1e9 for a, b in zip(caps, caps[1:])])
    stats("accept delay (capture -> resmgr)", [(int(r["accept_ns"]) - int(r["capture_ns"])) / 1e9 for r in R])

    D = {}
    for l in open(os.path.join(run, "decisions.log")):
        if l.startswith("D "):
            D[l.split()[1]] = {k: int(v) for k, v in re.findall(r"(start|td)=(\d+)", l)}
    # Naive gate for the with/without pair: at the transcript, allow iff the newest accepted reading is FORWARD (state 0)
    acc = sorted((int(r["accept_ns"]), int(r["state"])) for r in R)
    acc_t = [a for a, _ in acc]
    res, waits, clock = Counter(), [], []
    for l in open(os.path.join(run, "requests.out")):
        if not l.startswith("REQ"):
            continue
        f = l.split()
        _, rid, ts, ttr, _, dec, why = f[:7]
        ts, ttr = int(ts), int(ttr)
        word = f[7] if len(f) > 7 else None  # the 8th field (the word) since Dec 9
        a, b = max(bisect.bisect_right(fcap, ts) - 1, 0), bisect.bisect_right(fcap, ttr)
        if b <= a or not (in_part(fidx[a]) and in_part(fidx[b - 1])):
            continue
        if rid in D:
            waits.append((D[rid]["td"] - ttr) / 1e9)
            clock.append((D[rid]["start"] - ts) / 1e9)
        if word in REDUCES_RISK:  # never gated: allowed whatever the attention, so not a gate decision to score
            res["reduces-risk-requests"] += 1
            res["REDUCES-RISK-DECLINED"] += dec != "ALLOW"
            continue
        win = {labels[fidx[k]] for k in range(a, b)}
        truth = "decline" if win & {"AWAY", "CLOSED"} else "allow" if win <= {"FORWARD"} else "excluded"
        res[f"{truth}-requests"] += 1
        k = bisect.bisect_right(acc_t, ttr) - 1
        naive = "ALLOW" if k >= 0 and acc[k][1] == 0 else "DECLINE"
        res[f"naive-{truth}-{naive}"] += 1
        if truth == "allow" and dec != "ALLOW":
            res[f"false-decline:{why}"] += 1
        if truth == "decline" and dec == "ALLOW":
            res["WRONG-ALLOW"] += 1
            print(f"  WRONG ALLOW {rid} frames {fidx[a]}-{fidx[b - 1]} labels {sorted(win)}")
    stats("wait after the TRANSCRIPT (td - transcript sent)", waits)
    if F is not None:
        print(f"  waits over F={F:g}: {sum(w > F for w in waits)}")
    stats("START sent -> received (clock check, should be ~0)", clock)
    a = res["allow-requests"]
    fd = sum(v for k, v in res.items() if k.startswith("false-decline"))
    print(f"requests: {dict(sorted(res.items()))}")
    print(f"RESULT: wrong allows {res['WRONG-ALLOW']}/{res['decline-requests']}, "
          f"false declines {fd}/{a} ({100 * fd / max(a, 1):.1f}%)")
    nw, nf = res["naive-decline-ALLOW"], res["naive-allow-DECLINE"]
    print(f"NAIVE (newest reading FORWARD at the transcript): wrong allows {nw}/{res['decline-requests']}, "
          f"false declines {nf}/{a} ({100 * nf / max(a, 1):.1f}%)")


if __name__ == "__main__":
    main()
