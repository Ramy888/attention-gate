"""Listener: the Mac's microphone (or a 16 kHz mono WAV played in real time) to voice requests for the Bridge.
START goes out at voice onset, found from the audio energy before any word is recognised, so the Gatekeeper's
window opens when the driver starts speaking. TRANSCRIPT goes out when the utterance ends, with the word Vosk
heard (offline, on this Mac, limited to the command words; anything else is sent as "noise", which the Gatekeeper
declines as not a command). TRANSCRIPT is resent every 0.3 s until the DECISION comes, as in requests.py.
Logs, on this Mac's monotonic clock:
  REQ <id> <start_ns> <transcript_ns> <decided_ns> <ALLOW|DECLINE|NONE> <reason> <word>   (as requests.py)
  LAG <id> <onset_s> <word_start_s> <lag_ms> <send_s>   first word's start (Vosk) minus the energy onset (positive:
        the onset came before the word began), and how long after the onset START was sent
Usage: python3 tools/live/listen.py [--wav f.wav] [--host 192.168.64.3] [--seconds 600] [--model dir]
Audio is never stored or sent anywhere; only the recognised word leaves this Mac."""
import argparse
import collections
import json
import os
import queue
import socket
import sys
import threading
import time
import uuid
import wave

import numpy as np
import vosk

RATE, BLOCK = 16000, 320                      # 20 ms blocks
WORDS = ["resume", "faster", "slower", "cancel"]
ON_BLOCKS, OFF_BLOCKS, MAX_S = 3, 20, 4.0     # onset after 60 ms of voice, end after 400 ms of quiet
PREROLL = 15                                  # 300 ms of audio before the onset goes to the recogniser
MIN_ON = 0.01                                 # RMS floor for "voice" (int16 full scale = 1.0)
lock = threading.Lock()


def blocks_wav(path, until):
    w = wave.open(path, "rb")
    assert (w.getframerate(), w.getnchannels(), w.getsampwidth()) == (RATE, 1, 2), "need 16 kHz mono 16-bit"
    t0, i = time.monotonic(), 0
    print(f"WAV_T0 {t0:.3f}", flush=True)  # file time 0 on this Mac's clock, to compare onsets with the truth
    while time.monotonic() < until and (b := w.readframes(BLOCK)) and len(b) == 2 * BLOCK:
        time.sleep(max(0.0, t0 + (i + 1) * BLOCK / RATE - time.monotonic()))  # a block exists once it has played
        yield t0 + i * BLOCK / RATE, b
        i += 1


def blocks_mic(until):
    import sounddevice as sd
    q = queue.Queue()
    with sd.RawInputStream(samplerate=RATE, blocksize=BLOCK, channels=1, dtype="int16",
                           callback=lambda d, n, t, s: q.put((time.monotonic() - n / RATE, bytes(d)))):
        while time.monotonic() < until:
            try:
                yield q.get(timeout=0.5)
            except queue.Empty:
                continue


def send_transcript(sock, gate, rid, t_start, word):
    t_tr = time.monotonic_ns()
    got, end = ("NONE", "-"), time.monotonic() + 6.0
    while time.monotonic() < end:
        sock.sendto(f"TRANSCRIPT {rid} {word}".encode(), gate)
        try:
            m = sock.recv(256).decode().split()
        except socket.timeout:
            continue
        if len(m) == 4 and m[1] == rid:
            got = (m[2], m[3])
            break
    with lock:
        print(f"REQ {rid} {t_start} {t_tr} {time.monotonic_ns()} {got[0]} {got[1]} {word}", flush=True)
        print(f"HEARD {word} -> {got[0]} {got[1]}", file=sys.stderr, flush=True)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--wav")
    ap.add_argument("--host", default="192.168.64.3")
    ap.add_argument("--seconds", type=float, default=600)
    ap.add_argument("--model", default="models/vosk-model-small-en-us-0.15")
    a = ap.parse_args()
    vosk.SetLogLevel(-1)
    rec = vosk.KaldiRecognizer(vosk.Model(a.model), RATE, json.dumps(WORDS + ["[unk]"]))
    rec.SetWords(True)
    gate = (a.host, 5600)
    until = time.monotonic() + a.seconds
    pre = collections.deque(maxlen=PREROLL)
    floor, above, below, fed = None, 0, 0, 0
    talking, onset, feed_t0, rid, t_start = False, 0.0, 0.0, "", 0
    print("LISTENING" + (" (wav)" if a.wav else " (microphone)"), file=sys.stderr, flush=True)
    got = []
    dog = threading.Timer(15, lambda: got or os._exit(print(  # macOS waits on a dialog when access was never granted
        "no audio in 15 s: allow microphone access for this terminal app (System Settings > Privacy)",
        file=sys.stderr) or 3))
    dog.daemon = True
    dog.start()
    for t, b in (blocks_wav(a.wav, until) if a.wav else blocks_mic(until)):
        got = got or [1]
        rms = float(np.sqrt(np.mean((np.frombuffer(b, np.int16) / 32768.0) ** 2)))
        floor = rms if floor is None else floor
        on = max(4 * floor, MIN_ON)
        if not talking and rms <= on:  # the noise floor follows the quiet only
            floor = 0.95 * floor + 0.05 * rms
        if not talking:
            pre.append((t, b))
            above = above + 1 if rms > on else 0
            if above >= ON_BLOCKS:
                talking, below = True, 0
                onset = pre[-ON_BLOCKS][0]
                rid, t_start = str(uuid.uuid4()), time.monotonic_ns()
                sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                sock.settimeout(0.3)
                for _ in range(3):
                    sock.sendto(f"START {rid} {int(time.time() * 1000)}".encode(), gate)
                rec.Reset()
                feed_t0 = pre[0][0] - fed / RATE  # Vosk word times count every sample fed since creation
                for _, pb in pre:
                    rec.AcceptWaveform(pb)
                    fed += BLOCK
            continue
        rec.AcceptWaveform(b)
        fed += BLOCK
        below = below + 1 if rms < 0.6 * on else 0
        if below >= OFF_BLOCKS or t - onset > MAX_S:
            talking, above = False, 0
            pre.clear()
            res = json.loads(rec.FinalResult())
            heard = [w for w in res.get("result", []) if w["word"] in WORDS]
            word = heard[0]["word"] if heard else "noise"
            if heard:
                ws = feed_t0 + heard[0]["start"]
                with lock:
                    print(f"LAG {rid} {onset:.3f} {ws:.3f} {(ws - onset) * 1000:.0f} {t_start / 1e9 - onset:.3f}",
                          flush=True)
            threading.Thread(target=send_transcript, args=(sock, gate, rid, t_start, word)).start()
    time.sleep(6.5)  # let the last decision come back


if __name__ == "__main__":
    main()
