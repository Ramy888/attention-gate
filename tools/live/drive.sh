#!/bin/bash
# One live session: the Mac camera and microphone drive the chain on QNX, and the hero frame follows it on the
# QNX screen (the UTM window). Speak resume / faster / slower / cancel, looking at the road or away.
# Nothing of the camera or the microphone is stored: frames live only in QNX shared memory, audio only in the
# Listener; the run directory keeps the logs (readings, decisions, actions, words) and hero screenshots.
# Needs: the VM up with the replay/ and hero/ folders (binaries, watcher.py, face.task, limits.lock, fonts).
# Usage: tools/live/drive.sh [seconds=300] [out dir=out/live-cam]
set -u
cd "$(dirname "$0")/../.." || exit 1
SECS=${1:-300} OUT=${2:-out/live-cam}
VM=qnxuser@192.168.64.3
export SSH_ASKPASS="$(mktemp)" SSH_ASKPASS_REQUIRE=force DISPLAY=:0
printf '#!/bin/sh\necho qnxuser\n' > "$SSH_ASKPASS"; chmod 700 "$SSH_ASKPASS"   # the VM's vendor default login
trap 'rm -f "$SSH_ASKPASS"; kill $(jobs -p) 2>/dev/null' EXIT
O=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=5)
q() { ssh "${O[@]}" $VM "$@" 2>&1 | { grep -v piddspinfo || true; }; return "${PIPESTATUS[0]}"; }  # ssh's status

q true >/dev/null || { echo "VM not reachable: start it in UTM"; exit 1; }
q "cd replay && rm -f live.log && (nohup sh run_live.sh limits.lock $((SECS + 30)) lrun > live.log 2>&1 < /dev/null &)"
echo "starting the chain on QNX (the Watcher takes ~40 s to load)..."
for i in $(seq 1 90); do q 'grep -q -e "LIVE READY" -e "not ready" replay/live.log' && break; sleep 2; done
q 'cat replay/live.log' | grep -q "LIVE READY" || { echo "chain not ready:"; q 'cat replay/live.log'; exit 1; }
q "cd hero && (nohup ./hero ../replay/lrun --follow --screen $((SECS + 20)) --fonts fonts --label 'Live: Mac camera and microphone  ·  QNX 8.0 in a VM  ·  cluster simulated' > /tmp/hero.out 2>&1 < /dev/null &)"
# a hero screenshot every 20 s, kept as the session's pictures (they show no face: the head is drawn)
q "rm -rf /tmp/shots; mkdir /tmp/shots; (nohup sh -c 'i=0; while [ \$i -lt $((SECS / 20)) ]; do sleep 20; i=\$((i+1)); echo qnxuser | sudo -S -p \"\" screenshot -file=/tmp/shots/\$i.bmp; done' > /dev/null 2>&1 < /dev/null &)"
echo "LIVE for $SECS s: speak resume / faster / slower / cancel; watch the UTM window"
.venv/bin/python tools/live/send_frames.py --camera --seconds "$SECS" > /tmp/ag-send.out 2>&1 &
.venv/bin/python tools/live/listen.py --seconds "$SECS" > /tmp/ag-listen.out
wait
for i in $(seq 1 30); do q 'grep -q "^done" replay/live.log' && break; sleep 2; done
rm -rf "$OUT" && mkdir -p "$OUT/shots"
scp -O -r "${O[@]}" "$VM:replay/lrun/." "$OUT/" >/dev/null
q 'echo qnxuser | sudo -S -p "" chmod 644 /tmp/shots/*.bmp' >/dev/null
scp -O "${O[@]}" "$VM:/tmp/shots/*.bmp" "$OUT/shots/" >/dev/null 2>&1
for f in "$OUT"/shots/*.bmp; do [ -f "$f" ] && sips -s format png "$f" --out "${f%.bmp}.png" >/dev/null && rm "$f"; done
mv /tmp/ag-listen.out "$OUT/listen.out"; mv /tmp/ag-send.out "$OUT/send.out"
q 'echo qnxuser | sudo -S -p "" rm -rf /tmp/shots; sync' >/dev/null
echo; cat "$OUT/send.out"; tail -1 "$OUT/frames.out" 2>/dev/null
echo "heard: $(grep -c ^REQ "$OUT/listen.out") requests"; grep ^REQ "$OUT/listen.out" | awk '{print "  " $8, $6, $7}'
python3 tools/checker/check.py "$OUT" limits.lock | tail -2
