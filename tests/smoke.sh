#!/bin/sh
# smoke.sh - start the real program and check how it stops
#
# Checks that SIGINT, SIGTERM and SIGHUP each end the program cleanly
# (exit status 0, summary printed) and quickly (within 150 ms), that a
# SIGTERM and SIGHUP sent together still give a clean stop, and, for the
# simulation build, that a mistyped HEARING_MONITOR_SEED is refused.
#
# Each signal is sent after a random delay, so a slow stop cannot hide by
# landing at the same point of the one-second display loop every time.
# The program must still be running when a signal is sent, and one that
# ignores it is killed after two seconds and reported.
#
# Usage: tests/smoke.sh [program] [sim|pi]
#   sim (the default) also checks the seed; pi skips that check, because
#   the Pi build has no simulation.

set -u
BIN=${1:-./hearing_monitor}
MODE=${2:-sim}
OUT=$(mktemp)
trap 'rm -f "$OUT"' EXIT
status=0
LIMIT_MS=150

# Milliseconds; date +%N is GNU-only, so use Perl, which Linux and macOS
# both ship.
now_ms() {
    perl -MTime::HiRes=time -e 'printf "%d\n", time() * 1000'
}

# A delay between 1.2 and 2.2 seconds
random_delay() {
    perl -e 'printf "%.3f\n", 1.2 + rand(1.0)'
}

# stop_with NAME SIGNAL... - start the program, send the signals back to
# back after a random delay and check that it stops cleanly and quickly
stop_with() {
    name=$1
    shift

    "$BIN" > "$OUT" 2>&1 &
    pid=$!
    sleep "$(random_delay)"

    if ! kill -0 "$pid" 2>/dev/null; then
        echo "$name: the program exited before the signal was sent"
        status=1
        wait "$pid" 2>/dev/null
        return
    fi

    start=$(now_ms)
    for sig in "$@"; do
        if ! kill -s "$sig" "$pid"; then
            echo "$name: could not send SIG$sig"
            status=1
            kill -9 "$pid" 2>/dev/null
            wait "$pid" 2>/dev/null
            return
        fi
    done

    # Wait up to 2 s for it to exit, checking every 10 ms, then kill it
    waited=0
    while kill -0 "$pid" 2>/dev/null && [ "$waited" -lt 200 ]; do
        sleep 0.01
        waited=$((waited + 1))
    done
    if kill -0 "$pid" 2>/dev/null; then
        kill -9 "$pid"
        wait "$pid" 2>/dev/null
        echo "$name: still running 2 s after the signal, killed"
        status=1
        return
    fi

    wait "$pid"
    code=$?
    ms=$(( $(now_ms) - start ))

    if [ "$code" -ne 0 ]; then
        echo "$name: exit status $code, expected 0"; status=1
    elif ! grep -q "Final noise dose" "$OUT"; then
        echo "$name: no summary printed"; status=1
    elif [ "$ms" -gt "$LIMIT_MS" ]; then
        echo "$name: took ${ms} ms to stop, limit ${LIMIT_MS} ms"; status=1
    else
        echo "$name: stopped cleanly in ${ms} ms"
    fi
}

stop_with SIGINT  INT
stop_with SIGTERM TERM
stop_with SIGHUP  HUP
stop_with "SIGTERM and SIGHUP together" TERM HUP

# A mistyped seed must stop the program with status 2 before it starts
if [ "$MODE" = sim ]; then
    HEARING_MONITOR_SEED=12abc "$BIN" > "$OUT" 2>&1
    code=$?
    if [ "$code" -ne 2 ]; then
        echo "bad seed: exit status $code, expected 2"; status=1
    elif ! grep -q "HEARING_MONITOR_SEED must be a whole number" "$OUT"; then
        echo "bad seed: no error message"; status=1
    else
        echo "bad seed: refused"
    fi
fi

exit $status
