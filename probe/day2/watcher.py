"""Day-2 probe: the Watcher. Reads the newest frame from shared memory (/dev/shmem/attn_frames),
classifies it with MediaPipe Face Landmarker, and writes one reading per new frame to /dev/attention.
A reading carries the frame's sequence number and capture time, never the time of classification,
so a frozen or replayed feed shows up as an old reading. Frames whose seq is not newer are skipped.
Thresholds come from limits.lock (written by tools/sweep/sweep.py); classify_values() is shared with the sweep,
so the numbers locked there are the rule that runs here.
Usage: python3 watcher.py <face.task> <limits.lock>"""
import math
import mmap
import os
import struct
import sys
import time
import zlib

import mediapipe as mp
import numpy as np
from mediapipe.tasks import python as mpt
from mediapipe.tasks.python import vision

MAGIC = 0x4154544E
FRAMES_MAGIC = 0x46524D53
FORWARD, AWAY, CLOSED, UNKNOWN = range(4)
NAMES = ("FORWARD", "AWAY", "CLOSED", "UNKNOWN")
FROZEN_NS = 1_000_000_000  # same picture this long: frozen
HDR = struct.Struct("<IIIIQ")          # magic, width, height, nslots, latest_seq
META = struct.Struct("<QQQ")           # seq, capture_ns, frame_index
PIX_OFF = 4096

# MediaPipe signs (measured Nov 24): yaw + = head turned left, pitch + = head DOWN.
KEYS = ("yaw_left", "yaw_right", "pitch_down", "pitch_up", "blink", "gaze_pitch", "gaze_down")


def load_limits(path):
    """key=value lines; returns the classifier thresholds (degrees, blink score)."""
    kv = dict(line.split("=", 1) for line in open(path).read().splitlines() if "=" in line and not line.startswith("#"))
    return {k: float(kv[k]) for k in KEYS}


def head_angles(m):
    """Yaw and pitch in degrees from the 4x4 facial transformation matrix."""
    r = np.asarray(m)[:3, :3]
    yaw = math.degrees(math.atan2(-r[2, 0], math.hypot(r[2, 1], r[2, 2])))
    pitch = math.degrees(math.atan2(r[2, 1], r[2, 2]))
    return yaw, pitch


def classify_values(face, yaw, pitch, blink, T, down=0.0):
    """The rule, on raw values. Head pose before eyes: looking down also raises the blink score, and a
    single CLOSED reading is forgiven as a blink by decide(), so a look-down must come out AWAY.
    A gentle look-down is mostly the eyes (B, Dec 6: head +5..+8 deg, eye-look-down 0.73-0.77), so a small head
    dip together with eyes looking down is AWAY too."""
    if not face:
        return UNKNOWN
    if yaw > T["yaw_left"] or yaw < -T["yaw_right"] or pitch > T["pitch_down"] or pitch < -T["pitch_up"]:
        return AWAY
    if pitch > T["gaze_pitch"] and down > T["gaze_down"]:
        return AWAY
    return CLOSED if blink > T["blink"] else FORWARD


def classify(result, T):
    if not result.face_landmarks:
        return UNKNOWN, 0, "no face"
    yaw, pitch = head_angles(result.facial_transformation_matrixes[0])
    bs = {c.category_name: c.score for c in result.face_blendshapes[0]}
    blink = min(bs["eyeBlinkLeft"], bs["eyeBlinkRight"])
    down = min(bs["eyeLookDownLeft"], bs["eyeLookDownRight"])  # as tools/sweep/extract.py
    info = f"yaw={yaw:.1f} pitch={pitch:.1f} blink={blink:.2f} down={down:.2f}"
    return classify_values(True, yaw, pitch, blink, T, down), 100, info


def read_frame(mm, w, h, nslots):
    """Newest frame as (seq, capture_ns, index, pixels), or None if it changed while copying."""
    latest = HDR.unpack_from(mm, 0)[4]
    if latest == 0:
        return None
    slot = latest % nslots
    meta_off = HDR.size + slot * META.size
    seq, cap, idx = META.unpack_from(mm, meta_off)
    if seq != latest:
        return None
    size = w * h * 3
    pix = np.frombuffer(mm, np.uint8, count=size, offset=PIX_OFF + slot * size).copy()
    if META.unpack_from(mm, meta_off)[0] != latest:   # overwritten during the copy
        return None
    return seq, cap, idx, pix.reshape(h, w, 3)


def main():
    t = time.monotonic()
    T = load_limits(sys.argv[2])
    det = vision.FaceLandmarker.create_from_options(vision.FaceLandmarkerOptions(
        base_options=mpt.BaseOptions(model_asset_path=sys.argv[1]),
        running_mode=vision.RunningMode.VIDEO,  # tracks the face between frames: ~3x faster than IMAGE
        output_face_blendshapes=True, output_facial_transformation_matrixes=True))
    sfd = os.open("/dev/shmem/attn_frames", os.O_RDONLY)
    magic, w, h, nslots, _ = HDR.unpack(os.pread(sfd, HDR.size, 0))
    assert magic == FRAMES_MAGIC, "frame source not ready"
    # QNX refuses mmap length 0 ("whole file") on shared memory, so size it from the header.
    mm = mmap.mmap(sfd, PIX_OFF + nslots * w * h * 3, prot=mmap.PROT_READ)
    out = os.open("/dev/attention", os.O_WRONLY)
    print(f"READY model loaded in {time.monotonic() - t:.1f}s, frames {w}x{h}", flush=True)

    obs = time.monotonic_ns() // 1000      # increasing across restarts within a boot
    last_seq = 0
    # Frozen picture: a real sensor never repeats a frame byte for byte over a second (all four recorded sessions:
    # one identical pair in 14,334 frames, 0.1 s apart), so a picture unchanged for FROZEN_NS while its stamps stay
    # fresh is a stuck camera or a replayed still, and its reading is UNKNOWN.
    pic_hash, pic_since = None, 0
    while True:
        f = read_frame(mm, w, h, nslots)
        if f is None or f[0] <= last_seq:   # nothing new (F1), or an old frame re-delivered (F2)
            time.sleep(0.02)
            continue
        seq, cap, idx, pix = f
        t0 = time.monotonic_ns()
        crc = zlib.crc32(pix)
        if crc != pic_hash:
            pic_hash, pic_since = crc, cap
        if cap - pic_since >= FROZEN_NS:
            state, conf, info = UNKNOWN, 0, f"frozen {(cap - pic_since) / 1e9:.1f}s"
        else:
            state, conf, info = classify(det.detect_for_video(
                mp.Image(image_format=mp.ImageFormat.SRGB, data=pix), cap // 1_000_000), T)
        obs += 1
        last_seq = seq
        os.write(out, struct.pack("<IBBHQQQ", MAGIC, state, conf, 0, obs, seq, cap))
        print(f"READING obs={obs} seq={seq} idx={idx} {NAMES[state]} {info} "
              f"infer_ms={(time.monotonic_ns() - t0) / 1e6:.0f} "
              f"age_at_write_ms={(time.monotonic_ns() - cap) / 1e6:.0f}", flush=True)


if __name__ == "__main__":
    main()
