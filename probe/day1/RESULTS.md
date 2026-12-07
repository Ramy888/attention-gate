# Day-1 probe results (2026-11-12)

Target: UTM VM "QNX800-GPU", QNX 8.0.0 x86_64 emulated, 4 vCPUs (pidin info), kernel `procnto-smp-instr`.
Build: `bash build.sh` (qcc in the qnx-build container, `-Wall -Wextra -Werror`, clean).
Runs: `run_probe.sh` (full timeline + kernel trace), `run_hung.sh` (hung-server A/B, no tracing).

| Check | Result | Evidence |
|---|---|---|
| Python writes a reading with plain `open()`/`write()` | PASS | resmgr log `ACCEPT ... obs=164701287 seq=1 ...` |
| C reader: MsgSend `_IO_READ` under TimerTimeout | PASS | client `FORWARD obs=... age=0.057s` every 200 ms |
| Root refused as a writer (open handler checks euid) | PASS | `PermissionError: [Errno 13]`; resmgr `REJECT open-for-write ... euid=0` |
| Watcher slain → UNKNOWN by age (F = 1.0 s) | PASS | `UNKNOWN obs=164701291 age=1.089s (stale ...)` about 1 s after the last reading |
| resmgr SIGSTOP → reader times out (0.5 s) | **FAIL with default resmgr channel; PASS without `_NTO_CHF_UNBLOCK`** | see below |
| resmgr killed → reader gets an error → UNKNOWN | PASS | `UNKNOWN server error: Bad file descriptor` |
| tracelogger on the quick-start image | PASS (kernel events); user events (`trace_logf`) not tried yet | `trace.kev` 4.3 MB in 3 s (`-w`), decoded with the SDP's host `traceprinter` |

## Finding: a resource manager can veto its clients' timeouts
`dispatch_create()` gives the resmgr a channel with `_NTO_CHF_UNBLOCK`. When the reader's TimerTimeout
fires while it is reply-blocked, the kernel does not unblock it: it sends the server an unblock pulse and
waits for the server to answer. A stopped (or hung) server never answers, so the reader stays blocked.

Kernel trace (run_probe.sh, during the SIGSTOP):
```
SYSTEM  :TIMER        pid:1183780 (attn_client) timer_id:-1 ... ACTIVE   <- TimerTimeout fired
THREAD  :THRUNNING    pid:1183780
COMM    :SND_PULSE_UN scoid:0x00010001 pid:1110049 (attn_resmgr)        <- unblock pulse to the server
THREAD  :THREPLY      pid:1183780                                      <- back to reply-blocked
(attn_resmgr pid:1110049 is THSTOPPED)
```

A/B (run_hung.sh, SIGSTOP for 3 s, no tracing):
| resmgr channel | Reader during the stop |
|---|---|
| default (`_NTO_CHF_UNBLOCK`) | one MsgSend blocked about 3.2 s; no `ETIMEDOUT` |
| `--abandonable` (`ChannelCreate(_NTO_CHF_DISCONNECT)`) | `ETIMEDOUT` after 501-502 ms on every call |

Official behaviour (QNX 8.0 `ChannelCreate()` reference, https://www.qnx.com/developers/docs/8.0/com.qnx.doc.neutrino.lib_ref/topic/c/channelcreate.html):
with `_NTO_CHF_UNBLOCK` a REPLY-blocked thread that would unblock (signal or kernel timeout) stays blocked and
a `_PULSE_CODE_UNBLOCK` pulse goes to the channel; without it the sender unblocks and the server's later
`MsgReply` fails. Matches the trace.

**Design consequence:** the attention resmgr creates its own channel without `_NTO_CHF_UNBLOCK`, so a
reader's TimerTimeout always holds. Its read handler is stateless, so a reply to an abandoned client is
harmless. This is a QNX-specific property to show judges (pairs with premise 3, reviewer note R2-27).

## Notes
- **A hung resmgr also stalls the Watcher.** After SIGCONT the first reading was about 2.9 s old: the Python
  writer's `os.write()` was blocked for the whole stop. Accepted for now (it is the fault under test, and the
  gate sees it as staleness); if it matters, the Watcher's write gets its own timeout.
- **vCPUs are probably not parallel.** UTM config: `CPUCount 4`, `ForceMulticore false`, extra arg `-cpu max`.
  Without Force Multicore, QEMU normally runs an x86 guest on an ARM host with single-threaded TCG (vCPUs take
  turns on one host thread), so "pinned to its own core" gives no real isolation. Guest priorities still
  apply. Not verified by measurement yet. Turning on Force Multicore is a VM setting for the owner to decide;
  it affects premise 3 and reviewer note R2-18.
- Restarting the Python stub took about 2.5 s on the emulated CPU before its first reading.
- Docker's I/O errors needed a full Docker Desktop restart (a container restart was not enough).
- Not done today: measuring vCPU parallelism (run 3 hogs, watch QEMULauncher CPU% on the Mac exceed 100%),
  `trace_logf` user events. Both carried to Nov 13.
