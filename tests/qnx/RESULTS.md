# Week-1 "Nov 20" row (run 2026-11-24)

Pass condition (design doc): all decline reasons tested; restart replays give no second action. **PASS.**

## On the Mac: `make test`
42 checks, 0 failed (`tests/test_gate.c`): every `decide()` reason, the AWAY-before-t0 case, isolated blink vs
two CLOSED vs a CLOSED newest reading, must-allow 3 s and 8 s windows, readings accepted after td ignored, cited
range; Gatekeeper core: no-start, expired, not-a-command, attention-unavailable, duplicates, START after its
TRANSCRIPT, log replay after restart (stored decision, never re-decided), X after deadline + 1 s, a torn last line.
Six mutants of the rule and the log (blink at the newest reading, gap check off, accept-time filter off, anchor
staleness off, decisions not final, torn line accepted) each made the suite fail.

## On QNX: `sh run_gate.sh` (UTM VM QNX800-GPU, QNX 8.0 x86_64 emulated, resmgr as root, the other three as qnxuser)
28/28 checks through the full path: UDP → Bridge → Gatekeeper (MsgSend) → `/dev/attention` ring → `decide()` →
fsynced decision log → player (MsgSend, fsynced action log). Placeholder limits F 2.0 s, G 2.5 s, onset 0.3 s;
the stand-in Watcher writes a reading every 0.6 s (no MediaPipe in this run). Logs: `out/nov20-run/` (gitignored).

| Check | Result |
|---|---|
| Allow ("next", "louder") while FORWARD | ALLOW |
| Not a command / TRANSCRIPT without START / START after its TRANSCRIPT | DECLINE not-a-command / no-start / ignored, stored decision re-sent |
| Looking away before speaking; glancing away mid-request | DECLINE not-forward-at-onset; DECLINE away |
| TRANSCRIPT 8.5 s after START | DECLINE expired |
| Watcher dead | DECLINE stale-at-onset |
| resmgr SIGSTOPped | DECLINE attention-unavailable, decided in under 1 s (the resmgr channel has no `_NTO_CHF_UNBLOCK`) |
| Duplicate TRANSCRIPT; Gatekeeper kill -9 and restart | same stored decision for 5 IDs; no ID decided twice |
| Player down 0.6 s during an ALLOW | acted exactly once, CONFIRMED logged |
| Player down past deadline + 1 s | no action; ALLOW closed as X |
| ALLOW, then the Gatekeeper and player both crash before the player answers | re-sent from the log after restart: acted once |
| Audit over the whole run | no ID decided twice or acted on twice; every action has an ALLOW and ran before its deadline |

## Not covered yet
- Gatekeeper and Bridge at FIFO 30/29, pinning, load: Nov 22 row. uids, secpol, write-access: Nov 23 row.
- The Checker (separate Python re-verification of every decision against the readings log): not built.
- Live UDP from the Mac: the driver ran on QNX against 127.0.0.1.
- The player's dedup after its own restart (a re-sent ALLOW it had already acted on before crashing) is in the
  code but no scenario triggers it yet; Nov 23's crash tests should.
- Deadlines and logs use CLOCK_MONOTONIC, which restarts at boot: every run (and `make judge`, and the demo) must
  start with empty logs, or an unconfirmed ALLOW from an earlier boot could look in time and be re-sent.
- Expiry of pending STARTs is in memory only: a Gatekeeper restart forgets them, so their TRANSCRIPT declines
  with no-start (the safe side).

# Wait mode (run 2026-12-06)

`limits.lock` (sha256 `a91656ca…3103`, written before held-out session B) adds `wait=1`: a command's decision waits
for a reading captured at or after its TRANSCRIPT, so a glance at the end of the request is seen. In the sweep this
took wrong allows from 154 of 1450 to 0 on the tuning sessions (`tools/sweep/sweep.py`), at ~1.1 s more latency.

