# Demo video plan: Attention Gate (QNX Global Hackathon)

Built on the house template (beats, kit, Remotion pipeline). Rules from Devpost: under 3:00, English, shows the
project working; the description points at the QNX proof. Target **2:40**, hard cap 2:55.

Status: **draft for approval** (checkpoint 1: plan, numbers and script). Nothing paid runs before it.

## The one line

**AI watches the driver. A plain C rule on QNX decides, and it refuses to act on evidence it cannot prove is fresh.**

## Beats

| # | Time | On screen | Source of the footage |
|---|---|---|---|
| 0 Cold open | 0:00-0:08 | The driver (Ramy) glances down at a phone and says "faster". Cut to the hero panel: **DECLINED**, "looked down". | Live camera session (S1), hero rendered from that run's QNX logs |
| 1 Aha | 0:08-0:24 | Same driver, eyes on the road, "faster": **ALLOWED**. Then "slower" while looking away: allowed, never held. Lower third: "Attention Gate · runs on QNX 8.0". | S1 |
| 2 Core flow | 0:24-0:54 | Zoom into the hero's timeline: the request window from voice onset, each reading a tick with its capture time, the one that broke the rule highlighted. Second shot: a blink forgiven, a frozen camera declined (UNKNOWN). | Hero frames rendered from S1 logs and from `evidence/faults-frozen` |
| 3 Proof | 0:54-1:14 | Number cards counting up (see the numbers sheet). The naive gate beside ours. | Cards; source lines from `tests/qnx/RESULTS.md` |
| 4 How it works | 1:14-1:38 | Animated diagram: Watcher → `/dev/attention` → Gatekeeper ← Bridge ← Listener; Gatekeeper → car; Checker reading the logs. QNX feature named on each node. | Remotion SVG, from the README diagram |
| 5 QNX, where judges score it | 1:38-2:22 | (a) Load: 4 CPU hogs; with priorities the gate keeps up, at equal priority it starves (bar pair + `pidin` capture). (b) Security policy: the intruder before (the car acts on a forged "faster") and after (refused); terminal cards. (c) Kill the Watcher: declines within 3 s. (d) The Checker catching a forged log. | Terminal cards from saved captures in `evidence/` and a re-run of `run_sealed.sh doors` |
| 6 Breadth | 2:22-2:32 | "The same gate fits a robot's go, a pump, a crane." One card. | Card. **Cut first.** |
| 7 Close | 2:32-2:42 | The one line, then the end card: repo URL, "Automotive & Mobility", "QNX 8.0 · resource manager · message passing · real-time priorities · security policy · Screen". Hold 5 s. | Card |

Cut order when over time: beat 6, then (d) in beat 5, then the blink shot in beat 2, then holds.

## Numbers sheet (every on-screen number; source in brackets)

| Number | Value | Source |
|---|---|---|
| Held-out D, should-refuse requests refused | 95 / 96 | RESULTS.md "One-sitting sessions", QNX replay of D unloaded, corrected labels |
| Naive gate on the same logs | 74 / 96 | same table (22 wrong allows) |
| Should-allow requests allowed | 184 / 199 | same run (15 false declines, 7.5%) |
| Faults declined, chain recovers | 30 / 30 | `evidence/faults-frozen/transcript.txt` |
| Decline time after a fault | under 3.1 s (bound 3.5 s) | same transcript |
| False declines under load: priorities vs equal | 9.5% vs 20.8% (0 wrong allows in both) | RESULTS.md "Dec 12 load test on D"; `evidence/load-D-prio`, `evidence/load-D-equal` |
| Wrong allows under load | 0 in every setting | same |
| Sealed chain, live frames | 0 / 17 wrong allows, 96 decisions | `evidence/sealed-live/` |
| Checker violations | 0 over every recorded QNX run | `make judge` |
| Forged logs caught | 6 / 6 | `tools/checker/tamper_test.sh` |
| Reading rate | about 1 every 0.6 s | RESULTS.md timing |

## Script (approved Dec 12; 1,543 characters, every line 13 characters per second or less; timed copy in `narration.json`)

