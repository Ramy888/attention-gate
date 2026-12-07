#!/bin/sh
# Week-1 "Nov 20" row on the QNX target: decline reasons end to end, duplicates, restarts.
# Run as qnxuser in a directory holding the binaries and these test files: sh run_gate.sh [F G onset wait]
cd "$(dirname "$0")"
rm -rf run && mkdir run
echo qnxuser | sudo -S ./attn_resmgr "$(id -u)" run/readings.log > run/resmgr.out 2>&1 &
sleep 2
python3 scenarios.py "$@"; rc=$?
echo qnxuser | sudo -S slay -f attn_resmgr 2>/dev/null
exit $rc
