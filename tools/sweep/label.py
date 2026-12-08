"""Per-sample ground truth for one recorded session, from its cue times plus the step in the signal.

The cue says WHAT the driver did (AWAY or CLOSED); the raw values say WHEN. For each cue, the event
is the run of samples around the peak where the deviation from the 2 s before the cue is at least
half the peak deviation (a relative, threshold-free rule, so the labels don't bake in the classifier
thresholds the sweep is choosing). Samples within GUARD of a transition are not scored.

Signals: head turns (mirrors, passenger, glance) use |yaw change|, with a lost face counting as a
full turn; eye closure uses the blink score; look-down (session C) uses pitch change (positive =
down in MediaPipe's convention). The Nov 24 takes were cued "phone, look down" but the driver held the phone
to his ear while looking ahead (told us Nov 25), so those holds are FORWARD.

Usage:  python3 tools/sweep/label.py <session_dir>     Output: <session_dir>/labels.csv
"""
import csv
import json
import bisect
import os
import statistics as st
import sys

GUARD = 0.3     # s either side of a labelled transition, not scored
PRE = 2.0       # s before the cue used as the event's own forward reference
MIN_PEAK = {"turn": 8.0, "eyes": 0.3, "down": 8.0, "gaze": 0.45}  # smaller peak = the driver didn't do it
# gaze: fallback for a look-down under 8 deg of head pitch (eyes mostly; D/C Dec 8). 0.45 = p99 of the eye-look-down
# rise over the previous 2 s on FORWARD driving in the Dec 8 tuning set (0.41-0.46).
LOST_FACE = 90.0
# Turn direction per cue (yaw + = left). Unsigned |yaw change| once picked a driver's overshoot on the way back
# as the event (B Dec 6, mirror-left at 140 s: back at -7 deg from a +6.5 reference beat the +18.6 deg look).
TURN_SIGN = {"mirror-left": 1, "glance": 1, "mirror-right": -1, "passenger": -1}


def signal(kind, prompt):
    if kind in ("mirror-left", "mirror-right", "passenger", "glance"):
        return "turn"
    if kind == "eyes":
        return "eyes"
    if kind == "glance-down":
        return "down"
    if kind == "phone":
        # Nov 24 takes were cued "phone, look down" and the phone went to the ear (still looking ahead);
        # from Nov 25 the cue is "look down at your phone" and the driver looks down (B Dec 6: +8 to +15 deg)
        return None if prompt == "phone, look down" else "down"
    raise ValueError(kind)


def value(r, sig):
    if r["face"] != "1":
        return LOST_FACE if sig == "turn" else None
    return {"turn": float(r["yaw"]), "eyes": float(r["blink"]), "down": float(r["pitch"]), "gaze": float(r["down"])}[sig]


def deviation(rows, t, label, c, sig, win):
    """Per-sample deviation in the cue window from the last PRE seconds of samples still FORWARD before the cue
    (a previous look-away can run into this cue's pre-window). Eye closure is absolute (open eyes ~0.1)."""
    pre = []
    for i in range(max(0, bisect.bisect_left(t, c["say_start"]) - 1), -1, -1):
        if len(pre) >= PRE * 10 or t[i] < c["say_start"] - 4 * PRE:
            break
        if label[i] == "FORWARD" and (v := value(rows[i], sig)) is not None and v != LOST_FACE:
            pre.append(v)
    ref = 0.0 if sig == "eyes" else st.median(pre) if pre else 0.0
    return {i: (LOST_FACE if (v := value(rows[i], sig)) == LOST_FACE else TURN_SIGN[c["kind"]] * (v - ref) if sig == "turn"
                else (v - ref)) for i in win if value(rows[i], sig) is not None}


def main():
    sess = sys.argv[1]
    meta = json.load(open(os.path.join(sess, "cues.json")))
    session = meta["session"]
    rows = list(csv.DictReader(open(os.path.join(sess, "raw.csv"))))
    t = [float(r["wall_s"]) for r in rows]
    label = ["FORWARD"] * len(rows)
    events, skipped = [], []
    for c in meta["cues"]:
        sig = signal(c["kind"], c["prompt"])
        if sig is None:
            continue
        end = (c["back_end"] if c.get("hold") else c["say_end"] + 1.0) + 2.0
        win = [i for i, x in enumerate(t) if c["say_start"] <= x <= end]
        dev = deviation(rows, t, label, c, sig, win)
        if sig == "down" and (not dev or max(dev.values()) < MIN_PEAK[sig]):
            sig = "gaze"
            dev = deviation(rows, t, label, c, sig, win)
        if not dev or max(dev.values()) < MIN_PEAK[sig]:
            skipped.append((c["kind"], round(c["say_start"] - meta["t_start"], 1)))
            for i in win:
                label[i] = "SKIP"  # cue not performed: don't score this stretch either way
            continue
        peak_i = max(dev, key=dev.get)
        half = dev[peak_i] / 2
        a = b = peak_i
        while a - 1 in dev and dev[a - 1] >= half:
            a -= 1
        while b + 1 in dev and dev[b + 1] >= half:
            b += 1
        state = "CLOSED" if sig == "eyes" else "AWAY"
        for i in range(a, b + 1):
            label[i] = state
        events.append((c["kind"], state, t[a], t[b]))
    for _, _, ta, tb in events:  # guards last, so they also cover the edges of adjacent events
        for i, x in enumerate(t):
            if abs(x - ta) <= GUARD or abs(x - tb) <= GUARD:
                label[i] = "GUARD"
    with open(os.path.join(sess, "labels.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(("idx", "wall_s", "label"))
        w.writerows((r["idx"], r["wall_s"], lab) for r, lab in zip(rows, label))
    durs = [tb - ta for _, _, ta, tb in events]
    print(f"{session}: {len(events)} events labelled (duration {min(durs):.1f}-{max(durs):.1f} s), "
          f"skipped {skipped}; samples " + ", ".join(f"{k} {label.count(k)}" for k in
                                                       ("FORWARD", "AWAY", "CLOSED", "GUARD", "SKIP")))
    for k, s, ta, tb in events:
        print(f"  {k:12s} {s:6s} {ta - meta['t_start']:7.2f}-{tb - meta['t_start']:7.2f}")


if __name__ == "__main__":
    main()