- Mac, `make test`: 57 checks, 0 failed (15 new in `test_wait`). Three mutants each fail the suite: decide without
  waiting, no timeout after F, and ignoring the accept time of the post-TRANSCRIPT reading.
- QNX, `sh run_gate.sh 2.0 2.5 0.4 0` and `... 1` (UTM VM QNX800-GPU): **29/29 in both modes.** The new check,
  a glance right after the TRANSCRIPT: no wait → `ALLOW allow` (the blind tail); wait → `DECLINE away`.
  Hung resmgr in wait mode declines `attention-unavailable` within F + 1 s (it retries until F has passed).
- Found and fixed during the run: with the new 6th argument the Gatekeeper ignored F/G/onset (`argc == 5`);
  `READY ... onset=0.40 wait=1` now confirms the values.
- The driver now resends a TRANSCRIPT every 0.3 s until answered (the Bridge only replies to a message it carries);
  the Listener must do the same.

# Replay, load and fault rows (run 2026-12-06, UTM VM, wait mode, limits.lock sha256 2984c9b3…4850)

Session A (tuning data) replayed through the real chain: frame source at 10 fps → Watcher (MediaPipe 0.10.26,
`limits.lock`) → `/dev/attention` → Gatekeeper ← Bridge ← `requests.py` (3 simulated speakers). Scored on the Mac
with `tools/replay/score.py` against A's labels. Logs: `out/replay-A/`, `out/load-A/<mode>/`, `out/faults/`.

| Run (`run_replay.sh A.rgb limits.lock <mode>`) | Requests | Wrong allows | False declines | Reading gap p50 / p95 / max |
|---|---|---|---|---|
| unloaded, F 2.0 (first run) | 238 | 0 / 83 | 16 / 133 (12.0%) | 0.60 / 0.90 / 1.70 s |
| none (unloaded, F 2.5) | 246 | 0 / 83 | 23 / 142 (16.2%) | 0.60 / 0.70 / 1.07 s |
| prio (FIFO table, Gatekeeper+Bridge on CPU 3; 4 hogs RR 5) | 238 | 0 / 86 | 12 / 129 (9.3%) | 0.70 / 0.90 / 1.59 s |
| equal (all RR 20 unpinned; 4 hogs RR 20) | 192 | 0 / 69 | 47 / 100 (47.0%) | 1.41 / 2.61 / 4.00 s |

- Headline (design premise 3, thresholds fixed before): with priorities, false declines stay at the unloaded level
  (run-to-run spread 12-16%); at equal priority they rise to 47% (+31 points) because the Watcher slows to ~1.4 s per
  reading and waits time out as `stale`. The gate stays safe in every setting: 0 wrong allows.
- QNX vs Mac MediaPipe values on the same frames: yaw p95 1.0° (max 7.5°), pitch p95 0.9°, blink p95 0.07.
- `pidin-during.txt` in each run proves the priorities and CPUs in effect. This image has only single-CPU clusters,
  so "cores 0-2" for the Watcher cannot be set (`on -R 7` → "Invalid cluster runmask"); it runs unpinned.
- Equal-setting pitfalls found: hogs at RR 20 starve sshd (prio 10) and the run script itself; the script now
  re-runs itself at RR 40, runs detached, and the hogs stop on their own (a first attempt left them spinning).

`sh run_faults.sh` (go/no-go criterion 4, real chain, one still photo replayed): **26/26.**
F1, F2, Watcher crash and resmgr killed each decline within 2.76 s, resmgr hung within 3.03 s (bound F + 1 = 3.5 s),
3 requests each; the chain allows again after each recovery; F3 (same pixels, fresh stamps) is allowed, the shown
non-detection; root cannot open `/dev/attention` for writing (EACCES); 23 decisions, none twice; 8 actions, one per ALLOW.

Not covered: player access restricted to the Gatekeeper (secpol or `ConnectClientInfo`) — every process runs as
qnxuser, so per-process uids come first; the printed-photo non-detection; held-out session B.

