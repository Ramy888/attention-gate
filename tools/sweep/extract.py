"""Raw MediaPipe values per frame for one recorded session (R2-12): the sweep re-classifies these under
every candidate threshold instead of re-running the Watcher on QNX for each one.

Frames are cropped (not scaled) to the 320x360 centre that the QNX frame source replays, sampled at
10 fps on the session's wall clock, and run through Face Landmarker in VIDEO mode with the Watcher's
own head_angles(), so the numbers match what the Watcher sees.

Usage:  .venv/bin/python tools/sweep/extract.py <session_dir> <face_landmarker.task> [fps]
Output: <session_dir>/raw.csv  (idx = frame number in video order, wall_s, face, yaw, pitch, blink, down)
"""
import csv
import os
import subprocess
import sys

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "probe", "day2"))
from watcher import head_angles  # noqa: E402  the Watcher's own angle maths

W, H, CROP = 320, 360, "crop=320:360:160:0"


def main():
    sess, model = sys.argv[1], sys.argv[2]
    fps = float(sys.argv[3]) if len(sys.argv) > 3 else 10.0
    wall = [float(r["wall_s"]) for r in csv.DictReader(open(os.path.join(sess, "frames.csv")))]
    det = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=model), running_mode=vision.RunningMode.VIDEO,
        output_face_blendshapes=True, output_facial_transformation_matrixes=True))
    dec = subprocess.Popen(["ffmpeg", "-v", "error", "-i", os.path.join(sess, "video.mkv"), "-vf", CROP,
                            "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                           stdout=subprocess.PIPE)
    size, nxt, i, rows = W * H * 3, wall[0], 0, []
    while (buf := dec.stdout.read(size)) and len(buf) == size:
        t = wall[i]
        if t >= nxt:
            nxt = wall[0] + (int((t - wall[0]) * fps) + 1) / fps  # next tick of a fixed 10 fps grid
            pix = np.frombuffer(buf, np.uint8).reshape(H, W, 3)
            r = det.detect_for_video(mp.Image(image_format=mp.ImageFormat.SRGB, data=pix),
                                     int(round((t - wall[0]) * 1000)))
            if r.face_landmarks:
                yaw, pitch = head_angles(r.facial_transformation_matrixes[0])
                bs = {c.category_name: c.score for c in r.face_blendshapes[0]}
                rows.append((i, f"{t:.3f}", 1, f"{yaw:.2f}", f"{pitch:.2f}",
                             f"{min(bs['eyeBlinkLeft'], bs['eyeBlinkRight']):.3f}",
                             f"{min(bs['eyeLookDownLeft'], bs['eyeLookDownRight']):.3f}"))
            else:
                rows.append((i, f"{t:.3f}", 0, "", "", "", ""))
        i += 1
    dec.wait()
    assert i == len(wall), f"decoded {i} frames but frames.csv has {len(wall)}: timestamps would not line up"
    with open(os.path.join(sess, "raw.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(("idx", "wall_s", "face", "yaw", "pitch", "blink", "down"))
        w.writerows(rows)
    print(f"{len(rows)} samples from {i} frames, {sum(r[2] for r in rows)} with a face -> {sess}/raw.csv")


if __name__ == "__main__":
    main()
