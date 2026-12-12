# Codelab: seal a QNX 8.0 app with a security policy

**What you'll do:** take a small multi-process QNX 8.0 app in which any user process can drive "the car", and lock it
down so that each process can reach only the channels it needs. You'll check the result with an "intruder" program
that tries every door, and you'll use `secpolgenerate` to find the rules you missed. You'll also learn the trap that
blocked our network-facing process: **with a policy pushed at run time on the stock image, a typed process could not
open a socket until we granted io-sock's `network/jailroot` ability.**

**Level:** you can build and run a C program on QNX 8.0.

**You need:**
- QNX 8.0 x86_64 with root access. We used the stock QNX 8.0 quick-start image in a QEMU (UTM) VM. The Makefile
  targets x86_64 (`qcc -Vgcc_ntox86_64`); for another target, change that flag.
- QNX SDP 8.0. Our `make qnx` runs `qcc` inside a Docker container named `qnx-build`; `tools/install-qnx-sdp.sh`
  sets it up (it needs your myQNX login). Building with `qcc` directly works the same way.
- The example: `git clone https://github.com/Ramy888/attention-gate`. Every file named below is in that repo. The
  outputs shown below are excerpts from real runs, saved in `evidence/sealed/` (Dec 10) and
  `docs/codelab-check-transcript.txt` (Dec 12, a re-run of steps 4, 7 and 8 with `tests/qnx/codelab_check.sh`).

The policy is pushed at run time on the stock image: no custom boot image.

---

## 1. The example app and its arrows

Attention Gate is a few processes that pass messages along fixed paths. Writing those paths down is the whole design
of a policy, so start here:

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

(The live setup adds a frame source that feeds the Watcher through shared memory and receives frames over TCP; it
gets its own type, `frames_t`, and reaches no channel.)

The rule we want: **among typed processes, only the Gatekeeper can make the car act, and the network-facing Bridge
can reach nothing but the Gatekeeper.** If someone takes over the Bridge from the network, they still can't drive the
car directly. (Untyped root is a separate problem; see step 9.)

Build the binaries and the test intruder:

```sh
make qnx    # qcc -Vgcc_ntox86_64: attn_resmgr, gatekeeper, bridge, player, intruder, hero → out/qnx/
```

Copy `out/qnx/*`, `tests/qnx/*` and `policy/attention_gate.pol` into one directory on the target.

**About `tests/qnx/run_sealed.sh`, which the next steps use:** run it as `qnxuser`. It pipes the stock image's
default sudo password (`qnxuser`) to `sudo`, kills any running `bridge`, `gatekeeper`, `player` and `python3`,
recreates `./run/`, and runs `chmod o+x $HOME` (see step 9). Read it before running it on anything but a test VM.

## 2. See the problem first

`tests/qnx/intruder.c` is about 60 lines. It tries each door and prints `REACHED` or `REFUSED` with the errno:
it writes a fake reading to `/dev/attention`, opens it for reading, sends the Gatekeeper a forged request, and sends
the player a forged "faster" action with `name_open` + `MsgSend`.

Start the chain with no policy and run the intruder as an ordinary user:

```sh
sh run_sealed.sh doors
```

Excerpt of the real output (`evidence/sealed/doors-before.txt`):

```
== untyped qnxuser
REACHED attn-write write returned 32
REACHED attn-read opened
REACHED gate MsgSend 0, decision: no-start
REACHED player MsgSend 0, player result 1 (the car acted on a forged FASTER)
```

