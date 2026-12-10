"""Week-1 "Nov 20" checks on the QNX target, end to end through the Bridge (UDP), Gatekeeper and
player: every decline reason the chain can produce, duplicates, and crash/restart of the Gatekeeper
and the player. Pass when all decline reasons are seen and no request is ever re-decided or acted
on twice. Started by run_gate.sh (which starts the resmgr as root and the Watcher stub).
Arguments, passed on to the Gatekeeper: [F_s G_s onset_s wait] (the values in limits.lock). With wait=1 a
decision waits for a reading captured after the TRANSCRIPT, so the driver resends the TRANSCRIPT until it is
answered, and a glance right after the TRANSCRIPT must decline."""
import os
import re
import sys
import signal
import socket
import subprocess
import time
import uuid

RUN = "run"
# Sealed chain (run_sealed.sh, run as root): each process starts with its own type from this compiled policy, the
# Watcher as uid 1001 (the resmgr's writer), the others as qnxuser.
SEAL = os.environ.get("AG_SEAL")
TYPES = {"player": "player_t", "gatekeeper": "gate_t", "bridge": "bridge_t", "watcher": "watcher_t"}


def launch(name, argv):
    if not SEAL:
        return argv
    t = ["-S", SEAL, "-T", TYPES[name]] if name in TYPES else []
    return ["on", *t, "-u", "1001" if name == "watcher" else "1000", *argv]

ARGS = {"player": [f"{RUN}/actions.log"], "gatekeeper": [f"{RUN}/decisions.log", *sys.argv[1:]], "bridge": []}
WAIT = sys.argv[4:5] == ["1"]
F = float(sys.argv[1]) if len(sys.argv) > 1 else 2.0
procs = {}
results = []


def up(name):
    out = open(f"{RUN}/{name}.out", "a")
    before = open(f"{RUN}/{name}.out").read().count("READY")
    procs[name] = subprocess.Popen(launch(name, [f"./{name}", *ARGS[name]]), stdout=out, stderr=subprocess.STDOUT)
    for _ in range(50):
        if open(f"{RUN}/{name}.out").read().count("READY") > before:
            return
        if procs[name].poll() is not None:
            break
        time.sleep(0.1)
    raise SystemExit(f"{name} did not start:\n" + open(f"{RUN}/{name}.out").read())


def down(name):
    procs[name].send_signal(signal.SIGKILL)  # a crash, not a clean exit
    procs[name].wait()


def watcher(on):
    if on:
        procs["watcher"] = subprocess.Popen(launch("watcher", ["python3", "watcher_stub.py", f"{RUN}/state"]))
    else:
        procs["watcher"].kill()
        procs["watcher"].wait()


def resmgr_signal(sig):
    pid = re.search(r"pid=(\d+)", open(f"{RUN}/resmgr.out").read()).group(1)
    subprocess.run(f"echo qnxuser | sudo -S kill -{sig} {pid}", shell=True, stderr=subprocess.DEVNULL)


def state(s):
    with open(f"{RUN}/state", "w") as f:
        f.write(s)


sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind(("127.0.0.1", 0))


def send(kind, rid, extra):
    for _ in range(3):  # the Listener repeats every message 3 times
        sock.sendto(f"{kind} {rid} {extra}".encode(), ("127.0.0.1", 5600))


def decision(rid, timeout=4.0, resend=None):
    """resend: TRANSCRIPT text to repeat every 0.3 s until answered (the Listener's retry)."""
    end = time.monotonic() + timeout
    while time.monotonic() < end:
        sock.settimeout(max(0.01, min(0.3, end - time.monotonic())))
        try:
            msg = sock.recv(256).decode().split()
        except socket.timeout:
            if resend:
                sock.sendto(f"TRANSCRIPT {rid} {resend}".encode(), ("127.0.0.1", 5600))
            continue
        if len(msg) == 4 and msg[1] == rid:
            return f"{msg[2]} {msg[3]}"
    return "NO DECISION"


def request(text, speak=1.0, rid=None):
    rid = rid or str(uuid.uuid4())
    send("START", rid, int(time.time() * 1000))
    time.sleep(speak)
    send("TRANSCRIPT", rid, text)
    return rid, decision(rid, resend=text)


def check(name, got, want):
    ok = got in want if isinstance(want, tuple) else got == want
    results.append((ok, name, got))
    print(f"{'PASS' if ok else 'FAIL'}  {name}: {got}", flush=True)


def lines(path, kind, rid=None):
    try:
        rows = [l.split() for l in open(path) if l.startswith(kind + " ")]
    except OSError:
        return []
    return [r for r in rows if rid is None or r[1] == rid]


DLOG, ALOG = f"{RUN}/decisions.log", f"{RUN}/actions.log"

def stop_all():
    for p in procs.values():
        if p.poll() is None:
            p.kill()
            p.wait()