| # | Slot | Narration | On screen |
|---|---|---|---|
| L01 | 0:00.9 | (spoken in the opener scene: "Faster.") | Opener: AI-generated driver, real panel on the car screen |
| L02 | 0:05-0:08 | Should the car listen? | DECLINED · looked down |
| L03 | 0:08.5-0:15 | Attention Gate acts only if it can prove you were watching the road. | S1 forward, "faster" → ALLOWED |
| L04 | 0:15-0:21 | The whole time you were asking, not just the moment it heard you. | window bar fills from voice onset |
| L05 | 0:21-0:24 | Slower and cancel always pass. | "slower" while away → ALLOWED · reduces risk |
| L06 | 0:24.5-0:32 | The camera's AI turns each frame into a reading: forward, away, eyes closed, or unknown. | readings ticking onto the timeline |
| L07 | 0:32-0:40 | Each reading keeps its frame's capture time, so a late or repeated frame never looks current. | capture-time labels, a repeated frame greyed |
| L08 | 0:40-0:47 | The window opens when your voice begins, and the decision waits for one more reading. | onset marker, the reading after the transcript |
| L09 | 0:47-0:54 | Anything missing, late or frozen is a no. You just ask again. | frozen camera → UNKNOWN → DECLINED |
| L10 | 0:54.5-1:03 | On a session held out from tuning, it refused ninety-five of ninety-six commands it should have refused. | 95/96 counter; naive 74/96 beside it |
| L11 | 1:03-1:08 | A gate checking only the latest reading: seventy-four. | naive bar |
| L12 | 1:08-1:14 | Every fault we threw at it, it declined, then recovered. | 30/30 |
| L13 | 1:14.5-1:24 | The AI runs on QNX, but it doesn't decide. A plain C rule does. | diagram: Watcher → /dev/attention → Gatekeeper |
| L14 | 1:24-1:38 | Readings go through a resource manager only the Watcher may write to; requests and decisions travel by QNX message passing, every wait with a timeout. | nodes light up with "resource manager", "MsgSend", "TimerTimeout" |
| L15 | 1:38.5-1:50 | Under heavy CPU load, real-time priorities keep the gate on time. At equal priority, the AI starves, and false declines more than double, to twenty-one percent. | bars 9.5% vs 20.8%, `pidin` card |
| L16 | 1:50-2:00 | It still never allows wrongly. It just says no more often. | "0 wrong allows" in both |
| L17 | 2:00-2:12 | Without a security policy, any process could make the car act on a forged command. With one, only the Gatekeeper can reach the car. | terminal: REACHED player → REFUSED |
| L18 | 2:12-2:22 | And a separate checker re-verifies every decision from QNX's own logs, and catches forged ones. | Checker output, 6/6 caught |
| L19 | 2:22-2:32 | The same gate fits any command that should only run while someone is watching. | robot go, pump, crane (cut first) |
| L20 | 2:32.5-2:38 | AI watches the driver. A plain C rule on QNX decides. | the line, then the end card |

Pace checked. L15 was rewritten Dec 12 for the D load test (13.9 characters per second, the fastest line) and needs
re-voicing; L16 still holds (0 wrong allows in both settings).

## Footage to capture

1. **S1, live camera session (needs Ramy at the Mac, ~10 min):** `tools/live/drive.sh` on the sealed chain, plus
   a camera recording of the driver for the video (kept in `~/attention-gate-private/`, never committed). Cues to
   act: glance at a phone + "faster"; forward + "faster"; look left + "slower"; blink; forward + "resume". Ramy
   consented to his face in the demo video only.
2. **Hero frames:** done (`hero --video`): the run as the `--follow` Screen window would have drawn it, one frame
   per 1/fps of log time, straight into ffmpeg (nothing large on disk):
   `out/hero <run dir> --video 30 [--from s] [--to s] --label "…" | ffmpeg -f rawvideo -pix_fmt rgb24 -s 1280x800 -r 30 -i - -c:v libx264 -crf 18 -pix_fmt yuv420p hero.mp4`.
   Renders at about real time on the Mac. QNX Screen capture: done Dec 12, 55 s of the UTM window (QNX desktop, then
   `hero --follow` on Screen over a live demo-word replay of D), `~/attention-gate-private/footage/qnx-screen-live.mov`;
   the bottom ~20 px of the hero window are cut by the VM display, so use it for "this runs on QNX" shots and the
   Mac render for close-ups.
3. **Terminal captures:** `run_sealed.sh doors` before and after, `run_faults.sh`, `make judge`, `pidin` under
   load: all already saved in `evidence/` or re-run and saved as text, never typed by hand.

## Published

- **Dec 12, v2 (current):** https://youtu.be/xPnHD5uxpc4, public (switched Dec 12 for Devpost, which refuses unlisted videos), on the Per Second channel. 2:53, 1080p, -14 LUFS:
  logo, the narrated question ("Cars today keep voice assistants away from driving. What would it take to let one
  listen?", 89 characters, Cartesia), then the opener; ends on the logo. Replaces v1 (ZCMvePzt8fE, 2:47, deleted). AI use disclosed ("Yes"); not made for kids; YouTube checks: no issues found. The end card names
  `github.com/Ramy888/attention-gate`, which must exist before the video is shared. Final file:
  `video/edit/out/attention-gate-demo-v2.mp4` (not committed).

## Opener (Dec 12, approved)

A 5 s dramatization, labelled on screen: Ramy at the wheel looks at a phone and says "Faster."; the camera glides to the
car's centre screen, which shows the **real** hero render of `evidence/replay-A-go` (55.6-60.7 s of log time), where
that "faster" is declined for looking away; then a match cut to the same request full screen.
- Start frame: Higgsfield Nano Banana Pro (face reference from the Black Box clip); video: Seedance 2.0, 5 s, with
  "Faster." in Ramy's cloned voice (Cartesia) as the audio reference. Sources stay in `~/attention-gate-private/opener/`.
- Screen insert: `tools/opener/track.py` finds the glass per frame (saturated dark navy, opened, most rectangular blob),
  `comp.py` warps each panel frame onto it at 1080p, `debug.py` draws the tracked quad for checking. Needs
  `opencv-python-headless` and `numpy` in a throwaway venv.
- L01 is no longer narrated; `build-data.mjs` captions it as "Faster." and the edit mutes the narrated L01.

## Open decisions for Ramy

- **Voice: decided Dec 12.** Cartesia, Ramy's cloned voice; full narration recorded and approved (160 s, 0 flagged lines),
  kept in `~/attention-gate-private/narration/`. A re-voiced line is asked first with its character count.
- **Face:** you on camera in the cold open and aha beats (S1), as agreed for the demo video only.
- **Music:** a free track (YouTube Audio Library or Pixabay) unless you want a generated one.
