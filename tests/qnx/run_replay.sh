#!/bin/sh
# Replays a recorded session through the real chain on QNX: frame source (10 fps) -> Watcher (MediaPipe,
# limits.lock) -> /dev/attention -> Gatekeeper (limits.lock) <- Bridge <- simulated voice requests; player acts.
# Modes (design premise 3; same requests and frames in each):
#   none   default priorities, no load
#   prio   Gatekeeper FIFO 30 and Bridge FIFO 29 pinned to core 3, resmgr 28, player 27, frame source 26,
#          Watcher 20 (FIFO); 4 unpinned CPU hogs at RR 5
#   equal  all six at RR 20, unpinned; 4 hogs at RR 20 (they time-slice instead of starving each other)
# This image has no CPU clusters beyond single CPUs, so "cores 0-2" for the Watcher is not settable: unpinned.
# The request driver (the Mac's stand-in) runs at RR 40 so its own timing is not what the load measures.
# QNX has no uptime: check the Mac host load before a timed run.
# In the equal setting sshd is starved: start it detached (nohup sh run_replay.sh ... > replay.log 2>&1 &) and
# collect the logs after it ends.
# Run as qnxuser in a directory holding the binaries, frame_source, watcher.py, requests.py and face.task:
#   sh run_replay.sh <frames.rgb> <limits.lock> [none|prio|equal] [music|go]   then on the Mac: tools/replay/score.py
#   ("go" = demo words resume/faster/slower/cancel, same request timing; not for scored runs)
cd "$(dirname "$0")"
# The script itself must outrank the hogs (RR 20 in the equal setting), or it stalls until they stop.
[ -z "$AG_TOP" ] && AG_TOP=1 exec on -p 40r sh "$0" "$@"
FR=$1 LK=$2 MODE=${3:-none} WORDS=${4:-music}
lim() { sed -n "s/^$1=//p" "$LK"; }
case $MODE in
  prio)  RES="-p 28f" PLAY="-p 27f" GATE="-p 30f -C 3" BR="-p 29f -C 3" FS="-p 26f" W="-p 20f" HOG="-p 5r" ;;
  equal) RES="-p 20r" PLAY="-p 20r" GATE="-p 20r" BR="-p 20r" FS="-p 20r" W="-p 20r" HOG="-p 20r" ;;
  none)  RES="-p 10r" PLAY="-p 10r" GATE="-p 10r" BR="-p 10r" FS="-p 10r" W="-p 10r" HOG="" ;;
  *) echo "mode: none|prio|equal"; exit 2 ;;
esac
N=$(( $(ls -l "$FR" | awk '{print $5}') / (320 * 360 * 3) ))
D=rrun-$MODE
slay -f python3 frame_source bridge gatekeeper player 2>/dev/null; echo qnxuser | sudo -S slay -f attn_resmgr 2>/dev/null
rm -rf $D && mkdir $D
echo "$MODE" > $D/mode.txt
echo qnxuser | sudo -S on $RES ./attn_resmgr "$(id -u)" $D/readings.log > $D/resmgr.out 2>&1 &
sleep 2
on $PLAY ./player $D/actions.log > $D/player.out 2>&1 &
on $GATE ./gatekeeper $D/decisions.log "$(lim fresh)" "$(lim gap)" "$(lim onset)" "$(lim wait)" > $D/gatekeeper.out 2>&1 &
on $BR ./bridge > $D/bridge.out 2>&1 &
on $FS ./frame_source "$FR" 320 360 10 $D/ctl > $D/frames.out 2>&1 & FPID=$!
on $W python3 watcher.py face.task "$LK" > $D/watcher.out 2>&1 &
for i in $(seq 1 120); do grep -q READY $D/watcher.out && break; sleep 1; done
grep -q READY $D/watcher.out || { echo "watcher not ready"; cat $D/watcher.out; }
HOGS=""
if [ -n "$HOG" ]; then
  # Hogs stop on their own after one pass of the file: in the equal setting they outrank sshd, so a dropped
  # session must not leave them spinning (Dec 6: it did, and the VM needed a reboot).
  END=$(( $(date +%s) + N / 10 + 30 ))
  for i in 1 2 3 4; do
    on $HOG sh -c "while [ \$(date +%s) -lt $END ]; do i=0; while [ \$i -lt 20000 ]; do i=\$((i+1)); done; done" &
    HOGS="$HOGS $!"
  done
fi
sleep 3
pidin -f aNpPl > $D/pidin-during.txt 2>/dev/null   # proof of the priorities and CPUs in effect
# one pass of the file (N frames at 10 fps) minus what already played, minus the last request's length
T=$(( N / 10 - $(grep -c '^FRAME' $D/frames.out) / 10 - 8 ))
on -p 40r python3 requests.py "$T" "$WORDS" > $D/requests.out 2>&1
sleep 8
[ -n "$HOGS" ] && kill $HOGS
kill $FPID; slay -f python3 2>/dev/null; slay -f bridge gatekeeper player 2>/dev/null
echo qnxuser | sudo -S slay -f attn_resmgr 2>/dev/null
echo "done $MODE: $(grep -c '^REQ' $D/requests.out) requests, $(grep -c '^READING' $D/watcher.out) readings"