# Held-out session B (recorded 2026-12-06 evening; limits.lock sha256 1d5a6860…27a6)

Go/no-go criteria 2-3. Thresholds unchanged since the afternoon lock. Two changes were made after B was recorded and
before any B result was used, both disclosed:
1. Pose rule (owner approved): the forward-pose median within 5 deg of A's replaces the first 5 s of video within 3 deg.
   That window is the camera warm-up and spoken intro, and it swung 4-9 deg within A itself. The statistic and the
   tolerance were chosen from A and C only. B take 1 still fails (+7.0 deg yaw, not scored,
   `B-2026-12-06-pose-fail`); take 2 passes (+4.7 / +0.3).
2. Labeller fix (`tools/sweep/label.py` TURN_SIGN): the turn deviation is now signed in the cue's direction. The
   unsigned version labelled a driver's overshoot on the way back as the mirror-left event at 140 s, which caused all
   10 "classifier" wrong allows in the first score (14 wrong allows, 20.7% false declines). A and C labels are
   byte-identical after the fix (lock input hashes unchanged); B changed in 30 samples (old labels kept as
   `labels.pre-signfix.csv`).

| Run | Requests | Wrong allows | False declines |
|---|---|---|---|
| sweep simulation, B + C[0.5-1] (`sweep.py score`) | 3930 | 4 / 1260, all "sampling" (0 classifier, 0 blink-forgiven) | 529 / 2670 (19.8%) |
| QNX replay of B, unloaded (`run_replay.sh B.rgb limits.lock none`) | 263 | **0 / 62** | **31 / 166 (18.7%)** |
| QNX replay of B, prio + 4 hogs | 261 | 0 / 64 | 35 / 160 (21.9%) |

QNX vs Mac values on B: yaw p95 0.93 deg, pitch p95 0.77 deg. Waits after the transcript p95 2.10 s, max 2.49 s,
0 over F. Logs: `out/replay-B/`.

Verdict: criteria 2 and 3 pass, both only just. The 4 sampling wrong allows in the simulation are readings that
landed either side of a short glance; the reading rate (one per ~0.6 s), not a threshold, sets them. The prio run
under load (21.9%) is within the run-to-run spread seen on A (12-16% unloaded across two runs).

Decision 2026-12-07 (owner): wait=1 stays (decide only after a reading captured at/after the transcript, ~1.1 s).
All results above were measured with it. limits.lock's comment "needs the owner's yes" is left as is to keep its sha.

# Dec 7 spikes (Mac only, no VM)

