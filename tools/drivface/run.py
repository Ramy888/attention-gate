"""The one number against outside labels: DrivFace (UCI, 606 frames, 4 drivers, gaze class labelled by the dataset's
authors) through the Watcher's classifier and the gate's decide(), under the protocol fixed in advance
(ideation/feature-hunt.md, "The one number"):
1. thresholds from limits.lock, unchanged;  2. images as distributed, 640x480, no mirroring or cropping;
3. looking-left and looking-right merged into "away";  4. one pose offset per driver: that driver's median yaw and
   pitch over all their frames shifted to the lock's reference pose (no labels used);
5. per half: FORWARD / AWAY or CLOSED / UNKNOWN; UNKNOWN on a look-away frame counts as not let through;
6. one image = one reading, synthetic timing from the middle of the lock's model: reading i captured at i*0.725 s,
   accepted 0.775 s later; one request per look-away run: speech starts at the run's first frame, START 0.25 s
   later, transcript 2.3 s after speech start; wait=1 as in the gate (gate_poll / sweep.py).
The images are not redistributed: fetch them with tools/drivface/fetch.sh into a folder outside the repo.

Usage:  .venv/bin/python tools/drivface/run.py <DrivFace dir> <face_landmarker.task> limits.lock [out.csv]"""
import csv
import ctypes
import os
import statistics
import subprocess
import sys

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "..", "probe", "day2"))
sys.path.insert(0, os.path.join(HERE, "..", "sweep"))
from watcher import head_angles, classify_values, load_limits, NAMES  # noqa: E402
from sweep import LIB, Reading, Limits, ns, REASON, self_check  # noqa: E402

GAP, ACCEPT, START, TRANSCRIPT = 0.725, 0.775, 0.25, 2.3


def main():
    root, model, lock = sys.argv[1:4]
    out_csv = sys.argv[4] if len(sys.argv) > 4 else None
    T = load_limits(lock)
    kv = dict(l.split("=", 1) for l in open(lock).read().splitlines() if "=" in l and l[0] != "#")
    ref_yaw, ref_pitch = float(kv["ref_yaw"]), float(kv["ref_pitch"])
    F, G, onset = float(kv["fresh"]), float(kv["gap"]), float(kv["onset"])
    assert float(kv["wait"]) == 1
    self_check()

    rows = [r for r in csv.reader(open(os.path.join(root, "drivPoints.txt")))][1:]
    frames = {}
    for r in rows:
        name, subject, num, label = r[0].strip(), int(r[1]), int(r[2]), int(r[3])
        frames.setdefault(subject, []).append((num, name, "away" if label in (1, 3) else "frontal"))
    for v in frames.values():
        v.sort()

    # MediaPipe per driver in VIDEO mode (as the Watcher), timestamps on the synthetic reading clock
    raw = {}
    for subj, seq in sorted(frames.items()):
        det = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
            base_options=mpt.BaseOptions(model_asset_path=model), running_mode=vision.RunningMode.VIDEO,
            output_face_blendshapes=True, output_facial_transformation_matrixes=True))
        for i, (_, name, _) in enumerate(seq):
            # decoded by ffmpeg like every other frame path here (mp.Image.create_from_file segfaults on this Mac)
            buf = subprocess.run(["ffmpeg", "-v", "error", "-i", next(f for f in (os.path.join(root, "DrivImages", name + x) for x in (" .jpg", ".jpg"))
                                                                 if os.path.exists(f)),
                                  "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
            assert len(buf) == 640 * 480 * 3, (name, len(buf))  # native size, no scaling or cropping
            pix = np.frombuffer(buf, np.uint8).reshape(480, 640, 3)
            r = det.detect_for_video(mp.Image(image_format=mp.ImageFormat.SRGB, data=pix), int(round(i * GAP * 1000)))
            if r.face_landmarks:
                y, p = head_angles(r.facial_transformation_matrixes[0])
                bs = {c.category_name: c.score for c in r.face_blendshapes[0]}
                raw[name] = (y, p, min(bs["eyeBlinkLeft"], bs["eyeBlinkRight"]),
                             min(bs["eyeLookDownLeft"], bs["eyeLookDownRight"]))
            else:
                raw[name] = None
        det.close()

    counts = {h: {"FORWARD": 0, "AWAY/CLOSED": 0, "UNKNOWN": 0} for h in ("away", "frontal")}
    L = Limits(int(F * 1e9), int(G * 1e9), int(onset * 1e9))
    runs_total = runs_allowed = 0
    out = []
    for subj, seq in sorted(frames.items()):
        vals = [raw[n] for _, n, _ in seq if raw[n]]
        dy = ref_yaw - statistics.median(v[0] for v in vals)
        dp = ref_pitch - statistics.median(v[1] for v in vals)
        states = []
        for _, name, half in seq:
            v = raw[name]
            st = classify_values(bool(v), v[0] + dy, v[1] + dp, v[2], T, v[3]) if v else 3
            states.append(st)
            counts[half]["FORWARD" if st == 0 else "UNKNOWN" if st == 3 else "AWAY/CLOSED"] += 1
            out.append((name, subj, half, *([f"{x:.2f}" for x in v] if v else ["", "", "", ""]), NAMES[st]))
        n = len(seq)
        cap = [i * GAP for i in range(n)]
        acc = [c + ACCEPT for c in cap]
        rs = (Reading * n)(*[Reading(i + 1, ns(cap[i]), ns(acc[i]), states[i]) for i in range(n)])
        for i in range(n):  # one request per look-away run
            if seq[i][2] != "away" or (i > 0 and seq[i - 1][2] == "away"):
                continue
            sp = cap[i]
            t0 = sp + START - onset
            td = sp + TRANSCRIPT
            k = next((j for j in range(n) if cap[j] >= td), None)
            ready = acc[k] if k is not None and acc[k] - td <= F else td + F + 0.05
            d = LIB.decide(rs, n, ns(t0), ns(ready), ctypes.byref(L))
            runs_total += 1
            runs_allowed += d.reason == 0
            print(f"  driver {subj} run at frame {seq[i][0]}: {'ALLOW' if d.reason == 0 else 'DECLINE ' + REASON[d.reason]}")

    a, f = counts["away"], counts["frontal"]
    na, nf = sum(a.values()), sum(f.values())
    print(f"look-away frames (authors' labels): {a['FORWARD']} of {na} called FORWARD "
          f"(AWAY/CLOSED {a['AWAY/CLOSED']}, UNKNOWN {a['UNKNOWN']}, which the gate declines)")
    print(f"look-away runs: {runs_allowed} of {runs_total} allowed a command")
    print(f"frontal frames: {f['FORWARD']} of {nf} called FORWARD (AWAY/CLOSED {f['AWAY/CLOSED']}, "
          f"UNKNOWN {f['UNKNOWN']})")
    if out_csv:
        with open(out_csv, "w", newline="") as fh:
            w = csv.writer(fh)
            w.writerow(("file", "driver", "label", "yaw", "pitch", "blink", "down", "state"))
            w.writerows(out)


if __name__ == "__main__":
    main()
