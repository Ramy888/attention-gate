# Codelab: seal a QNX 8.0 app with a security policy

**What you'll do:** take a small multi-process QNX 8.0 app in which any process can reach any other, and lock it
down so that each process can reach only the channels it needs. You'll check the result with an "intruder" program
that tries every door, and you'll use `secpolgenerate` to find the rules you missed. Along the way you'll hit the
trap that cost us four reboots: **with a policy pushed at run time on the stock image, a typed process cannot open
a socket until you grant io-sock's `network/jailroot` ability.**

**Time:** about 45 minutes. **Level:** you can build and run a C program on QNX 8.0.

**You need:**
- QNX 8.0 on any target (we used QNX 8.0 x86_64 in a QEMU VM, built from the SDP's QEMU image) and root on it.
- QNX SDP 8.0 (`qcc`, and `secpolcompile`, which the SDP ships both as a host tool and as a target binary in
  `target/qnx/x86_64/usr/bin`).
- The example: `git clone https://github.com/Ramy888/attention-gate`. Every file named below is in that repo, and every
  output shown is copied from a real run in `evidence/sealed/`.

Everything here uses the stock QNX 8.0 image: the policy is pushed at run time, with no custom boot image.

---

## 1. The example app and its arrows

Attention Gate is five processes that pass messages along fixed paths. Writing those paths down is the whole design of
a policy, so start here:

```
Watcher ──write──▶ /dev/attention ◀──read── Gatekeeper ◀──MsgSend── Bridge ◀── UDP (network)
                   (attn_resmgr)                │
                                                └──MsgSend──▶ player (the car)
```

| Process | Source | What it serves | What it must reach |
|---|---|---|---|
| `attn_resmgr` | `src/attn_resmgr.c` | the path `/dev/attention` | nothing |
| Watcher | `probe/day2/watcher.py` | nothing | `/dev/attention` (write) |
| Gatekeeper | `src/gatekeeper.c` | the name `attn_gate` | `/dev/attention` (read), the player |
| Bridge | `src/bridge.c` | nothing | the Gatekeeper, and a UDP socket |
| player | `src/player.c` | the name `attn_player` | nothing |

The rule we want: **only the Gatekeeper can make the car act, and the network-facing Bridge can reach nothing
but the Gatekeeper.** If someone takes over the Bridge from the network, they still can't drive the car directly.

Build the binaries and the test intruder:

```sh
make qnx    # qcc -Vgcc_ntox86_64: attn_resmgr, gatekeeper, bridge, player, intruder, hero → out/qnx/
```

Copy `out/qnx/*`, `tests/qnx/*` and `policy/attention_gate.pol` into one directory on the target.

## 2. See the problem first

`tests/qnx/intruder.c` is about 60 lines. It tries each door and prints `REACHED` or `REFUSED` with the errno:
it writes a fake reading to `/dev/attention`, opens it for reading, sends the Gatekeeper a forged request, and sends
the player a forged "faster" action with `name_open` + `MsgSend`.

Start the chain with no policy and run the intruder as an ordinary user:

```sh
sh run_sealed.sh doors
```

Real output (`evidence/sealed/doors-before.txt`):

```
== untyped qnxuser
REACHED attn-write write returned 32
REACHED attn-read opened
REACHED gate MsgSend 0, decision: no-start
REACHED player MsgSend 0, player result 1 (the car acted on a forged FASTER)
```

Any user process can drive the car. Unix uids alone don't fix this: `name_attach` channels are open to every
process by default.

## 3. Write the policy: one type per process

Open `policy/attention_gate.pol`. A policy has three parts.

**Types.** One per process, plus a test type that should reach nothing:

```
type attn_t;      # attn_resmgr: /dev/attention
type watcher_t;   # the Watcher: writes readings
type gate_t;      # the Gatekeeper
type bridge_t;    # the Bridge (network-facing)
type player_t;    # the player (the car)
type intruder_t;  # a test agent: must reach nothing
```

**Servers: what each one may create.** A process that registers a path or a name needs the `pathspace` and
`public_channel` abilities, plus an `allow_attach` for exactly that path:

```
allow attn_t self:ability { pathspace public_channel };
allow_attach attn_t /dev/attention;
allow gate_t self:ability { pathspace public_channel };
allow_attach gate_t /dev/name/local/attn_gate;
allow player_t self:ability { pathspace public_channel };
allow_attach player_t /dev/name/local/attn_player;
```

`name_attach(NULL, "attn_gate", 0)` ends up at `/dev/name/local/attn_gate`, so that's the path to allow.

**Clients: the arrows.** Each arrow from step 1 becomes one `channel connect` rule, and nothing else is allowed:

```
allow watcher_t attn_t:channel connect;
allow gate_t attn_t:channel connect;
allow bridge_t gate_t:channel connect;
allow gate_t player_t:channel connect;
```

The Watcher (Python with MediaPipe) is also granted `prot_exec`:

```
allow watcher_t self:ability { prot_exec };
```

There is no rule from `bridge_t` to `player_t`. That missing line is the protection.

## 4. Compile and push

```sh
secpolcompile -o attention_gate.bin attention_gate.pol
sudo secpolpush attention_gate.bin
```

> **Tip: use `-m` while you iterate.** We compiled without it, and per the QNX docs a policy compiled without `-m`
> "is immutable and once pushed, cannot be changed". Every missing rule cost us a reboot. The docs say
> `secpolcompile -m` makes a mutable policy that "can be pushed to the microkernel multiple times". We didn't test
> `-m` ourselves, but use it during development and drop it for the final image.

## 5. Start every process with its type

`on -S <policy> -T <type> -u <uid>` starts a program as a given type and user. This is `run_sealed.sh` with the
policy argument:

```sh
POL=attention_gate.bin
sudo on -S $POL -T attn_t ./attn_resmgr 1001 run/readings.log &
sudo on -S $POL -T player_t   -u 1000 ./player run/actions.log &
sudo on -S $POL -T gate_t     -u 1000 ./gatekeeper run/decisions.log 2.5 3 0.4 1 &
sudo on -S $POL -T bridge_t   -u 1000 ./bridge &
```

The resource manager's own uid check is a second layer: it accepts writes only from uid 1001, the Watcher's.

## 6. Check it with the intruder under every type

```sh
sh run_sealed.sh doors attention_gate.bin
```

This runs the intruder untyped, then as each type. From the real run (`evidence/sealed/doors-after.txt`):

| Intruder runs as | write readings | read readings | Gatekeeper | player (the car) |
|---|---|---|---|---|
| no policy (step 2) | reached | reached | reached | **reached** |
| untyped user | refused | refused | refused | refused |
| `intruder_t` | refused | refused | refused | refused |
| `bridge_t` | refused | refused | reached | **refused** |
| `watcher_t` (uid 1001) | reached | reached | refused | refused |
| `gate_t` | refused (uid) | reached | refused | reached |

The policy refuses with `Operation not permitted` (EPERM). The resource manager's uid check refuses with
`Permission denied` (EACCES), so the output tells you which layer said no. Testing the `gate_t` row, a type that
*should* reach the player, matters as much as the refusals: it shows the policy isn't simply blocking everything.

## 7. Find missing rules with secpolgenerate

When something fails under a policy, don't guess. Run `secpolgenerate` in monitoring mode: after a push, started
without `-t` or `-u`, it "simply monitors system activity and reports any errors in /dev/secpolgenerate/errors"
(QNX docs).

The monitor needs a type of its own. Under a pushed policy, even root cannot attach a new path. The QNX security
manual lists the minimum rules, and they're at the bottom of our policy:

```
type secpolgen_t;
allow secpolgen_t self:ability {
    nonroot pathspace mem_phys prot_exec interrupt:2147418112 io trace map_fixed public_channel
};
allow_attach secpolgen_t /dev/secpolgenerate/...;
allow_attach secpolgen_t /dev/name/local/_tracelog;
```

Start it as that type, then run your app and read the errors:

```sh
sudo on -S attention_gate.bin -T secpolgen_t secpolgenerate -S attention_gate.bin &
# ... run the chain ...
cat /dev/secpolgenerate/errors
```

> The QNX docs' example is `on -T secpolgen_t -u 40 secpolgenerate` on an image whose boot policy is
> `/proc/boot/secpol.bin`. On a stock image with a policy pushed at run time, we needed `-S <policy>` so the
> monitor could name the types. Our exact command line wasn't logged, so check
> `use secpolgenerate` on your target.

It also writes suggested rules. Ours are in `evidence/sealed/secpolgenerate-missing-rules.txt`. Only the intruder's
attempts showed up there (for example `channel_connect:attn_t,gate_t,player_t` for `intruder_t`), which shows that
the chain itself needed no rule beyond the policy. **Don't paste suggested rules blindly:** each one is something a
process *tried*, and the intruder tried everything.

## 8. The socket trap: network/jailroot

With the policy above, the Bridge started, but its UDP socket failed. So did the frame source's TCP socket in the
live setup. Nothing in the policy forbade sockets, so what was missing?

`secpolgenerate` reported that a typed process failed to use **"ability id 90"**: a dynamic ability with no name in the
log. Dynamic abilities get their ids at run time, and `procmgr_ability_lookup()` maps a name to its id. Looking up
io-sock's abilities showed that id 90 was **`network/jailroot`**.

The QNX abilities reference describes `network/jailroot` as the control for "who can make use of the root network
jail when security policies are not in use", and adds: "If security policies are used, the network jail that a
process is in is determined by its security type." Our setup sits between those two cases. io-sock was started by
the stock image's boot script before we pushed the policy, and it was never moved to a policy type. So it kept
checking `network/jailroot`, while our processes were now typed and lacked it.

So, **with a policy pushed at run time on the stock image, io-sock gives a socket only to a type that holds
`network/jailroot`.** The fix has two parts. Declare the custom ability, then grant it, with `nonroot` because the Bridge runs as a normal user:

```
ability network/jailroot;   # io-sock's own (dynamic) ability

allow bridge_t self:ability { nonroot network/jailroot };
```

`nonroot` matters. In the docs' words, without it a process "gets the abilities specified in an allow statement only
if it is root". Our Bridge runs as `qnxuser`, so without `nonroot` the grant does nothing.

To name an unknown ability id on your own system, a few lines of C do it:

```c
#include <stdio.h>
#include <sys/procmgr.h>

int main(int argc, char **argv) {          /* ./ability_id network/jailroot network/privport ... */
    for (int i = 1; i < argc; i++)
        printf("%s = %d\n", argv[i], procmgr_ability_lookup(argv[i]));
    return 0;
}
```

Run it without extra privileges. The docs note that if the caller holds `able_create`, the lookup *creates* a missing
ability instead of failing.

## 9. Other traps we hit

- **One `allow default …` doesn't help.** A rule like `allow default gate_t:channel connect` did not open a channel
  for processes that were never started with a type. Start each one with `on -T`.
- **File permissions still apply.** The Watcher runs as uid 1001 and couldn't start until it could enter
  `qnxuser`'s home directory (`chmod o+x`). The policy decides channels and abilities; uids and modes still decide files.
- **Untyped root is not controlled on a stock image.** Processes started by the boot script keep their default
  abilities, and root can start anything as any type with `on -T`. In our run, untyped root still reached the
  player. QNX's answer is a production image that starts every process with a type (`pidin -f a_n` should show none
  untyped) and a policy in the boot image, not pushed by hand.

