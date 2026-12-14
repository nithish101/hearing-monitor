#!/bin/sh
# smoke.sh - run the simulation and stop it with each stop signal
#
# Checks that SIGINT, SIGTERM and SIGHUP each end the program cleanly
# (exit status 0, summary printed) and quickly (well under a second).
#
# Usage: tests/smoke.sh ./hearing_monitor

set -u
BIN=${1:-./hearing_monitor}
OUT=$(mktemp)
status=0

for sig in INT TERM HUP; do
    "$BIN" > "$OUT" 2>&1 &
    pid=$!
    sleep 1.5
    start=$(date +%s%N)
    kill -s "$sig" "$pid"
    wait "$pid"
    code=$?
    ms=$(( ($(date +%s%N) - start) / 1000000 ))

    if [ "$code" -ne 0 ]; then
        echo "SIG$sig: exit status $code, expected 0"; status=1
    elif ! grep -q "Final noise dose" "$OUT"; then
        echo "SIG$sig: no summary printed"; status=1
    elif [ "$ms" -gt 500 ]; then
        echo "SIG$sig: took ${ms} ms to stop"; status=1
    else
        echo "SIG$sig: stopped cleanly in ${ms} ms"
    fi
done

rm -f "$OUT"
exit $status
