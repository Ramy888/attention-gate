"""Sends frames to the QNX frame source's live input (frame_source tcp:<port>), 320x360 RGB at 10 fps.
  --camera   the Mac camera through the same ffmpeg crop as the recordings (pose_check.py, export.py), so the
             lock's pose reference and yaw sign hold; nothing is stored
  --file f   a raw .rgb file (export.py output), paced at 10 fps, one pass
Stops by itself after --seconds (default 600). Usage:
  python3 tools/live/send_frames.py (--camera | --file f.rgb) [--host 192.168.64.3] [--port 5700] [--seconds s]"""
import argparse
import os
import socket
import subprocess
import sys
import threading
import time

W, H, FPS = 320, 360, 10
CAMERA = ["ffmpeg", "-v", "error", "-f", "avfoundation", "-framerate", "30", "-video_size", "1280x720",
          "-pixel_format", "uyvy422", "-i", "MacBook Pro Camera:none", "-vf",
          f"scale=640:-2,crop=320:360:160:0,fps={FPS}", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"]


def main():
    ap = argparse.ArgumentParser()
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--camera", action="store_true")
    src.add_argument("--file")
    ap.add_argument("--host", default="192.168.64.3")
    ap.add_argument("--port", type=int, default=5700)
    ap.add_argument("--seconds", type=float, default=600)
    a = ap.parse_args()
    s = socket.create_connection((a.host, a.port), timeout=10)
    s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
    cam = subprocess.Popen(CAMERA, stdout=subprocess.PIPE) if a.camera else None
    inp = cam.stdout if cam else open(a.file, "rb")
    size, n, t0 = W * H * 3, 0, time.monotonic()
    if cam:  # no frame in 15 s: camera access not granted (a macOS dialog waits) or the camera is busy
        dog = threading.Timer(15, lambda: n or os._exit(print(
            "no camera frame in 15 s: allow camera access for this terminal app (System Settings > Privacy)",
            file=sys.stderr) or 3))
        dog.daemon = True
        dog.start()
    end = t0 + a.seconds
    try:
        while time.monotonic() < end and (buf := inp.read(size)) and len(buf) == size:
            if not cam:  # a file has no clock of its own: pace it
                time.sleep(max(0.0, t0 + n / FPS - time.monotonic()))
            s.sendall(buf)
            n += 1
    except (BrokenPipeError, ConnectionResetError):
        print("receiver closed", file=sys.stderr)
    finally:
        s.close()
        if cam:
            cam.terminate()
            cam.wait()
    if cam and n == 0:
        sys.exit("no camera frames: allow camera access for this terminal app")
    print(f"sent {n} frames in {time.monotonic() - t0:.1f} s")


if __name__ == "__main__":
    main()
