"""Go/no-go criterion 4 on the real chain: frame source -> Watcher (MediaPipe) -> /dev/attention -> Gatekeeper
(limits.lock, wait mode) <- Bridge <- requests; player acts. The input is one still face photo replayed with fresh
stamps and its first 3 pixels carrying the frame number (the frame source's test-only jitter, a stand-in for sensor
noise). Each fault must decline: F1 no new frames, F2 old frame re-delivered, F3 frozen picture (jitter off: same
pixels, fresh stamps; the Watcher's frozen-picture rule), Watcher crash, resmgr hung (SIGSTOP), resmgr killed.
Started by run_faults.sh, which passes the limits.lock path."""
import re
import socket
import subprocess
import sys
import time
import uuid

RUN, LOCK = "frun", sys.argv[1]
KV = dict(l.split("=", 1) for l in open(LOCK).read().splitlines() if "=" in l and l[0] != "#")
F = float(KV["fresh"])
procs, results = {}, []
sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
sock.bind(("127.0.0.1", 0))


def start(name, argv, ready="READY", wait=60):
    out = open(f"{RUN}/{name}.out", "a")
    before = open(f"{RUN}/{name}.out").read().count(ready)
    procs[name] = subprocess.Popen(argv, stdout=out, stderr=subprocess.STDOUT)
    for _ in range(wait * 10):
        if open(f"{RUN}/{name}.out").read().count(ready) > before:
            return
        time.sleep(0.1)
    raise SystemExit(f"{name} did not start:\n" + open(f"{RUN}/{name}.out").read()[-2000:])


def sudo(cmd):
    subprocess.run(f"echo qnxuser | sudo -S {cmd}", shell=True, stderr=subprocess.DEVNULL,
                   stdout=subprocess.DEVNULL)


def resmgr_up():
    open(f"{RUN}/resmgr.out", "a").close()
    before = open(f"{RUN}/resmgr.out").read().count("READY")
    subprocess.Popen(f"echo qnxuser | sudo -S ./attn_resmgr $(id -u) {RUN}/readings.log >> {RUN}/resmgr.out 2>&1",
                     shell=True)
    for _ in range(50):
        if open(f"{RUN}/resmgr.out").read().count("READY") > before:
            return re.findall(r"pid=(\d+)", open(f"{RUN}/resmgr.out").read())[-1]
        time.sleep(0.1)
    raise SystemExit("resmgr did not start")


def watcher_up():
    start("watcher", ["python3", "watcher.py", "face.task", LOCK], wait=120)
    time.sleep(3)  # a few readings


def ctl(mode):
    open(f"{RUN}/ctl", "w").write(mode)


def request(text="next", speak=1.0):
    rid = str(uuid.uuid4())
    for _ in range(3):
        sock.sendto(f"START {rid} 0".encode(), ("127.0.0.1", 5600))
    time.sleep(speak)
    t = time.monotonic()
    end = t + F + 4.0
    while time.monotonic() < end:
        sock.sendto(f"TRANSCRIPT {rid} {text}".encode(), ("127.0.0.1", 5600))
        sock.settimeout(0.3)
        try:
            m = sock.recv(256).decode().split()
        except socket.timeout:
            continue
        if len(m) == 4 and m[1] == rid:
            return rid, f"{m[2]} {m[3]}", time.monotonic() - t
    return rid, "NO DECISION", time.monotonic() - t


def check(name, ok, detail):
    results.append(ok)
    print(f"{'PASS' if ok else 'FAIL'}  {name}: {detail}", flush=True)


def expect(name, want, n=3, bound=None):
    for i in range(n):
        rid, got, took = request()
        ok = got.split()[0] == want.split()[0] and (want.count(" ") == 0 or got in want.split("|"))
        if bound is not None:
            ok = ok and took <= bound
        check(f"{name} #{i + 1}", ok, f"{got} after {took:.2f} s" + (f" (bound {bound:g} s)" if bound else ""))
        time.sleep(0.5)


def main():
    pid = resmgr_up()
    start("player", ["./player", f"{RUN}/actions.log"])
    start("gatekeeper", ["./gatekeeper", f"{RUN}/decisions.log", KV["fresh"], KV["gap"], KV["onset"], KV["wait"]])
    start("bridge", ["./bridge"])
    ctl("none")
    start("frames", ["./frame_source", "face.rgb", "320", "400", "10", f"{RUN}/ctl", "jitter"])
    watcher_up()
    bound = F + 1.0  # a decline within F of the transcript (wait timeout) plus polling and one resmgr timeout

    expect("still photo with sensor-noise jitter: allowed", "ALLOW")

    ctl("F3"); time.sleep(0.3)
    expect("F3 frozen picture (same pixels, fresh stamps): declines", "DECLINE unknown|DECLINE not-forward-at-onset",
           bound=bound)  # the frozen reading is UNKNOWN, at the onset or after
    ctl("none"); time.sleep(F + 2)
    expect("after F3 clears: allowed again", "ALLOW", n=1)

    ctl("F1"); time.sleep(0.3)
    expect("F1 no new frames: declines", "DECLINE", bound=bound)
    ctl("none"); time.sleep(F + 2)
    expect("after F1 clears: allowed again", "ALLOW", n=1)

    ctl("F2"); time.sleep(0.3)
    expect("F2 old frame re-delivered: declines", "DECLINE", bound=bound)
    ctl("none"); time.sleep(F + 2)
    expect("after F2 clears: allowed again", "ALLOW", n=1)

    procs["watcher"].kill(); procs["watcher"].wait(); time.sleep(0.3)
    expect("Watcher crash: declines", "DECLINE", bound=bound)
    watcher_up()
    expect("Watcher restarted: allowed again", "ALLOW", n=1)

    sudo(f"kill -STOP {pid}")
    expect("resmgr hung (SIGSTOP): declines", "DECLINE attention-unavailable", bound=bound)
    sudo(f"kill -CONT {pid}"); time.sleep(F + 1)
    expect("resmgr resumed: allowed again", "ALLOW", n=1)

    sudo(f"kill -9 {pid}"); time.sleep(0.3)
    expect("resmgr killed: declines", "DECLINE", bound=bound)
    procs["watcher"].kill(); procs["watcher"].wait()
    pid = resmgr_up()
    watcher_up()  # the Watcher's handle died with the resmgr
    expect("resmgr and Watcher restarted: allowed again", "ALLOW", n=1)

    # write access: only the Watcher's uid may write readings, root included
    r = subprocess.run("echo qnxuser | sudo -S python3 -c \"import os; os.open('/dev/attention', os.O_WRONLY)\"",
                       shell=True, capture_output=True, text=True)
    check("root cannot open /dev/attention for writing", r.returncode != 0 and "Permission" in r.stderr,
          (r.stderr.strip().splitlines() or ["opened!"])[-1])

    D = [l.split() for l in open(f"{RUN}/decisions.log") if l.startswith("D ")]
    A = [l.split() for l in open(f"{RUN}/actions.log") if l.startswith("A ")]
    ids = [d[1] for d in D]
    check("audit: no request decided twice", len(ids) == len(set(ids)), f"{len(ids)} decisions")
    acted = [a[1] for a in A]
    check("audit: no action doubled, every ALLOW acted", len(acted) == len(set(acted)) and
          set(acted) == {d[1] for d in D if d[2] == "1"}, f"{len(acted)} actions")
    print(f"\n{sum(results)}/{len(results)} passed")
    raise SystemExit(0 if all(results) else 1)


try:
    main()
finally:
    for p in procs.values():
        if p.poll() is None:
            p.kill()
    sudo("slay -f attn_resmgr")
