#!/bin/sh
# smoke.sh - start the real program and check how it stops
#
# Checks that SIGINT, SIGTERM and SIGHUP each end the program cleanly
# (exit status 0, summary printed) and quickly (within 100 ms), that a
# SIGTERM and SIGHUP sent together still give a clean stop, that a closed
# output (`| head`) stops it cleanly too, that SIGINT still works while
# nothing reads the output (Linux only), and, for the
# simulation build, that a mistyped HEARING_MONITOR_SEED is refused.
#
# Each signal is sent after a random delay, so a slow stop cannot hide by
# landing at the same point of the once-per-reading display loop every
# time.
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
LIMIT_MS=100

HERE=$(dirname "$0")

# stop_with NAME SIGNAL... - start the program, send the signals back to
# back after a random delay and check that it stops cleanly and quickly.
# The timing is done inside one Perl process (stop_with.pl), so a busy
# machine slows the measurement no more than it slows the program.
stop_with() {
    name=$1
    shift
    perl "$HERE/stop_with.pl" "$LIMIT_MS" "$name" "$BIN" "$@" || status=1
}

stop_with SIGINT  INT
stop_with SIGTERM TERM
stop_with SIGHUP  HUP
stop_with "SIGTERM and SIGHUP together" TERM HUP

# Output piped into something that exits must stop it cleanly, not kill it
perl "$HERE/closed_output.pl" "$BIN" || status=1

# A write error other than a closed pipe (a full disk) exits 1 with the
# reason; /dev/full is Linux-only
if [ -w /dev/full ]; then
    timeout 10 "$BIN" > /dev/full 2> "$OUT"
    code=$?
    if [ "$code" -ne 1 ]; then
        echo "full disk: exit status $code, expected 1"; status=1
    elif ! grep -q "cannot write the dashboard" "$OUT"; then
        echo "full disk: no error message"; status=1
    else
        echo "full disk: stopped with an error"
    fi
fi

# Output that nothing reads any more must not stop Ctrl-C from working
perl "$HERE/stalled_output.pl" "$LIMIT_MS" "$BIN" || status=1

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
