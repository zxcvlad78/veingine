#!/bin/sh
# Real indefinite service process, bounded readiness and graceful SIGTERM.
set -eu
log=$(mktemp)
pid=
cleanup() {
    if [ -n "$pid" ]; then
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -f "$log"
}
trap cleanup EXIT INT TERM
"$1" --assets "$2" --catalog session_catalog.lua --map reach_of_the_fallen >"$log" 2>&1 &
pid=$!
attempt=0
while ! grep -q '^HEADLESS_READY .*transport=disabled' "$log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then
        cat "$log"; exit 1
    fi
    attempt=$((attempt + 1))
    sleep .05
done
# Let the server execute real ticks before termination.
sleep .2
kill -TERM "$pid"
status=0
wait "$pid" || status=$?
pid=
cat "$log"
[ "$status" -eq 0 ] && grep -Eq '^HEADLESS_STOPPED tick=[1-9][0-9]* ' "$log"
