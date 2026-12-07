#!/bin/sh
# Day-1 A/B: does the reader's 0.5 s TimerTimeout hold when the resmgr is SIGSTOPped?
# Runs twice: default resmgr channel, then --abandonable (no _NTO_CHF_UNBLOCK). No tracing.
cd "$(dirname "$0")"
pw() { echo qnxuser; }
for MODE in "" "--abandonable"; do
  rm -f r.log c.log
  pw | sudo -S ./attn_resmgr "$(id -u)" $MODE > r.log 2>&1 &
  RPID=""
  for i in 1 2 3 4 5 6 7 8 9 10; do
    sleep 1; RPID=$(sed -n 's/.*pid=\([0-9]*\).*/\1/p' r.log | head -1); [ -n "$RPID" ] && break
  done
  [ -n "$RPID" ] || { echo "resmgr did not start"; cat r.log; exit 1; }
  python3 watcher_stub.py > /dev/null 2>&1 & WPID=$!
  sleep 3
  ./attn_client 1.0 0.5 7 > c.log 2>&1 & CPID=$!
  sleep 2; pw | sudo -S kill -STOP "$RPID"
  sleep 3; pw | sudo -S kill -CONT "$RPID"
  wait $CPID
  kill $WPID; pw | sudo -S kill "$RPID"; sleep 1
  echo "===== resmgr mode: ${MODE:-default} ($(head -1 r.log)) ====="
  echo "  STOP at client ~2.0 s, CONT at ~5.0 s"
  sed -n '6,30p' c.log
done