**With/without pair** (`tools/replay/score.py`, NAIVE line), held-out B on QNX: a naive gate ("is the newest
reading FORWARD when the transcript arrives?") on the same logs wrongly allows 18 of 62 should-decline requests
unloaded (21 of 64 with priorities + load); the gate allows 0 of 62 (0 of 64). Naive false declines 7.8% vs 18.7%.

**Identical frames:** 0 identical neighbouring frames among the sampled frames of A, B and C (B's raw 30 fps video
has 4 repeats in 11,149). A "frozen picture" rule on bit-identical consecutive frames cannot touch the scored sessions.

**DrivFace (UCI, outside labels)**, protocol fixed in advance (`tools/drivface/run.py` docstring), Mac run with
MediaPipe 0.10.30, `limits.lock` 1d5a6860…: 12 of 60 look-away frames called FORWARD (47 AWAY/CLOSED, 1 UNKNOWN);
1 of 11 look-away runs allowed a command; 525 of 546 frontal frames called FORWARD (96%). Target was 0 and 0: missed.
Per protocol the result stands and is reported as is; the lead number becomes the with/without pair.
Why (diagnosis after the run, nothing changed): MediaPipe measures DrivFace's labelled 30-45 deg turns as small as
5-30 deg (looking-right) and 20-34 deg raw (looking-left), so after the per-driver pose offset 8 looking-left and 4
looking-right frames fall inside our FORWARD band. Per-frame numbers: `tools/drivface/result-mac.csv`.

**Correction (Dec 7, written before re-scoring): B's five phone cues were labelled FORWARD.** `label.py` kept
the Nov 24 "phone at the ear" exception for every session except C, but B (Dec 6) was cued "look down at your
phone" and the driver looked down (pitch +8 to +15 deg at each cue). The exception is now keyed to the Nov 24 cue
wording. A and C labels are byte-identical after the fix; B gains 5 AWAY events (239 samples changed; old labels
kept as `labels.pre-phonefix.csv`). All B numbers above were scored on the wrong labels; the corrected scores follow.

Corrected scores (same runs, same `limits.lock`, fixed labels):

| Run | Wrong allows | False declines | Naive gate on the same logs |
|---|---|---|---|
| sweep, B + C[0.5-1] | 55 / 1516 (classifier 51, sampling 4) | 270 / 2342 (11.5%) | - |
| QNX replay of B, unloaded | **3 / 82** | 11 / 142 (7.7%) | 25 / 82 wrong allows, 0 false declines |
| QNX replay of B, prio + load | 4 / 83 | 17 / 138 (12.3%) | 28 / 83 wrong allows, 1 false decline |

**Go/no-go criterion 2 (0 wrong allows on held-out B) now FAILS; the Dec 6 "GO" is withdrawn.** All leaks are two
of B's five look-downs (cues at 40 s and 53 s): the head pitched only +5 to +8 deg (pitch_down=8), while the
eye-gaze-down score was 0.73-0.77. The tuning set's look-downs (C) were +12 deg or more, so the lock never saw a
gentle eyes-mostly glance. Eye-gaze-down alone is not a clean separator on tuning data (FORWARD p99 0.73 on A,
0.82 on C). Any threshold change now is informed by B, so B would no longer be held out: a new held-out recording
would be needed. Criterion 3 passes more easily (7.7% unloaded).

**New lock (Dec 7, owner's decision "fix it and re-test properly"): `limits.lock` sha256 e3524419…c443.** B moves
into the tuning set; one rule added: a head dip over 2 deg together with eyes looking down over 0.6 is AWAY.
Tuning set A + B + C[0-0.5]: wrong allows 4/2661 (all sampling, 0 classifier), false declines 12.3%. New held-out:
session D (to be recorded, includes quick look-downs) + C[0.5-1]. Every B number above is now a tuning-set number.

**Pre-registration (Dec 8, written before any recording): one-sitting re-record.** D's first take (Dec 7) failed
the pose rule (yaw 6.2 deg off session A, recorded 13 days later); `sweep.py score` exits before scoring on a pose
failure, so it was never scored. The thresholds are absolute angles, so sessions from different sittings cannot be
made to match. Owner's decision: re-record every session in one sitting (Dec 8 evening) and re-tune from scratch.
- Record, in this order and without changing seat or laptop: A, B, C, D (`record_session.py`, seeds 1-4, cues
  unchanged). Before A the live guide reads the sitting's pose; before B, C and D it must hold within 1 deg of it.
- Tuning set: new A + new B + new C[0-0.5]. Held-out: new D + new C[0.5-1]. The Nov 24 / Dec 6 sessions are not used
  (different sitting). `ref_yaw/ref_pitch` = new A's FORWARD median.
- Order of work: all four recorded; only A, B, C extracted and labelled; tune with the same selection rules as the
  earlier locks; write `limits.lock` + sha256 and commit. Only then extract, label and score D, once
  (`sweep.py score`), then the QNX replay (none, prio) with the naive line.
- Redo rule: a session is re-recorded only for a pose failure or cues not followed, and D only before it is scored.
- Go criteria unchanged. Every number above (A load test, B with/without pair, DrivFace) was measured on the old
  sittings and old locks; what the submission claims is re-run on the new sessions.

# One-sitting sessions (Dec 8; `limits.lock` sha256 5394898d…c085)

Recorded A, B, C, D in one sitting; tuned on A + B + C[0-0.5] (lock committed 6bc06a5 before D was extracted).
Pose before D read 1.0-1.5 deg off the pose read before A (the live guide's 1 deg target was not quite met); the
scored pose rule passes: D 0.7 / 1.3 deg, C[0.5-1] 0.9 / 2.2 deg from A's FORWARD median.

**Pre-registered score (as run, stands as recorded):** `sweep.py score limits.lock D C[0.5-1]`: wrong allows
**0 / 1327**, false declines 258 / 2211 (11.7%). Output: `out/score-D-2026-12-08.txt`.

**Correction (written after that score, before any re-score): the labeller dropped eyes-mostly look-downs.**
`label.py` measured look-downs by head pitch only, with an 8 deg minimum peak; a smaller peak is labelled SKIP
("cue not performed") and excluded from scoring. Three look-down cues were performed with the eyes and a small head
dip and so were excluded: D phone at 173 s (pitch dip 7.6 deg, eye-look-down 0.27 -> 0.88), D glance-down at
236.6 s (dip 3.5 deg, 0.30 -> 0.90, ~0.7 s), C phone at 137.7 s (held-out half; 0.33 -> 0.89). A and B had none.
Those readings come out CLOSED (looking down lifts the blink score to 0.65-0.8), not FORWARD, so the open question
is whether the short glance is forgiven as a blink.
Fix (fallback only): when the pitch peak is under 8 deg, the eye-look-down score (min of left/right) is used with
the same half-peak rule; minimum rise 0.45 over the 2 s before the cue. 0.45 is from the tuning set only: on
FORWARD samples the rise over the previous 2 s has p99 0.41 (A), 0.42 (B), 0.46 (C[0-0.5]). Old labels are kept as
`labels.pre-gazefix.csv`. Thresholds are not changed. Both scores are reported below.

Scores (same `limits.lock` 5394898d…; QNX logs `out/replay-D/`, both label sets scored on the same runs):

| Run | Labels | Wrong allows | False declines | Naive gate, same logs |
|---|---|---|---|---|
| sweep, D + C[0.5-1] | pre-registered | 0 / 1327 | 258 / 2211 (11.7%) | - |
| sweep, D + C[0.5-1] | corrected | 21 / 1477 (all sampling; classifier 0, blink-forgiven 0) | 277 / 2315 (12.0%) | - |
| QNX replay of D, unloaded | pre-registered | 0 / 89 | 14 / 194 (7.2%) | 18 / 89 wrong allows |
| QNX replay of D, unloaded | corrected | **1 / 96** | 15 / 199 (7.5%) | 22 / 96 wrong allows |
| QNX replay of D, prio + 4 hogs | pre-registered | 0 / 82 | 10 / 185 (5.4%) | 12 / 82 wrong allows |
| QNX replay of D, prio + 4 hogs | corrected | 0 / 87 | 10 / 191 (5.2%) | 14 / 87 wrong allows |

QNX timing (unloaded / prio): reading gap p95 0.70 / 1.02 s, waits after the transcript max 1.61 / 2.15 s, 0 over F.
The one wrong allow (unloaded, request 91d0eb07): D's 0.7 s "glance down at your phone" at 239.5-240.2 s. Exactly
one reading landed inside it and came out CLOSED (eyes down lift the blink score); `decide()` forgave it as an
isolated blink and allowed. That is the blink-forgiven cause, which go requires to be 0. **Verdict: on the
pre-registered labels criterion 2 passes (0 wrong allows everywhere); on the corrected labels it fails by one
request in the unloaded QNX run.** Nothing was retuned; D is now spent as a held-out session. Decision is the owner's.

**Owner's decision (Dec 8): accept and move on.** The one miss is reported as a known limit: a look-down shorter
than the gap between readings (~0.6-0.7 s) can look exactly like a blink (blinks also score eyes-down 0.67-0.84 in
the tuning set), so `decide()` may forgive it. Headline: held-out D on QNX, 95 of 96 should-refuse commands refused
(naive gate: 74 of 96) and 184 of 199 should-allow commands allowed. No re-test; feature work starts Dec 9.

# Dec 9: "go" commands, independent Checker, `make judge`

- QNX chain checks with the Dec 8 build (voice "go" commands added; `sh run_gate.sh 2.5 3 0.4 1` and `... 0`):
  **33/33 in both modes** (the 29 earlier checks plus: 'faster' while looking away declines; 'slower' and 'cancel'
  while looking away are allowed as reduces-risk; 'resume' while forward is allowed). Logs: `evidence/chain-wait*/`.
- Independent Checker (`tools/checker/check.py`, the rule re-written in Python, evidence from the resmgr's own
  log): 0 violations on every recorded QNX run when given the limits that run used: chain runs (2), D replays
  (none, prio), B replays (none, prio), A load test (none, prio, equal), fault run, A replay and Nov 20 run (the last
  two at F 2.0 / G 2.5; with today's F 2.5 the Checker flags one decision each, as it should).
- The Checker catches all six forged copies of a D log (`tools/checker/tamper_test.sh`).
- `make judge` (no QNX needed, under a second): unit tests, the recorded chain checks, the Checker over `evidence/`,
  the forgery test.
- Hero frame (Dec 9): `docs/hero.png` is a QNX `screenshot` of `hero` on Screen in the VM, drawn from the QNX
  replay of the Dec 8 session A with the demo words (`run_replay.sh A.rgb limits.lock none go`). Scored on Dec 10
  (`score.py` now leaves out "slower" and "cancel", which are allowed whatever the attention, 139 of them, 0
  declined): faster/resume wrong allows **0/57**, false declines 11/65 (16.9%); the naive gate on the same run
  wrongly allows 11/57. That run: 281 decisions, Checker 0 violations; logs in `evidence/replay-A-go/` (the picture regenerates
  from them with `make hero && ./out/hero evidence/replay-A-go --pick faster --out x.ppm`). QNX's printf stops at
  non-ASCII bytes in a format string, so the degree sign and middle dot are passed through %s.

## Dec 10: live path over the network (no camera or mic yet)

The QNX frame source gained a live input (`frame_source tcp:<port>`): each arriving frame drives the loop, capture
time is the arrival time, and whole frames queued behind a newer one are skipped and counted (`SKIP n`), so a queue
never publishes an old picture as fresh; end of stream publishes nothing further. The Mac side:
`tools/live/send_frames.py` (camera through the recordings' exact crop, or a .rgb file paced at 10 fps) and
`tools/live/listen.py` (START at voice onset from audio energy; Vosk small-en, offline, grammar limited to
resume/faster/slower/cancel, gives the TRANSCRIPT word; audio never stored or sent).

Listener alone, 50 `say` words in a WAV, no network (`make_test_wav.py`): 50/50 words right; energy onset within
-15..+22 ms of the true voice start; Vosk's word start 30-90 ms before the onset.

Network run (`evidence/live-D/`, `run_live.sh`): session D-2026-12-08 streamed from the Mac over TCP (5179 frames
in 517.8 s; 5166 published, 13 skipped as queued: the SKIP counter is cumulative), requests.py on QNX as in the replays, plus the Listener playing the 50 words from
the Mac over UDP at the same time.
- Checker: 344 decisions, **0 violations** (allow 166, reduces-risk 25, rule declines 153).
- Listener's 50 requests: all decided (43 allowed, 7 declined, 0 lost). Voice onset to START sent: median 63 ms,
  max 128 ms (the lock's onset tolerance is 400 ms). TRANSCRIPT to DECISION on the Mac: slower/cancel median 14 ms
  (max 76); gated words median 1810 ms, p90 2412, max 2741 (the Gatekeeper waits for a camera reading taken after
  the request).
- The Watcher made 491 readings against 818 in the replay of the same session. The cause was not isolated: the
  Mac's load average was ~15 when measured after the run (other work was running), the run also carried twice the
  requests, and the frames came over the network; the load was not measured during the run. The gate declined the affected requests for stale or
  missing readings (stale 17, stale-at-onset 7, gap 2), which is the designed fail-safe, not a wrong allow.
- Pitfalls fixed on the way: QNX needs `-lsocket`; the chain started with plain `nohup ... &` over ssh vanished after
  the session closed, so it is launched as `(nohup sh run_live.sh ... &)`.

## Dec 10: the sealed chain (QNX security policy, `policy/attention_gate.pol`)

Every process of the chain runs with its own security type (the scenario runs below use a Watcher stub; the
last run uses the real Watcher and frame source) (`on -S <policy> -T <type> -u <uid>`), and a channel
can be reached only along the chain's arrows: Watcher -> `/dev/attention` <- Gatekeeper <- Bridge, Gatekeeper ->
player. The Watcher runs as uid 1001, the only uid `attn_resmgr` lets write readings. The policy is pushed at run
time (`secpolpush`, once per boot) on the stock image. Evidence: `evidence/sealed/`.

The intruder (`tests/qnx/intruder.c`) tries every door, printing the errno, under each type
(`tests/qnx/run_sealed.sh doors`):

| Process | write readings | read readings | Gatekeeper | player (the car) |
|---|---|---|---|---|
| any user process, **no policy** (before) | reached | reached | reached | **reached: the player acted on a forged FASTER** |
| untyped user process | refused | refused | refused | refused |
| `intruder_t`, `frames_t` | refused | refused | refused | refused |
| `bridge_t` (network-facing) | refused | refused | reached | **refused** |
| `watcher_t` (uid 1001) | reached | reached | refused | refused |
| `gate_t` (positive control) | refused (uid) | reached | refused | reached |
| untyped root | refused (uid) | reached | reached | reached |

Refusals are EPERM from the policy (EACCES "Permission denied" where the resource manager's uid check refuses).
Untyped root is not controlled: QNX's manual says processes from the startup script keep the default abilities and
a production image starts every process with a type (`pidin -f a_n` shows none untyped), and root can start a
process as any type with `on -T`. That part is a limit of this stock image, not shown here.

On the sealed chain, the gate scenarios (`run_sealed.sh scenarios`, limits from limits.lock; the Watcher is the
scenarios' stub there) pass **33/33**, and the Checker finds 0 violations in that run.

**The whole chain sealed, real Watcher and frame source** (`AG_SEAL=attention_gate.bin sh run_live.sh`; evidence
`evidence/sealed-live/`): the frame source (`frames_t`) takes session C over TCP from the Mac
(`send_frames.py --file`, 1269 frames in 127 s), the MediaPipe Watcher (`watcher_t`, uid 1001) writes the
readings, and `requests.py` sends the demo words to the typed Bridge. 96 decisions, Checker 0 violations; scored
against C's labels: wrong allows **0/17**, false declines 3/29 (the naive gate: 6/17 wrong allows). The frame
source needed `nonroot network/jailroot` like the Bridge. The monitor's only refusals were the Watcher trying to
run `fc-list` (matplotlib's font cache, not used) and one `io` port probe; neither is needed. The Mac's load was
about 6 during this run, so the Watcher managed one reading per 0.6 s (p50). `secpolgenerate`, run after the push as its own type (monitoring
mode), recorded refusals only for the intruder's attempts (`secpolgenerate-missing-rules.txt`): the chain needed no
rule beyond the policy.

How the policy was found (four reboots, each push is final for its boot):
- A typed process cannot open any socket: under a policy io-sock gives sockets only to types holding its own
  ability `network/jailroot`. secpolgenerate reported it as "ability id 90", named with `procmgr_ability_lookup()`;
  a custom ability must be declared (`ability network/jailroot;`) and, for a non-root process, granted with the
  `nonroot` qualifier.
- Under a pushed policy even root cannot attach a new path, so monitoring tools must be typed in the policy
  (`secpolgen_t`, rules from the QNX security manual); secpolgenerate needs `-S <policy>` to name types when the
  boot image has no policy.
- A rule `allow default <type>:channel connect` does not open a channel to processes that were never given a type.
- uid 1001 must be able to enter qnxuser's home (`chmod o+x`, done by `run_sealed.sh` and sealed `run_live.sh`).

## Dec 10: frozen-picture rule (fault F3)

Before, a still photo replayed with fresh stamps was allowed: a stuck camera that keeps stamping the same picture
looked attentive (the shown non-detection). The Watcher now marks a reading UNKNOWN when the picture is byte-for-byte
unchanged for 1 s while its stamps stay fresh. A real sensor never does that: across the four recorded sessions
(14,334 frames on the 10 fps grid) one frame equalled the one before it, once, 0.1 s apart.

The fault test's still photo now carries the frame number in its first 3 pixels (`frame_source ... jitter`, a
stand-in for sensor noise), and control mode F3 turns that off. `run_faults.sh`: **30/30**, including "F3 frozen
picture: declines" 3/3 within the 3.5 s bound and "after F3 clears: allowed again". Evidence:
`evidence/faults-frozen/transcript.txt`.

Limit: a camera that freezes while adding noise to every frame, or someone holding up a photo, is not caught. The
frame scan used the recordings (H.264 video through the export crop), not the raw camera; the live camera run will
show whether the rule ever fires on a real, still scene.

# Dec 12: load test re-run on held-out D with the current lock

The Dec 6 load test (A, old lock: 9.3% vs 47%) predated the current thresholds. Re-run on D with `limits.lock`
5394898d… and the Dec 10 build (VM checksums of all 9 run files matched the repo build). `sh run_replay.sh D.rgb
limits.lock prio`, then `equal`, back to back on one boot; unloaded D is the Dec 8 run (not repeated). Mac load
average 8-11 during both runs, mostly the VM itself (QEMULauncher ~240% CPU); nothing else heavy ran.

| D, 4 CPU hogs | Labels | Wrong allows | False declines | Naive gate, same logs | Reading gap p50 / p95 | Waits over F |
|---|---|---|---|---|---|---|
| prio (Gatekeeper FIFO 30 + Bridge 29 pinned, hogs RR 5) | corrected | **0 / 94** | 19 / 201 (**9.5%**) | 21 / 94 wrong allows | 0.70 / 0.93 s | 6 |
| prio | pre-registered | 0 / 86 | 18 / 190 (9.5%) | 20 / 86 | | |
| equal (all RR 20, hogs RR 20) | corrected | **0 / 87** | 36 / 173 (**20.8%**) | 18 / 87 wrong allows | 0.82 / 1.71 s | 34 |
| equal | pre-registered | 0 / 82 | 36 / 169 (21.3%) | 16 / 82 | | |
| unloaded (Dec 8, for reference) | corrected | 1 / 96 | 15 / 199 (7.5%) | 22 / 96 | 0.60 / 0.70 s | |

- Headline: with priorities, false declines stay near the unloaded level; at equal priority they more than double.
  The added declines are mostly `stale` (19 vs 3): the starved Watcher's readings arrive too late. Wrong allows
  stay 0 in both: under load the gate says no more often, never yes wrongly.
- The frozen-picture rule did not fire in either run (0 `frozen` readings), so no decline came from it.
- One run per setting. The prio figure moved from 5.2% (Dec 8, older build) to 9.5% today: that is the run-to-run
  spread to read the gap against; equal is 11 points above prio.
- equal had fewer requests (291 vs 331): the request driver plays the rest of the file after the Watcher is ready,
  and the Watcher took longer to start under equal load.
- The Checker: 0 violations on both (`make judge`). Logs, `pidin-during.txt` and both scores:
  `evidence/load-D-prio/`, `evidence/load-D-equal/`.
