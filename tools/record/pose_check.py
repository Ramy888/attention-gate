"""Live seated-pose guide before recording: streams the webcam (same camera settings as record_session.py, same
crop and angle maths as extract.py) and prints, once a second, the median yaw/pitch of the last second against
limits.lock's ref_yaw/ref_pitch with what to move. It ends when the pose stays within 1 deg of the reference on
both axes for 3 s (PERFECT), or after 3 minutes. Look at the middle of the screen, as when driving.

Usage:  .venv/bin/python tools/record/pose_check.py out/models/face_landmarker.task limits.lock
yaw + = turned left, pitch + = looking down (MediaPipe conventions, as in the Watcher)."""
import os
import statistics
import subprocess
import sys
from collections import deque

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "probe", "day2"))
from watcher import head_angles  # noqa: E402

W, H, FPS = 320, 360, 10
GOOD, HOLD, LIMIT = 1.0, 3 * FPS, 180 * FPS  # within 1 deg, held 3 s, give up after 3 min


def advice(dy, dp):
    """What to change, in the driver's terms, keeping the eyes on the middle of the screen. MediaPipe gives the head
    pose against the camera's axis: yaw + = face turned left of it (the driver sits right of the axis), pitch + = head
    down against it (camera axis points up past the eyes)."""
    out = []
    if abs(dy) > GOOD:
        out.append(f"facing {abs(dy):.1f} deg {'LEFT' if dy > 0 else 'RIGHT'}: slide the laptop a little to your "
                   f"{'right' if dy > 0 else 'left'} (or rotate the screen to face you squarely)")
    if abs(dp) > GOOD:
        out.append(f"head {abs(dp):.1f} deg too far {'DOWN' if dp > 0 else 'UP'}: "
                   + ("tilt the lid a little toward you, or raise the laptop" if dp > 0
                      else "tilt the lid a little away from you, or lower the laptop"))
    return out


def main():
    model, lock = sys.argv[1], sys.argv[2]
    kv = dict(l.split("=", 1) for l in open(lock).read().splitlines() if "=" in l and l[0] != "#")
    ry, rp = float(kv["ref_yaw"]), float(kv["ref_pitch"])
    det = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=model), running_mode=vision.RunningMode.VIDEO,
        output_facial_transformation_matrixes=True))
    cam = subprocess.Popen(["ffmpeg", "-v", "error", "-f", "avfoundation", "-framerate", "30", "-video_size",
                            "1280x720", "-pixel_format", "uyvy422", "-i", "MacBook Pro Camera:none", "-vf",
                            f"scale=640:-2,crop=320:360:160:0,fps={FPS}", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                           stdout=subprocess.PIPE)
    win, good, n = deque(maxlen=FPS), 0, 0
    try:
        while n < LIMIT and (buf := cam.stdout.read(W * H * 3)) and len(buf) == W * H * 3:
            n += 1
            r = det.detect_for_video(mp.Image(image_format=mp.ImageFormat.SRGB,
                                              data=np.frombuffer(buf, np.uint8).reshape(H, W, 3)), n * 1000 // FPS)
            if not r.face_landmarks:
                win.clear()
                good = 0
                if n % FPS == 0:
                    print("no face: check light and framing", flush=True)
                continue
            win.append(head_angles(r.facial_transformation_matrixes[0]))
            if len(win) < FPS:
                continue
            dy = statistics.median(a for a, _ in win) - ry
            dp = statistics.median(b for _, b in win) - rp
            fix = advice(dy, dp)
            good = 0 if fix else good + 1
            if n % FPS == 0 or good >= HOLD:
                state = "PERFECT, hold still" if not fix else " | ".join(fix)
                print(f"yaw off {dy:+5.1f}  pitch off {dp:+5.1f}  -> {state}", flush=True)
            if good >= HOLD:
                print("PERFECT for 3 s: keep exactly this seat, laptop and head position. Ready to record.")
                return
        sys.exit("not held within 1 deg for 3 s: adjust and run again")
    finally:
        cam.kill()


if __name__ == "__main__":
    main()
