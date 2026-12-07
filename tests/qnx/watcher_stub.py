"""Stand-in Watcher for the gate tests: writes a reading to /dev/attention every 0.6 s (the measured
MediaPipe rate). The state comes from the file named by argv[1] (FORWARD, AWAY, CLOSED, UNKNOWN),
so the test driver can make the driver "look away". Missing file = FORWARD."""
import os
import struct
import sys
import time

MAGIC = 0x4154544E
STATES = {"FORWARD": 0, "AWAY": 1, "CLOSED": 2, "UNKNOWN": 3}


def main() -> None:
    fd = os.open("/dev/attention", os.O_WRONLY)
    obs = time.monotonic_ns() // 1000  # increasing across restarts within a boot
    seq = 0
    while True:
        try:
            with open(sys.argv[1]) as f:
                state = STATES[f.read().strip() or "FORWARD"]
        except (OSError, KeyError):
            state = 0
        obs += 1
        seq += 1
        os.write(fd, struct.pack("<IBBHQQQ", MAGIC, state, 100, 0, obs, seq, time.monotonic_ns()))
        time.sleep(0.6)


if __name__ == "__main__":
    main()
