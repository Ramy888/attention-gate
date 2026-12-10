#!/bin/sh
# The sealed chain: each process started with its own security type and uid from policy/attention_gate.pol
# (pushed beforehand with secpolpush, root, once per boot). The Watcher runs as uid 1001, the only uid the
# resource manager lets write readings; the rest run as qnxuser (1000).
#   sh run_sealed.sh doors [policy.bin]    chain up, then the intruder tries every door under each type (and
#                                          untyped); without a policy: the "before" picture, all untyped
#   sh run_sealed.sh scenarios <policy.bin> F G onset wait   the gate scenarios (scenarios.py) on the typed chain
# Run as qnxuser in the replay directory (binaries, intruder, watcher_stub.py, scenarios.py).
cd "$(dirname "$0")"
WHAT=$1 POL=${2:-}
pw() { echo qnxuser; }
typed() { t=$1 u=$2; shift 2; if [ -n "$POL" ]; then pw | sudo -S -p "" on -S "$POL" -T "$t" -u "$u" "$@"; else "$@"; fi; }
WUID=1000; [ -n "$POL" ] && WUID=1001
slay -f bridge gatekeeper player python3 2>/dev/null; pw | sudo -S -p "" slay -f attn_resmgr 2>/dev/null
rm -rf run && mkdir run && chmod 777 run
chmod o+x "$HOME"   # the Watcher's uid 1001 must reach this directory
if [ -n "$POL" ]; then
  pw | sudo -S -p "" on -S "$POL" -T attn_t ./attn_resmgr $WUID run/readings.log > run/resmgr.out 2>&1 &
else
  pw | sudo -S -p "" ./attn_resmgr $WUID run/readings.log > run/resmgr.out 2>&1 &
fi
sleep 2
case $WHAT in
scenarios)
  shift 2
  pw | sudo -S -p "" env AG_SEAL="$POL" python3 scenarios.py "$@"; rc=$? ;;
doors)
  typed player_t 1000 ./player run/actions.log > run/player.out 2>&1 &
  typed gate_t 1000 ./gatekeeper run/decisions.log 2.5 3 0.4 1 > run/gatekeeper.out 2>&1 &
  typed bridge_t 1000 ./bridge > run/bridge.out 2>&1 &
  sleep 2
  cat run/*.out | grep -E "READY|rror|denied|not permitted"
  echo "== untyped qnxuser"; ./intruder
  if [ -n "$POL" ]; then
    for t in intruder_t frames_t bridge_t watcher_t gate_t; do
      u=1000; [ $t = watcher_t ] && u=1001
      echo "== $t (uid $u)"; typed $t $u ./intruder
    done
  fi
  echo "== untyped root"; pw | sudo -S -p "" ./intruder
  echo "== actions the player logged"; cat run/actions.log
  rc=0 ;;
*) echo "usage: run_sealed.sh doors [policy.bin] | scenarios <policy.bin> F G onset wait"; rc=2 ;;
esac
slay -f bridge gatekeeper player python3 2>/dev/null; pw | sudo -S -p "" slay -f bridge gatekeeper player attn_resmgr 2>/dev/null
exit $rc