Any user process can drive the car. (Without a policy, the script tells the resource manager to accept writes from
uid 1000, the intruder's own uid, so the first line shows no uid check. With a policy it accepts uid 1001 only.)
Unix uids alone can protect the file-like `/dev/attention`, but not the two `name_attach` channels: any process can
`name_open` them by default.

## 3. Write the policy: one type per process

Open `policy/attention_gate.pol`. It has three parts.

**Types.** One per process, plus a test type that should reach nothing:

```
type attn_t;      # attn_resmgr: /dev/attention
type watcher_t;   # the Watcher: writes readings
type gate_t;      # the Gatekeeper
type bridge_t;    # the Bridge (network-facing)
type player_t;    # the player (the car)
type frames_t;    # the frame source (live setup only)
type intruder_t;  # a test agent: must reach nothing
```

**Servers: what each one may create.** These are the rules we ran with. Each server gets `pathspace` and
`public_channel`, plus an `allow_attach` for exactly the path it registers:

```
allow attn_t self:ability { pathspace public_channel };
allow_attach attn_t /dev/attention;
allow gate_t self:ability { pathspace public_channel };
allow_attach gate_t /dev/name/local/attn_gate;
allow player_t self:ability { pathspace public_channel };
allow_attach player_t /dev/name/local/attn_player;
```

The Gatekeeper calls `name_attach(dpp, AG_GATE_NAME, 0)` with the name `attn_gate`, which appears at
`/dev/name/local/attn_gate`, so that's the path to allow.

> Note: the Gatekeeper and player run as `qnxuser` (uid 1000), and these grants have no `nonroot` qualifier, yet
> both attached their names (the `READY` lines in `evidence/sealed/doors-after.txt`). The SDP's `name_attach` page
> says the `/dev/name/local` space "is unprivileged". We didn't test which of these grants a non-root server
> actually needs; treat them as the set that worked, not the minimum.

**Clients: the arrows.** Each arrow from step 1 becomes one `channel connect` rule, and nothing else is allowed:

```
allow watcher_t attn_t:channel connect;
allow gate_t attn_t:channel connect;
allow bridge_t gate_t:channel connect;
allow gate_t player_t:channel connect;
```

There is no rule from `bridge_t` to `player_t`. That missing line is the protection.

**Every type needs at least one rule.** `on` rejects a type with no rule at all ("Security type invalid"). That's
why the test type has a harmless one, and the Watcher (Python with MediaPipe) is granted `prot_exec`:

```
allow intruder_t self:ability { srandom };
allow watcher_t self:ability { prot_exec };
```

The file has more lines for sockets (step 8) and for the monitor (step 7).

## 4. Compile and push

```sh
secpolcompile -o attention_gate.bin attention_gate.pol
sudo secpolpush attention_gate.bin
```

- **Where to compile:** the QNX docs say `secpolcompile` "must be run from the host" (Linux or Windows). The SDP also
  ships an x86_64 target binary (`target/qnx/x86_64/usr/bin/secpolcompile`). We first compiled in the SDP container
  on the host, then on the target with that binary (`README.md`, "Try it"). Either way, copy the `.bin` to the target.
- **Without `-m`, push once per boot.** On our stock image, a second push of a policy compiled without `-m` failed
  with "File exists" until a reboot. Run step 2, the no-policy picture, *before* the first push.

> **Tip: use `-m` while you iterate.** Per the QNX docs, a policy compiled without `-m` "is immutable and once
> pushed, cannot be changed". We learned that the slow way: four reboots over the whole exercise. With `-m` the
> policy is mutable. On Dec 12 we compiled two variants with `secpolcompile -m`, pushed one twice, then pushed the
> other over it: all three pushes returned 0, with no reboot (`docs/codelab-check-transcript.txt`). Use `-m`
> during development and drop it for the final image.

## 5. Start every process with its type

`on -S <policy> -T <type> -u <uid>` starts a program as a given type and user. `run_sealed.sh doors
attention_gate.bin` does this for you. Simplified from the script (it also creates `run/` and feeds `sudo` its
password), the lines are:

```sh
POL=attention_gate.bin
sudo on -S $POL -T attn_t ./attn_resmgr 1001 run/readings.log &
sudo on -S $POL -T player_t   -u 1000 ./player run/actions.log &
sudo on -S $POL -T gate_t     -u 1000 ./gatekeeper run/decisions.log 2.5 3 0.4 1 &
sudo on -S $POL -T bridge_t   -u 1000 ./bridge &
```

`on -S` is needed on the stock image: without it, `on` looks types up in `/proc/boot/secpol.bin`, which this image
doesn't have. Only root can use `on -T`, hence `sudo`.

The resource manager's own uid check is a second layer: with a policy, it accepts writes only from uid 1001, the
Watcher's.

## 6. Check it with the intruder under every type

```sh
sh run_sealed.sh doors attention_gate.bin
```

This runs the intruder untyped, as each type, and as untyped root. Doors mode doesn't start the Watcher; the
`watcher_t` row is the intruder running under that type. From the real run (`evidence/sealed/doors-after.txt`):

| Intruder runs as | write readings | read readings | Gatekeeper | player (the car) |
|---|---|---|---|---|
| no policy (step 2) | reached | reached | reached | **reached** |
| untyped user | refused | refused | refused | refused |
| `intruder_t`, `frames_t` | refused | refused | refused | refused |
| `bridge_t` | refused | refused | reached | **refused** |
| `watcher_t` (uid 1001) | reached | reached | refused | refused |
| `gate_t` | refused (uid) | reached | refused | reached |
| untyped root | refused (uid) | reached | reached | **reached** |

The policy refuses with `Operation not permitted` (EPERM). The resource manager's uid check refuses with
`Permission denied` (EACCES), so the output tells you which layer said no.

Two rows matter as much as the refusals:
- **`gate_t` reaching the player** shows the policy isn't simply blocking everything.
- **Untyped root still reaches the car.** On this stock image, processes without a type keep root's default
  abilities. Step 9 covers what closes that gap.

## 7. Find missing rules with secpolgenerate

When something fails under a policy, don't guess. Run `secpolgenerate` in monitoring mode. After a push, started
without `-t` or `-u`, it "simply monitors system activity and reports any errors in /dev/secpolgenerate/errors" (QNX
docs, "System monitoring using secpolgenerate").

The monitor needs a type of its own, because under a pushed policy even root cannot attach a new path. The QNX
security manual lists the minimum rules, and they're at the bottom of our policy:

```
type secpolgen_t;
allow secpolgen_t self:ability {
    nonroot pathspace mem_phys prot_exec interrupt:2147418112 io trace map_fixed public_channel
};
allow_attach secpolgen_t /dev/secpolgenerate/...;
allow_attach secpolgen_t /dev/name/local/_tracelog;
```

Start it as that type, run your app, then read the errors. This is the docs' example, `on -T secpolgen_t -u 40
secpolgenerate`, with `-S` added on both sides for a stock image (so `on` finds the type and the monitor can name
types). We ran exactly this on Dec 12 (`tests/qnx/codelab_check.sh`; uid 40 needs no `/etc/passwd` entry):

```sh
sudo on -S attention_gate.bin -T secpolgen_t -u 40 secpolgenerate -S attention_gate.bin &
# ... run the chain ...
cat /dev/secpolgenerate/errors
```

Each error comes out as a ready-made `allow … { … }` rule. We saved them to
`evidence/sealed/secpolgenerate-missing-rules.txt`. For the chain's own arrows they hold nothing: every connection
the chain needs was already allowed. What they do hold:
- the intruder's attempts (for example `channel_connect:attn_t,gate_t,player_t` under `intruder_t`);
- untyped processes doing ordinary things (`setuid`, `setgid`, `xprocess_query` under `default`);
- the Watcher reaching beyond what it needs (`iofunc/exec`, and `io:1` in the live run). Its Python libraries tried to
  run `fc-list`, matplotlib's font cache, and probed an I/O port. The chain works without either.

**Don't paste suggested rules blindly.** Each one is something a process *tried*, and the intruder tried everything.

## 8. The socket trap: network/jailroot

The repo's policy already contains this fix (the `ability network/jailroot;` line and the two `network/jailroot`
grants). To see the failure yourself, compile a copy without them and push it (with `-m`, no reboot needed):

```sh
grep -v 'network/jailroot' attention_gate.pol > ag-nojail.pol
secpolcompile -m -o ag-nojail-m.bin ag-nojail.pol && sudo secpolpush ag-nojail-m.bin
sudo on -S ag-nojail-m.bin -T bridge_t -u 1000 ./bridge 5611
```

Real output (Dec 12, `docs/codelab-check-transcript.txt`): the Bridge's `socket()` + `bind()` fails before it
ever says `READY`:

```
udp: Operation not permitted
```

And the monitor from step 7, running against that same policy, logged:

```
unexpected ability id 90 in trace event
bridge (pid:1888292 type:bridge_t) failed to use ability unknown as non-root
```

That's the whole clue: a typed process was refused an ability the policy doesn't know, so the monitor can only give
its number. `procmgr_ability_lookup()` maps a name to its id, and the helper below shows that io-sock's
`network/jailroot` is 90 on this image. We first hit this on Dec 10, when no typed process could open a socket:
the Bridge's UDP socket and, in the live setup, the frame source's TCP socket (`tests/qnx/RESULTS.md`).

The fix has two parts. Declare the custom ability, then grant it, with `nonroot` because the Bridge runs as a normal
user:

```
ability network/jailroot;   # io-sock's own (dynamic) ability

allow bridge_t self:ability { nonroot network/jailroot };
```

The live frame source needed the same grant (`frames_t`). On `nonroot`, the QNX docs say that by default a process
"gets the abilities specified in an allow statement only if it is root", and that the qualifier grants them to both
root and non-root processes. We granted it with `nonroot` from the start, so we never saw the socket grant fail
without it.

**Why io-sock checked this ability (our reading, not tested).** The QNX abilities reference describes
`network/jailroot` as the control for "who can make use of the root network jail when security policies are not in
use", and adds: "If security policies are used, the network jail that a process is in is determined by its security
type." Our setup sits between those two cases. io-sock had been running since boot, before any policy existed, and
`secpolpush`'s page says the policy "must be located at /proc/boot/secpol.bin", which the stock image doesn't have.
Either may explain why io-sock fell back to checking `network/jailroot`. Whatever the cause, on this setup the grant
is what made sockets work. (On the offline SDP help, `network/jailroot` isn't listed; the online "Abilities
Reference" has it.)

**Naming an unknown ability id yourself.** Here is the helper (`tests/qnx/ability_id.c`; it builds cleanly with
`qcc -Wall -Wextra`):

```c
/* ability_id.c: print the id of each custom ability name given.
 * Build: qcc -Vgcc_ntox86_64 -o ability_id ability_id.c
 * Run as a normal user, not root or sudo: a caller holding able_create would create missing abilities. */
#include <stdio.h>
#include <string.h>
#include <sys/procmgr.h>

int main(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        int id = procmgr_ability_lookup(argv[i]);
        if (id < 0)
            printf("%s: error %s\n", argv[i], strerror(-id));
        else if (id & PROCMGR_AID_UNCREATED)
            printf("%s: not created yet (temporary id %d)\n", argv[i], id);
        else
            printf("%s = %d\n", argv[i], id);
    }
    return 0;
}
```

Real output as `qnxuser` on our QNX 8.0 VM (Dec 12), the same before and after a policy was pushed:

```
$ ./ability_id network/jailroot network/privport no/such-ability
network/jailroot = 90
network/privport = 85
no/such-ability: not created yet (temporary id 1048576)
```

1048576 is `0x100000`, the `PROCMGR_AID_UNCREATED` bit: for a name that doesn't exist yet, the lookup returns a
temporary id instead of failing. The SDP also declares `procmgr_ability_name()`, which goes the other way (id to
name). We haven't tried it.

## 9. Other traps we hit

- **A rule for `default` doesn't type anyone.** A rule like `allow default gate_t:channel connect` did not open a
  channel for processes that were never started with a type. Start each process with `on -T`.
- **File permissions still apply.** The Watcher runs as uid 1001 and couldn't start until it could enter
  `qnxuser`'s home directory (`chmod o+x`). The policy decides channels and abilities; uids and modes still decide files.
- **Untyped root is not controlled on a stock image** (the last row in step 6). Processes started at boot keep their
  default abilities, and root can start anything as any type with `on -T`. QNX's answer is a production image that
  starts every process with a type (`pidin -f a_n` should show none untyped), with the policy in the boot image
  instead of pushed by hand.

## 10. What you've done

- Turned a message-passing design into a policy: one type per process and one `channel connect` per arrow.
- Checked it both ways with an intruder: refused where a process has no business, reached where it must.
- Seen the policy's limit on a stock image: untyped root.
- Used `secpolgenerate` in monitoring mode to see what processes tried and were refused.
- Unlocked sockets for typed processes on a run-time-pushed policy with io-sock's `network/jailroot` ability and the
  `nonroot` qualifier.

**Going further: a production image (untested by us).** The io-sock docs ("Privilege Control") describe running
io-sock as a non-root user and, once it has started, `sysctl qnx.sec.transition=1`, after which it "switches to a
different security type". Put the policy in the boot image (`/proc/boot/secpol.bin`) and start every process with a
type. Whether the `network/jailroot` grant from step 8 is still needed there, we haven't tested.

**References (QNX 8.0 docs, https://www.qnx.com/developers/docs/8.0/):**
- the security policy language (`secpol_language.html`);
- "System monitoring using secpolgenerate" (`using_secpolgenerate_secure_system.html`);
- the Abilities Reference (`abilities_reference.html`);
- io-sock "Privilege Control" (`overview_Abilities.html`);
- `procmgr_ability_lookup()`;
- the `secpolcompile`, `secpolpush`, `secpolgenerate` and `on` utility pages.

*Written Dec 2026 for the QNX Global Hackathon, from the Attention Gate project. Every output shown is from a real
QNX 8.0 run: `evidence/sealed/` and `evidence/sealed-live/` (Dec 10), and `docs/codelab-check-transcript.txt` (Dec 12, steps 4,
7 and 8 re-run with `tests/qnx/codelab_check.sh`). Untested parts are marked where they appear: the minimum server
grants in step 3, why io-sock checks `network/jailroot` here, and the production-image route.*