def main():
  state("FORWARD")
  watcher(True)
  for p in ("player", "gatekeeper", "bridge"):
      up(p)
  time.sleep(3)  # a few readings first

  r1, d = request("next");              check("allow: forward, 'next'", d, "ALLOW allow")
  r2, d = request("louder");            check("allow: forward, 'louder'", d, "ALLOW allow")
  r3, d = request("play jazz");         check("decline: not a command", d, "DECLINE not-a-command")
  r4 = str(uuid.uuid4()); send("TRANSCRIPT", r4, "next")
  check("decline: TRANSCRIPT without START", decision(r4), "DECLINE no-start")
  send("START", r4, 0)
  check("START after its TRANSCRIPT is ignored (decision re-sent)", decision(r4), "DECLINE no-start")

  state("AWAY"); time.sleep(1.5)
  r5, d5 = request("next")
  check("decline: looking away", d5, ("DECLINE away", "DECLINE not-forward-at-onset"))
  # "go" commands: only the ones that add risk are gated
  _, d = request("faster");             check("decline: 'faster' while looking away", d, ("DECLINE away", "DECLINE not-forward-at-onset"))
  _, d = request("slower");             check("allow: 'slower' while looking away (reduces risk, never gated)", d, "ALLOW reduces-risk")
  _, d = request("cancel");             check("allow: 'cancel' while looking away (reduces risk, never gated)", d, "ALLOW reduces-risk")
  state("FORWARD"); time.sleep(2.5)
  _, d = request("resume");             check("allow: forward, 'resume'", d, "ALLOW allow")

  rid = str(uuid.uuid4()); send("START", rid, 0); time.sleep(0.4)
  state("AWAY"); time.sleep(1.5); state("FORWARD"); time.sleep(0.8)  # glance away mid-request
  send("TRANSCRIPT", rid, "next")
  check("decline: glance away during the request", decision(rid, resend="next"), "DECLINE away")
  time.sleep(2.0)

  # glance away right after the last word: only wait mode sees it (the "blind tail" in limits.lock)
  rid = str(uuid.uuid4()); send("START", rid, 0); time.sleep(1.0)
  send("TRANSCRIPT", rid, "next"); state("AWAY")
  got = decision(rid, resend="next"); time.sleep(1.2); state("FORWARD")
  check("glance right after the TRANSCRIPT: " + ("declines (wait mode)" if WAIT else "allowed (no wait)"),
        got, "DECLINE away" if WAIT else "ALLOW allow")
  time.sleep(2.5)

  r6, d = request("next", speak=8.5);   check("decline: TRANSCRIPT 8.5 s after START", d, "DECLINE expired")

  watcher(False); time.sleep(2.5)
  r7, d = request("next", speak=0.5)
  check("decline: Watcher dead (no fresh reading)", d, ("DECLINE stale", "DECLINE stale-at-onset"))
  watcher(True); time.sleep(2.5)

  resmgr_signal("STOP")
  t = time.monotonic(); r8, d = request("next", speak=0.2); took = time.monotonic() - t - 0.2
  resmgr_signal("CONT")
  check("decline: resmgr hung (SIGSTOP)", d, "DECLINE attention-unavailable")
  limit = F + 1.0 if WAIT else 1.0  # wait mode keeps trying until F has passed
  check(f"  ...decided within {limit:g} s despite the hung resmgr", took < limit, True)
  time.sleep(1.5)

  send("TRANSCRIPT", r1, "next")
  check("duplicate TRANSCRIPT gets the stored decision", decision(r1, resend="next"), "ALLOW allow")

  down("gatekeeper"); up("gatekeeper")
  for rid, want in ((r1, "ALLOW allow"), (r3, "DECLINE not-a-command"), (r5, d5), (r6, "DECLINE expired")):
      send("TRANSCRIPT", rid, "next")
      got = decision(rid, resend="next")
      check(f"after Gatekeeper crash, {rid[:8]} keeps its decision", got, want)

  down("player")
  r9, d = request("next"); check("allow while the player is down", d, "ALLOW allow")
  time.sleep(0.6); up("player"); time.sleep(1.5)
  check("player back within the deadline: acted exactly once", len(lines(ALOG, "A", r9)), 1)
  check("  ...and the Gatekeeper logged it CONFIRMED", len(lines(DLOG, "C", r9)), 1)

  down("player")
  r10, d = request("next"); check("allow while the player stays down", d, "ALLOW allow")
  time.sleep(3.6); up("player"); time.sleep(1.0)
  check("player down past deadline + 1 s: no action", len(lines(ALOG, "A", r10)), 0)
  check("  ...and the ALLOW is closed as X", len(lines(DLOG, "X", r10)), 1)

  down("player")
  r11, d = request("louder"); check("allow, then the Gatekeeper crashes before the player answers", d, "ALLOW allow")
  down("gatekeeper"); up("player"); up("gatekeeper"); time.sleep(2.5)
  a, e = len(lines(ALOG, "A", r11)), len(lines(ALOG, "E", r11))
  check("re-sent after restart: acted at most once, and ended as action or expiry", (a, e), ((1, 0), (0, 1)))

  # whole-run audit from the logs (the Checker proper comes later and re-verifies the readings too)
  decided = {}
  for row in lines(DLOG, "D"):
      decided.setdefault(row[1], []).append(row)
  acts = {}
  for row in lines(ALOG, "A"):
      acts.setdefault(row[1], []).append(row)
  check("audit: no request decided twice", max(len(v) for v in decided.values()), 1)
  check("audit: no request acted on twice", max([len(v) for v in acts.values()] or [0]), 1)
  check("audit: every action has an ALLOW", all(i in decided and decided[i][0][2] == "1" for i in acts), True)
  deadline = {i: int(v[0][8].split("=")[1]) for i, v in decided.items()}
  check("audit: every action before its deadline", all(int(v[0][3]) <= deadline[i] for i, v in acts.items()), True)

  failed = [r for r in results if not r[0]]
  print(f"\n{len(results) - len(failed)}/{len(results)} passed")
  raise SystemExit(1 if failed else 0)


try:
    main()
finally:
    stop_all()
