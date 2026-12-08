# Spike (c), Dec 8: SLM, security policy, `on -T`, Screen capture (stock QNX 8.0 quick-start image, UTM VM)

| Question | Answer |
|---|---|
| Is `slm` on the stock image? | Yes: `/proc/boot/slm` runs the image's own boot (`/proc/boot/slm.cfg`), `slmctl` present. |
| Does the image ship a security policy? | No (`/proc/boot/secpol.bin` absent, "There is no default security policy"). |
| Can a policy be pushed without rebuilding the image? | Yes: `secpolpush <file>` as root at runtime. Only once per boot ("File exists" on a second push); a reboot clears it. |
| Does `on -T` work? | Yes, with `-S <policy file>` (it looks names up in `/proc/boot/secpol.bin` by default). A non-root user cannot use it ("Operation not permitted"). |
| Can only the Watcher's type reach `/dev/attention`? | Policy `spike_policy.txt` (compiled in the SDP container with `secpolcompile`), `attn_resmgr` started as `attn_t`: |

| Client opening `/dev/attention` | Result |
|---|---|
| `watcher_t` (allowed by `allow watcher_t attn_t : channel connect`) | opened |
| `intruder_t`, started by root | **refused** (Operation not permitted) |
| untyped user process (qnxuser) | **refused** |
| untyped root process | opened: processes with no type (ID 0) keep root's default abilities |
| non-root user borrowing `watcher_t` with `on -T` | refused (needs the settypeid ability) |
| root borrowing `watcher_t` with `on -T` | opened: root can start anything as any type |

Wording for the claim: every typed process other than the Watcher is refused, even when started by root. Root can
still start a process as the Watcher's type, and untyped root processes are not controlled; a production image
gives every process a type at boot (`pidin -f a_n` shows none untyped) and keeps settypeid away from them.
Pitfalls: a type with no rule at all is rejected by `on` ("Security type invalid"); give it at least one rule.

Screen: `screen_probe.c` (a plain C window, pixels written by the CPU, `-lscreen`) shows in `screenshot`
(1280x800 BMP; `screenshot` needs root, the window itself runs as qnxuser in group `screen`). Screen was already
running in the GPU VM (`graphics-virtio-virgl.conf`).
