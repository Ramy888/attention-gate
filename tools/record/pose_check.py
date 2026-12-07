"""Live seated-pose check before recording: 4 s of webcam, same crop and angle maths as extract.py, median
yaw/pitch compared with limits.lock's ref_yaw/ref_pitch/pose_tol (the gate sweep.py applies afterwards).

Usage:  .venv/bin/python tools/record/pose_check.py out/models/face_landmarker.task limits.lock
yaw + = turned left, pitch + = looking down (MediaPipe conventions, as in the Watcher)."""
import os
import statistics
import subprocess
import sys

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "probe", "day2"))
from watcher import head_angles  # noqa: E402

W, H = 320, 360
model, lock = sys.argv[1], sys.argv[2]
kv = dict(l.split("=", 1) for l in open(lock).read().splitlines() if "=" in l and l[0] != "#")
ry, rp, tol = (float(kv[k]) for k in ("ref_yaw", "ref_pitch", "pose_tol"))
det = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
    base_options=mpt.BaseOptions(model_asset_path=model), output_facial_transformation_matrixes=True))
# same camera settings as record_session.py, then extract.py's centre crop
raw = subprocess.run(["ffmpeg", "-v", "error", "-f", "avfoundation", "-framerate", "30", "-video_size", "1280x720", "-pixel_format", "uyvy422",
                      "-i", "MacBook Pro Camera:none", "-t", "4", "-vf", "scale=640:-2,crop=320:360:160:0,fps=10",
                      "-f", "rawvideo", "-pix_fmt", "rgb24", "-"], capture_output=True, check=True).stdout
yaws, pitches = [], []
for k in range(len(raw) // (W * H * 3)):
    pix = np.frombuffer(raw, np.uint8, W * H * 3, k * W * H * 3).reshape(H, W, 3)
    r = det.detect(mp.Image(image_format=mp.ImageFormat.SRGB, data=pix))
    if r.face_landmarks:
        y, p = head_angles(r.facial_transformation_matrixes[0])
        yaws.append(y)
        pitches.append(p)
if len(yaws) < 10:
    sys.exit(f"face found in only {len(yaws)} frames: check light and framing")
y, p = statistics.median(yaws), statistics.median(pitches)
dy, dp = y - ry, p - rp
hint = []
if abs(dy) > tol:
    hint.append(f"turn {'right' if dy > 0 else 'left'} about {abs(dy):.0f} deg (or rotate the laptop)")
if abs(dp) > tol:
    hint.append(f"tilt the head {'up' if dp > 0 else 'down'} about {abs(dp):.0f} deg (or adjust the lid)")
print(f"yaw {y:.1f} (ref {ry:g}, off {dy:+.1f})  pitch {p:.1f} (ref {rp:g}, off {dp:+.1f})  tol {tol:g}: "
      + ("OK" if not hint else "ADJUST: " + "; ".join(hint)))
