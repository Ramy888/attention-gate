"""Simulated voice requests for run_replay.sh: three speakers at once, each sending START, waiting an utterance
(1.0-2.5 s) plus transcript delay (0.3-0.8 s), then TRANSCRIPT, resent every 0.3 s until the decision comes.
Logs one line per request on time.monotonic_ns() (QNX CLOCK_MONOTONIC, the Gatekeeper's clock):
  REQ <id> <start_ns> <transcript_ns> <decided_ns> <ALLOW|DECLINE|NONE> <reason> <word>
Usage: python3 requests.py <seconds> [music|go]
"go" (demo runs, not scored) cycles resume, faster, slower, cancel by request index; the random draws, and so the
request timing, are the same as with the default music words."""
import random
import socket
import sys
import threading
import time
import uuid

GATE = ("127.0.0.1", 5600)
lock = threading.Lock()


WORDS = {"music": None, "go": ("resume", "faster", "slower", "cancel")}


def speaker(seed, until, words):
    rng = random.Random(seed)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.bind(("127.0.0.1", 0))
    time.sleep(rng.uniform(0, 1.5))
    k = 0
    while time.monotonic() < until:
        rid, text = str(uuid.uuid4()), rng.choice(("next", "louder", "quieter"))
        if words:
            text, k = words[k % len(words)], k + 1
        t_start = time.monotonic_ns()
        for _ in range(3):
            s.sendto(f"START {rid} {int(time.time() * 1000)}".encode(), GATE)
        time.sleep(rng.uniform(1.0, 2.5) + rng.uniform(0.3, 0.8))
        t_tr = time.monotonic_ns()
        got, end = ("NONE", "-"), time.monotonic() + 6.0
        while time.monotonic() < end:
            s.sendto(f"TRANSCRIPT {rid} {text}".encode(), GATE)
            s.settimeout(0.3)
            try:
                m = s.recv(256).decode().split()
            except socket.timeout:
                continue
            if len(m) == 4 and m[1] == rid:
                got = (m[2], m[3])
                break
        with lock:
            print(f"REQ {rid} {t_start} {t_tr} {time.monotonic_ns()} {got[0]} {got[1]} {text}", flush=True)
        time.sleep(rng.uniform(0.2, 1.5))


def main():
    until = time.monotonic() + float(sys.argv[1])
    words = WORDS[sys.argv[2] if len(sys.argv) > 2 else "music"]
    ts = [threading.Thread(target=speaker, args=(k, until, words)) for k in range(3)]
    for t in ts:
        t.start()
    for t in ts:
        t.join()


if __name__ == "__main__":
    main()
