#!/bin/sh
# Day-2 run on the QNX VM: frame source -> shared memory -> Watcher -> /dev/attention -> reader.
# Timeline (reader clock): 0-30 s healthy still scene | 30-40 s F1 | 40-55 s normal | 55-65 s F2 | 65-80 s normal.
# Reader freshness limit 2.0 s: the Watcher's ~0.6 s per frame makes readings 0.6-1.2 s old in a healthy run.
cd "$(dirname "$0")"
pw() { echo qnxuser; }
rm -f r.log f.log w.log c.log ctl
pw | sudo -S ./attn_resmgr "$(id -u)" --abandonable > r.log 2>&1 &
sleep 2
./frame_source face.rgb 320 400 10 ctl jitter > f.log 2>&1 & FPID=$!
sleep 1
python3 watcher.py ../mp/face.task limits.lock > w.log 2>&1 & WPID=$!
for i in $(seq 1 120); do grep -q READY w.log && break; sleep 1; done
grep -q READY w.log || { echo "watcher not ready"; cat w.log; kill $FPID; pw | sudo -S slay -f attn_resmgr; exit 1; }
sleep 3
./attn_client 2.0 0.5 80 > c.log 2>&1 & CPID=$!
sleep 30; echo F1 > ctl
sleep 10; echo none > ctl
sleep 15; echo F2 > ctl
sleep 10; echo none > ctl
wait $CPID
kill $WPID $FPID; pw | sudo -S slay -f attn_resmgr > /dev/null 2>&1
echo done
