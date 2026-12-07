#!/bin/sh
# Day-1 probe, run on the QNX target as qnxuser (uses sudo for the resmgr and the faults).
# Timeline (client clock, approx): 0-3 s normal | 3 s slay Watcher | 6 s restart Watcher |
# 8 s SIGSTOP resmgr (+ 4 s kernel trace) | 11 s SIGCONT | 13 s kill resmgr | 16 s end
cd "$(dirname "$0")"
SUDO="sudo -S"
pw() { echo qnxuser; }
rm -f r.log c.log w.log trace.kev

pw | $SUDO ./attn_resmgr "$(id -u)" > r.log 2>&1 &
sleep 1
RPID=$(sed -n 's/.*pid=\([0-9]*\).*/\1/p' r.log | head -1)
echo "resmgr pid=$RPID"; ls -l /dev/attention

echo "== write-access check: root must be refused =="
pw | $SUDO python3 watcher_stub.py --once 2>&1 | tail -1

python3 watcher_stub.py > w.log 2>&1 &
WPID=$!
sleep 1
./attn_client 1.0 0.5 16 > c.log 2>&1 &
CPID=$!

sleep 3;  echo "MARK 3s: slay Watcher";       kill $WPID
sleep 3;  echo "MARK 6s: restart Watcher";    python3 watcher_stub.py >> w.log 2>&1 & WPID=$!
sleep 2;  echo "MARK 8s: SIGSTOP resmgr";     pw | $SUDO kill -STOP "$RPID"
pw | $SUDO tracelogger -w -s 3 -f "$PWD/trace.kev" > tl.log 2>&1
sleep 0;  echo "MARK 11s: SIGCONT resmgr";    pw | $SUDO kill -CONT "$RPID"
sleep 2;  echo "MARK 13s: kill -9 resmgr";    pw | $SUDO kill -9 "$RPID"
wait $CPID
kill $WPID 2>/dev/null
echo "== client log =="; cat c.log
echo "== resmgr log (first/last lines) =="; head -3 r.log; grep -c ACCEPT r.log; grep REJECT r.log
echo "== tracelogger =="; cat tl.log; ls -l trace.kev 2>&1
