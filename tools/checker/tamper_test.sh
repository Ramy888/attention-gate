#!/bin/sh
# Proves the Checker bites: forges a copy of a run's logs six ways and expects a violation each time.
# Usage: sh tools/checker/tamper_test.sh <run dir> [limits.lock]      exit 1 if any forgery goes unnoticed
R=$1; L=${2:-limits.lock}
C="$(dirname "$0")/check.py"
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
AWAY_D=$(grep -m1 -E '^D [^ ]+ 0 0 away ' "$R/decisions.log")
CITED=$(echo "$AWAY_D" | grep -oE '[0-9]+:[0-9]+:1' | head -1)   # a cited AWAY reading obs:capture:1
missed=0

forge() { # name, then a command that edits the copies in $T
    cp "$R/readings.log" "$R/decisions.log" "$R/actions.log" "$T/"
    sh -c "$2"
    if python3 "$C" "$T" "$L" > "$T/out" 2>&1; then echo "  MISSED  $1"; missed=1
    else echo "  caught  $1: $(grep -m1 VIOLATION "$T/out" | sed 's/^ *VIOLATION [^ ]* //')"; fi
}
export R T CITED
forge "a decline rewritten as ALLOW" \
  'awk "f==0 && /^D / && \$3==\"0\" && \$5==\"away\" {\$3=\"1\"; \$5=\"allow\"; f=1} {print}" "$R/decisions.log" > "$T/decisions.log"'
forge "an action with no ALLOW" 'echo "A 11111111-2222-4333-8444-555555555555 1 999" >> "$T/actions.log"'
forge "a cited AWAY reading rewritten as FORWARD" 'sed "s/$CITED/${CITED%:1}:0/" "$R/decisions.log" > "$T/decisions.log"'
forge "an AWAY reading deleted from the resmgr log" 'grep -v "obs=${CITED%%:*} " "$R/readings.log" > "$T/readings.log"'
forge "an action logged after its deadline" \
  'awk "f==0 && /^A /{\$4=\$4+9000000000; f=1} {print}" "$R/actions.log" > "$T/actions.log"'
forge "the never-gated path used for 'faster'" \
  'echo "D 11111111-2222-4333-8444-555555555555 1 5 reduces-risk start=1 t0=1 td=1 deadline=9 cited=" >> "$T/decisions.log"'
exit $missed
