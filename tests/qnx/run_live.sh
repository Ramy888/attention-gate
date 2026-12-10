#!/bin/sh
# The chain with live input: frames arrive from the Mac over TCP (tools/live/send_frames.py, port 5700) and
# requests over UDP 5600 (tools/live/listen.py or requests.py on the Mac). Same processes and limits as
# run_replay.sh in its "none" setting. Ends when the frame sender closes (frame source prints EOF) or after
# <seconds>, whichever is first. Run as qnxuser in the replay directory:
#   sh run_live.sh <limits.lock> [seconds=600] [dir=lrun]
cd "$(dirname "$0")"
# Re-launch through on, as run_replay.sh does: started plainly from an ssh session, the whole chain vanished
# about a minute after the session closed (Dec 10).
[ -z "$AG_TOP" ] && AG_TOP=1 exec on -p 10r sh "$0" "$@"
LK=$1 SECS=${2:-600} D=${3:-lrun}
# AG_SEAL=<policy.bin> (pushed this boot): each process with its own type from policy/attention_gate.pol, the
# Watcher as uid 1001, the only uid the resource manager then lets write readings.
WUID=$(id -u)
t() { ty=$1 u=$2; shift 2
  if [ -n "$AG_SEAL" ]; then echo qnxuser | sudo -S -p "" on -S "$AG_SEAL" -T "$ty" -u "$u" "$@"; else "$@"; fi; }
if [ -n "$AG_SEAL" ]; then WUID=1001; chmod o+x "$HOME"; fi   # uid 1001 must reach this directory
lim() { sed -n "s/^$1=//p" "$LK"; }
slay -f python3 frame_source bridge gatekeeper player 2>/dev/null; echo qnxuser | sudo -S slay -f attn_resmgr 2>/dev/null
rm -rf $D && mkdir $D
echo live > $D/mode.txt
if [ -n "$AG_SEAL" ]; then RT="-S $AG_SEAL -T attn_t"; else RT=""; fi
echo qnxuser | sudo -S on -p 10r $RT ./attn_resmgr $WUID $D/readings.log > $D/resmgr.out 2>&1 &
sleep 2
t player_t 1000 ./player $D/actions.log > $D/player.out 2>&1 &
t gate_t 1000 ./gatekeeper $D/decisions.log "$(lim fresh)" "$(lim gap)" "$(lim onset)" "$(lim wait)" > $D/gatekeeper.out 2>&1 &
t bridge_t 1000 ./bridge > $D/bridge.out 2>&1 &
t frames_t 1000 ./frame_source tcp:5700 320 360 10 $D/ctl > $D/frames.out 2>&1 &
sleep 1
t watcher_t $WUID python3 watcher.py face.task "$LK" > $D/watcher.out 2>&1 &
for i in $(seq 1 120); do grep -q READY $D/watcher.out && break; sleep 1; done
grep -q READY $D/watcher.out && echo "LIVE READY: start the frame sender" || { echo "watcher not ready"; cat $D/watcher.out; }
END=$(( $(date +%s) + SECS ))
while [ "$(date +%s)" -lt $END ] && ! grep -q '^EOF' $D/frames.out; do sleep 1; done
sleep 8   # let the last requests finish
echo qnxuser | sudo -S -p "" slay -f python3 frame_source bridge gatekeeper player 2>/dev/null   # some run as uid 1001 when sealed
echo qnxuser | sudo -S slay -f attn_resmgr 2>/dev/null
echo "done live: $(grep -c '^FRAME' $D/frames.out) frames, $(grep -c '^READING' $D/watcher.out) readings, $(grep -c '^D ' $D/decisions.log) decisions"
