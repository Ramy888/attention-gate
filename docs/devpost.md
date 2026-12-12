# Devpost submission text (draft)

**Title:** Attention Gate

**Tagline (under 200 characters):** AI watches the driver, but a plain C rule on QNX decides, on time, and refuses to
act on evidence it cannot prove is fresh.

**Category:** Automotive & Mobility

**Repo:** https://github.com/Ramy888/attention-gate

**Codelab (Try it out link 2):** https://gitlab.com/RamyoZo/qnx8-secpol-codelab

**Video (YouTube, public, 2:53):** https://youtu.be/xPnHD5uxpc4

**Gallery images:** `docs/hero.png` (cover: the QNX Screen hero frame), `docs/diagram.png` (how the parts fit; source
`docs/diagram.html`).

## Inspiration

Cars are filling up with voice assistants, but they are kept away from driving: you can ask for a warmer cabin or
faster wipers, not a higher cruise speed. That line exists because the car cannot know whether the driver was paying
attention while asking. Commands like "faster" and "resume" are harmless when the driver is watching the road and
risky when they are not. Driver-monitoring cameras
already exist, but the question that matters is not "is the driver looking right now?". It is "was the driver
looking the whole time they were asking, and can the system prove it with evidence that is not stale?". A camera
that freezes, a vision model that stalls under load, or a message that arrives late can all make an old "looking
forward" look current. I wanted a gate that treats missing or late evidence as a no, and that runs where timing
can be trusted: QNX.

## What it does

Attention Gate holds every voice command that raises risk until QNX can show fresh, timestamped proof that the
driver faced forward for the whole request, from the moment their voice began to the moment of the decision.
Commands that only reduce risk ("slower", "cancel") are never held. A decline is final: the driver simply asks
again, and the car acts at most once per request.

"Faster" is the hardest test case on purpose: if the gate handles the command where acting on a distracted driver
matters most, lower-stakes commands are easy. The gate only decides whether a request may be passed on; the car's
own systems still own the speed (here a simulated cluster with 50-120 km/h limits), and the driver can always
override.

- **Watcher** (AI, MediaPipe on QNX) turns each camera frame into FORWARD, AWAY, CLOSED or UNKNOWN, stamped with
  the frame's original capture time. A picture that does not change for a second is UNKNOWN: a stuck camera
  proves nothing.
- **Listener** (AI, speech recognition on the Mac) sends START the instant a voice begins and the transcript after,
  under one request ID. QNX stamps START on arrival, so the window opens when the driver started speaking.
- **Gatekeeper** (plain C, no model) applies one rule: forward at the start, nothing but forward through the
  window (one short blink forgiven), no gap longer than G, the newest reading younger than F, and one reading taken
  after the transcript. Any doubt is a decline.
- **Checker** (independent Python) re-verifies every decision and every action from the resource manager's and
  the player's own logs. It catches all six forged logs we tried.

## How I built it

Everything that decides runs on **QNX 8.0** (x86_64, in a UTM/QEMU VM on an Apple-silicon Mac, built with `qcc`
from QNX SDP 8.0 in a Docker container):

- `/dev/attention` is a **resource manager** in C (`src/attn_resmgr.c`). It accepts readings only from the Watcher's uid, stamps when
  each is accepted and keeps its own log.
- Bridge → Gatekeeper → player (`src/bridge.c`, `src/gatekeeper.c`, `src/player.c`) use **native message passing** (`name_attach`, `MsgSend`, `MsgReply`). The reply is
  the decision, and every blocking call has a **`TimerTimeout`**, so a hung component means a decline, never a hang.
- The Gatekeeper and Bridge run at **FIFO priority**. Under four CPU hogs, false declines stayed
  near the unloaded level with priorities (9.5% vs 7.5%) and more than doubled to 20.8% at equal priority, while
  wrong allows stayed at 0.
- A **QNX security policy** gives every process its own type. Without it, any user process could make the car act
  on a forged "faster"; with it, only the Gatekeeper can reach the car, and the network-facing Bridge reaches only
  the Gatekeeper. `secpolgenerate` in monitoring mode showed that io-sock needs its own `network/jailroot`
  ability before a typed process may open a socket.
- The hero frame is a C program (`src/hero/`) drawing on **QNX Screen**, fed by the chain's logs.
- Proof it runs on QNX: `make qnx` builds every binary with `qcc`; the per-run logs, `pidin` captures and results
  are in `evidence/` and `tests/qnx/RESULTS.md`.

I recorded four sessions of myself in one sitting, following spoken cues (look at the mirror, the phone, the
radio). The thresholds were tuned on three of them and locked with a sha256 before the fourth was scored.

## Results

- Held-out session D replayed on QNX: **95 of 96** requests that should be refused were refused (a naive gate
  that checks only the newest reading: 74 of 96), and 184 of 199 that should be allowed were allowed.
- Fault catalog (no new frames, an old frame re-delivered, a frozen picture, Watcher crash, resource manager hung
  or killed): **30/30**. Every fault declines within F + 1 s, and the chain allows again after recovery.
- The whole chain sealed by the security policy, with the real Watcher and frames streamed from the Mac: 0 wrong
  allows out of 17, Checker 0 violations.
- `make judge` re-checks all of it without QNX in about a minute.

## Challenges

- **Honest scoring.** Twice a labelling bug was found after a score; each time the correction was written down
  before re-scoring and both scores are published. One held-out miss stands: a glance down shorter than the gap
  between readings looks exactly like a blink.
- **Security policy on a stock image.** A pushed policy is final until reboot, so every missing rule cost a reboot.
  Typed processes could not open sockets until the monitor pointed at io-sock's own ability.
- **Time.** Every timestamp is the frame's capture time on QNX's monotonic clock, never the time a message was
  sent, so a repainted or delayed frame can never refresh the evidence.

## What I learned

The AI part is the easy part to demo and the hard part to trust. Putting the decision in a small C rule on a
real-time OS, with timeouts on everything and an independent checker, turned "the model thinks the driver was
looking" into something that can be audited afterwards.

## What's next

A real driver camera and an in-car audio front end, a production image that starts every process with a type,
and more drivers to tune on. The same gate fits any command that should only run while someone is watching: a
robot "go", a pump start, a crane move.

## Built with

QNX 8.0, QNX SDP 8.0 (qcc), QNX resource managers, QNX message passing, QNX security policies (secpol), QNX Screen,
C, Python, MediaPipe, Vosk, UTM / QEMU, Docker

## Codelab

What we learned sealing the chain with a QNX security policy is written up as a step-by-step codelab: one type per
process, an intruder that tries every door, `secpolgenerate` in monitoring mode, and the `network/jailroot` socket trap.
https://gitlab.com/RamyoZo/qnx8-secpol-codelab (also `docs/codelab-secpol.md`; linked in the Best Codelab field)

## Limits (also in the README)

This is a prototype, not a safety-certified system. The car is simulated, the camera is a laptop camera at 10 fps, and QNX runs in an emulated VM, so timings are
comparative. One driver, one sitting. A photo held up to the camera is not caught.
