"""Record one labelled webcam session (A = tuning, B = held out) for the Attention Gate sweep.

Spoken cues (macOS `say`) tell the driver where to look, so the eyes never need the screen to read
them. Every cue's start and end is logged on the same wall clock as each video frame
(ffmpeg -use_wallclock_as_timestamps), so labels come from the cue times and are then refined by
looking at the frames around each transition.

The video holds the driver's face: it is written OUTSIDE the project tree and never goes in the repo.

Usage:  python3 tools/record/record_session.py A|B|C [--minutes N] [--dry-run]
Output: ~/attention-gate-private/sessions/<A|B|C>-<date>/{video.mkv, cues.json, frames.csv}
"""
import argparse
import datetime
import json
import os
import random
import subprocess
import sys
import time

CAMERA = "MacBook Pro Camera"  # by name: Continuity cameras shift the device numbers
OUT_ROOT = os.path.expanduser("~/attention-gate-private/sessions")
CALIBRATION_S = 8.0  # forward hold at the start (the per-camera forward pose uses the first 5 s)

# kind, label, spoken prompt, hold range in seconds (None = self-timed, no "back" cue), weight
EVENTS = [
    ("mirror-left", "AWAY", "left mirror", (1.0, 2.5), 3),
    ("mirror-right", "AWAY", "right mirror", (1.0, 2.5), 3),
    ("passenger", "AWAY", "look at the passenger", (1.0, 2.0), 2),
    ("phone", "AWAY", "look down at your phone", (1.5, 3.0), 3),  # A/B (Nov 24) were cued "phone, look down"; the driver held it to the ear
    ("eyes", "CLOSED", "close your eyes", (1.0, 2.0), 2),
    ("glance", "AWAY", "quick glance left, and straight back", None, 2),
]
BACK = {"AWAY": "back", "CLOSED": "open"}


SEEDS = {"A": 1, "B": 2, "C": 3, "D": 4}  # C: look-down only (phone in the lap), added after A/B had none
# D (held out for the Dec 7 lock) adds quick look-downs: B's gentle ones were mostly the eyes
GLANCE_DOWN = ("glance-down", "AWAY", "glance down at your phone, and back", None, 2)


def schedule(session, minutes):
    """Deterministic per session: each gets its own seed, so B is not A replayed."""
    rng = random.Random(SEEDS[session])
    events = [e for e in EVENTS if e[0] == "phone"] if session == "C" else EVENTS + [GLANCE_DOWN] * (session == "D")
    plan, t = [], CALIBRATION_S
    while t < minutes * 60 - 15:
        t += rng.uniform(4.0, 12.0)  # forward hold before the event
        kind, label, prompt, hold, _ = rng.choices(events, weights=[e[4] for e in events])[0]
        dur = rng.uniform(*hold) if hold else None
        plan.append({"at": round(t, 2), "kind": kind, "label": label, "prompt": prompt,
                     "hold": round(dur, 2) if dur else None})
        t += (dur or 1.0) + 1.5  # the cue words themselves take about a second
    return plan


def say(text):
    """Speak and return (start, end) on the wall clock."""
    t0 = time.time()
    subprocess.run(["say", "-r", "210", text], check=True)
    return t0, time.time()


def wait_until(t):
    while (d := t - time.time()) > 0:
        time.sleep(min(d, 0.05))


def frame_times(video):
    out = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries",
                          "packet=pts_time", "-of", "csv=p=0", video],
                         capture_output=True, text=True, check=True).stdout
    return sorted(float(x) for x in out.split() if x.strip())


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("session", choices=sorted(SEEDS))
    ap.add_argument("--minutes", type=float, default=None, help="default 6 (A, B) or 2.5 (C)")
    ap.add_argument("--dry-run", action="store_true", help="print the cue plan, record nothing")
    a = ap.parse_args()
    a.minutes = a.minutes or (2.5 if a.session == "C" else 6.0)
    plan = schedule(a.session, a.minutes)
    if a.dry_run:
        for e in plan:
            print(f"{e['at']:7.2f}s  {e['kind']:12s} {e['label']:6s} hold={e['hold']}")
        print(f"{len(plan)} events in {a.minutes} min")
        return

    # The cues are the labels: a muted Mac gives a session with no look-aways in it (session A, Nov 24).
    vol = subprocess.run(["osascript", "-e", "get volume settings"], capture_output=True, text=True).stdout
    muted = "output muted:true" in vol
    level = int(vol.split("output volume:")[1].split(",")[0]) if "output volume:" in vol else 0
    if muted or level < 25:
        sys.exit(f"Mac audio is muted or too low ({vol.strip()}): unmute and turn the volume up, then rerun")
    out = os.path.join(OUT_ROOT, f"{a.session}-{datetime.date.today().isoformat()}")
    os.makedirs(out, exist_ok=False)  # never overwrite an earlier recording
    video = os.path.join(out, "video.mkv")
    # Frame pts = read wall clock - T0 (epoch-sized pts would corrupt the MKV). The read time is a few
    # ms after true capture; that bias is far below the 0.6 s reading spacing.
    T0 = int(time.time())
    ff = subprocess.Popen(
        ["ffmpeg", "-hide_banner", "-loglevel", "error", "-f", "avfoundation", "-framerate", "30",
         "-video_size", "1280x720", "-use_wallclock_as_timestamps", "1", "-i", f"{CAMERA}:none",
         "-vf", "scale=640:-2", "-c:v", "libx264", "-preset", "veryfast", "-crf", "18", "-copyts",
         "-output_ts_offset", f"-{T0}", video], stdin=subprocess.PIPE)
    cues = []
    try:
        time.sleep(2.0)  # camera warm-up
        if ff.poll() is not None:
            sys.exit("ffmpeg stopped: camera not available (allow camera access for this terminal app)")
        say(f"Session {a.session}. Sit as you would drive and face the screen. Follow the cues. Starting now.")
        t_start = time.time()
        for e in plan:
            wait_until(t_start + e["at"])
            s0, s1 = say(e["prompt"])
            cue = dict(e, say_start=s0, say_end=s1)
            if e["hold"]:
                wait_until(s1 + e["hold"])
                cue["back_start"], cue["back_end"] = say(BACK[e["label"]])
            cues.append(cue)
            print(f"{s0 - t_start:7.1f}s  {e['kind']}", flush=True)
        wait_until(time.time() + 8.0)
        say("Done. Thank you.")
    finally:
        if ff.poll() is None:
            ff.communicate(b"q")
        meta = {"session": a.session, "camera": CAMERA, "t0_epoch": T0, "t_start": locals().get("t_start"),
                "plan_seed": SEEDS[a.session], "cues": cues}
        with open(os.path.join(out, "cues.json"), "w") as f:
            json.dump(meta, f, indent=1)

    times = [T0 + t for t in frame_times(video)]
    with open(os.path.join(out, "frames.csv"), "w") as f:
        f.write("index,wall_s\n" + "".join(f"{i},{t:.6f}\n" for i, t in enumerate(times)))
    gaps = [b - a for a, b in zip(times, times[1:])]
    print(f"\n{len(times)} frames, {len(times) / (times[-1] - times[0]):.1f} fps, "
          f"max gap {max(gaps) * 1000:.0f} ms; first frame {times[0] - meta['t_start']:+.2f} s from cue start "
          f"(about -10 s: camera warm-up plus the spoken intro); {len(cues)} cues -> {out}")


if __name__ == "__main__":
    main()
