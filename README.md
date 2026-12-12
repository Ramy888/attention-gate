# Attention Gate

**AI watches the driver, but a plain C rule on QNX decides, on time, and it refuses to act on evidence it cannot
prove is fresh.**

A voice command that changes how the car behaves ("faster", "resume") should only run if the driver was looking
at the road while asking. Attention Gate holds every such command until QNX can show fresh, timestamped proof
that the driver faced forward for the whole request. "Slower" and "cancel" only reduce risk, so they are never held.

Today's in-car voice assistants stay away from driving functions: you can ask for a warmer cabin or faster wipers,
not a higher cruise speed, because the car cannot know the driver was paying attention while asking. Attention Gate
is the evidence a car would need before it could accept such a command. "Faster" is the hardest test case on
purpose: if the gate handles the command where acting on a distracted driver matters most, lower-stakes commands are
easy. The gate only decides whether a request may be passed on; the car's own systems still own the speed (here a
simulated cluster with 50-120 km/h limits), and the driver can always override. This is a prototype, not a safety-
certified system.

![The hero frame: a QNX Screen window on QNX 8.0, drawn from a QNX replay. "faster" was declined because the driver looked 21 degrees left](docs/hero.png)

*A QNX `screenshot` of the `hero` program on QNX Screen, drawn from the logs of a QNX replay: "faster" was
declined because the driver looked 21° left during the request. The car is simulated.*

## Results (all on QNX 8.0 x86_64 in a VM, thresholds locked before scoring)

| What | Result |
|---|---|
| Held-out session D, 96 requests that should be refused | **95 refused**; a naive gate ("is the newest reading forward?") refuses 74 |
| Same session, 199 requests that should be allowed | 184 allowed (7.5% false declines) |
| Under CPU load, with QNX priorities (Gatekeeper FIFO 30, pinned) vs all at equal priority | false declines 9.5% vs 20.8% (unloaded 7.5%); 0 wrong allows in both (held-out D, current thresholds) |
| Faults: no new frames, an old frame re-delivered, a frozen picture, Watcher crash, resmgr hung or killed | **30/30**: every fault declines within F + 1 s, and the chain allows again after recovery |
| Security policy: one type per process (`policy/attention_gate.pol`) | without it, any user process made the car act on a forged "faster"; with it, only the Gatekeeper reaches the car |
| The whole chain sealed, real Watcher, frames streamed from the Mac | 96 decisions, 0 wrong allows of 17, Checker 0 violations |
| Independent Checker over every recorded QNX run | 0 violations; it catches all six forged logs |

The one miss on session D is a known limit: a glance down shorter than the gap between readings (~0.6 s) can
look exactly like a blink. The full record, with corrections, is in [`tests/qnx/RESULTS.md`](tests/qnx/RESULTS.md).

## How it works

The same picture as an image (for slides and the Devpost gallery): [`docs/diagram.png`](docs/diagram.png).

```mermaid
flowchart LR
  cam[Camera frames<br/>Mac, or a recorded session] -->|TCP or file| fs[frame_source<br/>shared memory, seq + capture time]
  fs --> w[Watcher<br/>MediaPipe, Python<br/>FORWARD / AWAY / CLOSED / UNKNOWN]
  w -->|write, uid 1001 only| rm[/dev/attention<br/>resource manager, C]
  mic[Listener<br/>Mac mic, Vosk] -->|UDP: START at voice onset,<br/>then TRANSCRIPT| br[Bridge, C]
  br -->|MsgSend| gk[Gatekeeper, C<br/>FIFO 30, pinned]
  rm -->|read| gk
  gk -->|MsgSend ACT, with deadline| pl[player<br/>the car, simulated]
  gk -.->|decisions.log| ck[Checker<br/>independent, Python]
  rm -.->|readings.log| ck
  pl -.->|actions.log| ck
```

1. **Watcher** (AI) turns each frame into a reading: FORWARD, AWAY, CLOSED or UNKNOWN, stamped with the frame's
   original capture time. A picture that does not change for 1 s is UNKNOWN (a stuck camera). It writes to
   `/dev/attention`, a QNX resource manager that accepts writes from the Watcher's uid only.
2. **Listener** (AI, on the Mac) sends START the moment a voice begins, then the TRANSCRIPT with the same request ID.
   QNX stamps START on arrival, so the window starts when the driver started speaking.
