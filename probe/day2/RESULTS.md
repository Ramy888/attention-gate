# Day-2 probe results (2026-11-13)

Target: UTM VM "QNX800-GPU", QNX 8.0.0 x86_64 emulated, 4 vCPUs. Build: `bash build.sh` (clean, `-Wall -Wextra -Werror`).
Run: `run_day2.sh` on the VM: `frame_source` → `/dev/shmem/attn_frames` → `watcher.py` (MediaPipe Face Landmarker)
→ `/dev/attention` (day-1 `attn_resmgr --abandonable`) → day-1 `attn_client` polling every 200 ms with freshness limit 2.0 s.
Input: one still face photo (320x400 raw RGB, kept outside the repo) replayed at 10 fps, so frames are identical but the
sequence advances. Logs from the passing run: `out/run3/` (gitignored).

## Nov 13 pass check
| Check | Result | Evidence (reader clock) |
|---|---|---|
| Still but live scene stays FORWARD | PASS | 0-30 s: every poll FORWARD; all 99 readings FORWARD (yaw 1.4°, pitch 5.5°) |
| F1 (no new frames) → UNKNOWN by age | PASS | fault at ~30.0 s → `UNKNOWN ... age=2.144s (stale)` at 32.1 s; FORWARD again at 41.1 s, 1.1 s after the fault cleared |
| F2 (previous frame re-delivered, older seq and capture time) → UNKNOWN by age | PASS | fault at ~55.0 s → UNKNOWN at 57.0 s; FORWARD again at 66.0 s |
| Watcher publishes only newer frames | PASS | reading seqs strictly increasing; the Watcher skipped every F2 frame (seq not newer), so the resmgr saw nothing to reject (0 REJECT) |

F2 was caught by the Watcher's seq check, then by age. The resmgr's "capture time went backwards" check was not
exercised. Note: that check uses `<`, so a re-delivered frame with an *equal* capture time would be accepted; it is
still caught by age.

## Measured timing (healthy, host not loaded)
| Quantity | p50 | p95 | max |
|---|---|---|---|
| MediaPipe inference per frame (VIDEO mode) | 625 ms | | 913 ms |
| Reading age when written (capture → write) | 685 ms | | 930 ms |
| Newest reading's age when the reader polls | 1.008 s | 1.346 s | 1.809 s |
| Capture-to-capture gap between consecutive readings | 0.60 s | 0.80 s | |

**Consequence for the Nov 15 lock:** F must be above ~1.8 s or a healthy pipeline declines (with F = 1.0 s every
reading would go stale before the next one lands). The natural gap between readings is only 0.6-0.8 s, so the design's
"F < G" forces G ≥ ~1.9 s. That is workable (G only matters when readings go missing), but it must be a deliberate
choice on Nov 15, not a surprise. Detection latency for F1/F2 is bounded by F + the reader's poll interval + one frame interval (≈ F + 0.3 s here: measured 2.1 s and 2.0 s with F = 2.0). Watcher speed does not enter it, because age counts from capture.

## Findings
- **VIDEO mode is required.** Same input in IMAGE mode took ~2 s per frame (face detector every frame). The Nov 10
  figure of 0.6 s was VIDEO mode, which tracks the face between frames. Timestamps come from the frame's capture time.
- **Python `mmap` with length 0 fails on QNX shared memory** (`OSError: [Errno 22]`); the Watcher sizes the mapping
  from the header it reads with `os.pread`.
- **Host load distorts emulated timing badly.** Seven orphaned `esbuild` processes on the Mac (load average ~29) made
  inference 1.8-5.2 s per frame and the reader UNKNOWN most of the time (`out/run2/`). With the owner's approval they were
  force-killed (they ignored SIGTERM); run 3 is the clean one. `make judge` and every measured run should print the host
  load average first.
- **vCPUs run in parallel** already (multi-threaded TCG): with 4 guest spinners QEMU had 4 busy host threads and total
  throughput was 3.4x one spinner (2.94M vs 0.855M loop iterations in 15 s). UTM's Force Multicore is not needed.
- **`trace_logf` works as an unprivileged user.** 15 of 20 events captured (`USREVENT ... EVENT:100 STR:"gate req=..."`).
  The 5 lost ones were sent before tracelogger was recording: start it about 2 s early. Three events decoded without
  `STR:` (data words intact): strings whose length is a multiple of 4 lose their NUL. Pad the format or use `trace_logi`.
- Docker's disk I/O errors came back; a full Docker Desktop force-restart fixed them again.

## Shared-memory layout (`frames.h`)
Two slots plus a 72-byte header. Writer (seqlock): set the slot's `seq` to 0, write pixels, write `{seq, capture_ns,
frame_index}`, then publish `latest_seq`. Reader: `L = latest_seq`; accept the copy only if the slot's `seq == L` both
before and after copying. Relies on x86 ordering for the Python side (no barriers there).

## Not done today
- Priorities and pinning (all processes ran at default priority as qnxuser); that is Nov 16.
- AWAY and CLOSED were not exercised (one frontal still); they need the labelled sessions on Nov 15.
