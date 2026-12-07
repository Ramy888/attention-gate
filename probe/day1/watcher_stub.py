"""Day-1 probe: stand-in Watcher. Writes a FORWARD reading to /dev/attention every 0.6 s
(the measured MediaPipe rate) with plain open()/write(). `--once` writes one record and exits
(used to check that a non-Watcher uid is refused)."""
import os
import struct
import sys
import time

MAGIC = 0x4154544E
FORWARD = 0


def main() -> None:
    fd = os.open("/dev/attention", os.O_WRONLY)
    obs = int(time.monotonic_ns() // 1000)  # increasing across restarts within a boot
    seq = 0
    while True:
        obs += 1
        seq += 1
        rec = struct.pack("<IBBHQQQ", MAGIC, FORWARD, 100, 0, obs, seq, time.monotonic_ns())
        assert len(rec) == 32
        os.write(fd, rec)
        if "--once" in sys.argv:
            print("wrote one record")
            return
        time.sleep(0.6)


if __name__ == "__main__":
    main()