## 10. What you've done

- Turned a message-passing design into a policy: one type per process and one `channel connect` per arrow.
- Checked it both ways with an intruder: refused where a process has no business, reached where it must.
- Used `secpolgenerate` in monitoring mode to find exactly what was missing.
- Unlocked sockets for typed processes with io-sock's `network/jailroot` ability and the `nonroot` qualifier.

**Going further: a production image.** The io-sock docs describe the documented route for systems with a policy:
run io-sock as a non-root user and, once it has started, `sysctl qnx.sec.transition=1` so that it switches to its
own security type. Put the policy in the boot image (`/proc/boot/secpol.bin`) and start every process with a type.
We have not tested that route; in it, the network jail follows the security type, and the `network/jailroot`
grant from step 8 may not be needed.

**References (QNX 8.0 docs):** the security policy language (`secpol_language.html`), "Using secpolgenerate on a
secure system" (`using_secpolgenerate_secure_system.html`), the abilities reference (`abilities_reference.html`), and
the `secpolcompile`, `secpolpush`, `secpolgenerate` and `on` utility pages, all under
https://www.qnx.com/developers/docs/8.0/.

*Written Dec 2026 for the QNX Global Hackathon, from the Attention Gate project. Every output above comes from a real
QNX 8.0 run; the logs are in the repo's `evidence/sealed/` and `evidence/sealed-live/`.*
