"""Frames of one recorded session for the QNX frame source: the same 320x360 crop and 10 fps grid as raw.csv,
in raw.csv order, so frame index k on QNX is raw.csv row k (and labels.csv row k).
Usage:  python3 tools/replay/export.py <session_dir> <out.rgb>      (keep the output outside the repo)"""
import csv
import os
import subprocess
import sys

W, H, CROP = 320, 360, "crop=320:360:160:0"


def main():
    sess, out = sys.argv[1], sys.argv[2]
    want = [int(r["idx"]) for r in csv.DictReader(open(os.path.join(sess, "raw.csv")))]
    keep = set(want)
    dec = subprocess.Popen(["ffmpeg", "-v", "error", "-i", os.path.join(sess, "video.mkv"), "-vf", CROP,
                            "-fps_mode", "passthrough", "-f", "rawvideo", "-pix_fmt", "rgb24", "-"],
                           stdout=subprocess.PIPE)
    size, i, n = W * H * 3, 0, 0
    with open(out, "wb") as f:
        while (buf := dec.stdout.read(size)) and len(buf) == size:
            if i in keep:
                f.write(buf)
                n += 1
            i += 1
    dec.wait()
    assert n == len(want), f"wrote {n} frames, raw.csv has {len(want)} rows"
    print(f"{n} frames {W}x{H} -> {out} ({n * size / 1e6:.0f} MB); replay at 10 fps")


if __name__ == "__main__":
    main()