3. **Gatekeeper** (plain C, no model; the rule is one pure function, `src/decide.c`) allows a held command only
   if the driver was FORWARD when the voice began, every reading from then to the decision is FORWARD (a single
   short CLOSED is forgiven as a blink), no two readings are more than G apart, the newest is under F old, and one
   was taken after the transcript. Otherwise it declines, and a decline is final: the driver asks again. Every wait has a
   `TimerTimeout`, so a hung Watcher or resource manager means a decline, never a hang.
4. **player** acts at most once per request ID and only before the decision's deadline.
5. **Checker** (separate Python) re-checks every decision against the resource manager's own log and the player's
   log, and flags any action without a valid decision behind it.

## What QNX does here

- **Resource manager:** `/dev/attention` (`resmgr_attach`, `iofunc_*`). It enforces the writer's uid, stamps when
  each reading is accepted and keeps its own log for the Checker.
- **Native message passing:** Bridge → Gatekeeper → player with `name_attach` / `MsgSend` / `MsgReply`; the reply
  is the decision, so nothing is lost between processes.
- **Real-time scheduling:** with the Gatekeeper and Bridge at FIFO 30/29 and pinned, false declines under 4 CPU hogs
  stay near the unloaded level (9.5% vs 7.5%); at equal priority the Watcher starves and they rise to 20.8%. The gate stays safe in both.
- **Timeouts:** `TimerTimeout` around every blocking call; all times are `CLOCK_MONOTONIC` from the frame's capture.
- **Security policies:** `secpolpush` at run time on the stock image, one type per process, `allow_attach` for each
  name, connect rules only along the arrows above. io-sock's own `network/jailroot` ability is what lets a typed
  process open a socket; `secpolgenerate` in monitoring mode found it.
- **QNX Screen:** the hero frame is a C program drawing on Screen inside the VM, following the live logs.

## Try it

**No QNX needed (about a minute):** unit tests, the chain checks as recorded on QNX, the Checker over every
recorded QNX run in `evidence/`, and the forged-log test.

```sh
make judge
```

**On QNX 8.0** (built with `qcc` from QNX SDP 8.0; we run the SDP in a Linux Docker container on an Apple-silicon
Mac and QNX 8.0 x86_64 in a UTM/QEMU VM):

```sh
tools/install-qnx-sdp.sh      # QNX SDP 8.0 into the qnx-build container (your myQNX login)
make qnx                       # qcc -Vgcc_ntox86_64: attn_resmgr, gatekeeper, bridge, player, intruder, hero
probe/day2/build.sh            # frame_source
tools/run-qnx-qemu.sh          # or a UTM VM from SDP's QEMU image
# copy out/qnx/*, probe/day2/out/frame_source, probe/day2/watcher.py, tests/qnx/*, policy/attention_gate.pol and
# limits.lock into one directory on the target, then:
sh run_gate.sh 2.5 3 0.4 1     # the 33 chain checks
sh run_faults.sh               # the fault catalog (needs a 320x400 RGB still of a face as face.rgb)
sh run_sealed.sh doors         # the intruder with no policy: it reaches everything
# secpolcompile is in the SDP (target/qnx/x86_64/usr/bin); copy it over if the image lacks it
secpolcompile -o attention_gate.bin attention_gate.pol && sudo secpolpush attention_gate.bin   # once per boot
sh run_sealed.sh doors attention_gate.bin   # the intruder again, with the policy
```

The Watcher needs Python 3 with MediaPipe on the target and Google's `face_landmarker.task` model saved as
`face.task`. Recorded sessions are not in this repository (they show a face); the logs of every QNX run are, in
`evidence/`.

## Limits

- The car is simulated; the actuator is a logged "player".
- A prototype, not a safety-certified system; it decides whether a command may pass, never how the car drives.
- The camera is a laptop camera at 10 fps, and QNX runs in an emulated VM: timings are comparative, not a
  production latency claim.
- Thresholds were tuned on one driver in one sitting. A glance shorter than the reading gap can pass as a blink.
- A photo held up to the camera, or a frozen camera that adds noise to every frame, is not caught.
- The security policy is pushed after boot on a stock image, so processes started untyped by root are not covered;
  a production image starts every process with a type.

MIT licence. Fonts: IBM Plex (SIL Open Font License, `third_party/fonts/OFL.txt`). Text rendering:
stb_truetype (public domain or MIT).
