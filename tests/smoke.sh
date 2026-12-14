#!/bin/sh
# smoke.sh - run the simulation and stop it with each stop signal
#
# Checks that SIGINT, SIGTERM and SIGHUP each end the program cleanly
# (exit status 0, summary printed) and quickly (within half a second).
# The program must still be running when the signal is sent, and one
# that ignores the signal is killed after two seconds and reported.
#
# Usage: tests/smoke.sh ./hearing_monitor

set -u
BIN=${1:-./hearing_monitor}
OUT=$(mktemp)
trap 'rm -f "$OUT"' EXIT
status=0

# Milliseconds on a monotonic-enough clock; date +%N is GNU-only, so use
# Perl, which Linux and macOS both ship.
now_ms() {
    perl -MTime::HiRes=time -e 'printf "%d\n", time() * 1000'
}

for sig in INT TERM HUP; do
    "$BIN" > "$OUT" 2>&1 &
    pid=$!
    sleep 1.5

    if ! kill -0 "$pid" 2>/dev/null; then
        echo "SIG$sig: the program exited before the signal was sent"
        status=1
        wait "$pid" 2>/dev/null
        continue
    fi

    start=$(now_ms)
    if ! kill -s "$sig" "$pid"; then
        echo "SIG$sig: could not send the signal"
        status=1
        continue
    fi

    # Wait up to 2 s for it to exit, then kill it and report
    waited=0
    while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt 40 ]; do
        sleep 0.05
        waited=$((waited + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        kill -9 "$pid"
        wait "$pid" 2>/dev/null
        echo "SIG$sig: still running 2 s after the signal, killed"
        status=1
        continue
    fi

    wait "$pid"
    code=$?
    ms=$(( $(now_ms) - start ))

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

exit $status
