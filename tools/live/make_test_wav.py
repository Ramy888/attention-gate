"""Test audio for the Listener, with no microphone: N spoken command words (macOS `say`, made beforehand as
<dir>/<word>.wav, 16 kHz mono) at random 2-5 s gaps, plus the truth: each word and the sample where its voice
starts (first sample over 1% of full scale).
Usage: python3 tools/live/make_test_wav.py <dir with say wavs> <out.wav> <truth.csv> [n=50] [seed=1]"""
import random
import sys
import wave

import numpy as np

RATE = 16000


def main():
    d, out, truth = sys.argv[1], sys.argv[2], sys.argv[3]
    n, seed = (int(sys.argv[4]) if len(sys.argv) > 4 else 50), (int(sys.argv[5]) if len(sys.argv) > 5 else 1)
    rng = random.Random(seed)
    clips = {}
    for w in ("resume", "faster", "slower", "cancel"):
        f = wave.open(f"{d}/{w}.wav", "rb")
        assert (f.getframerate(), f.getnchannels(), f.getsampwidth()) == (RATE, 1, 2)
        clips[w] = np.frombuffer(f.readframes(f.getnframes()), np.int16)
    parts, rows, pos = [np.zeros(RATE, np.int16)], [], RATE
    for _ in range(n):
        w = rng.choice(list(clips))
        c = clips[w]
        rows.append((w, (pos + int(np.argmax(np.abs(c) > 327))) / RATE))
        parts += [c, np.zeros(int(rng.uniform(2, 5) * RATE), np.int16)]
        pos += len(c) + len(parts[-1])
    o = wave.open(out, "wb")
    o.setnchannels(1), o.setsampwidth(2), o.setframerate(RATE)
    o.writeframes(np.concatenate(parts).tobytes())
    with open(truth, "w") as f:
        f.write("word,voice_s\n" + "".join(f"{w},{t:.3f}\n" for w, t in rows))
    print(f"{n} words, {pos / RATE:.0f} s -> {out}")


if __name__ == "__main__":
    main()
