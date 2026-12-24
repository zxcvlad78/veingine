#!/bin/sh
set -eu
log=$(mktemp)
fixture=$(mktemp -d)
cp "$4"/*.lua "$3/environment.lua" "$fixture/"
pid=
cleanup() {
    if [ -n "$pid" ]; then
        kill -TERM "$pid" 2>/dev/null || true
        wait "$pid" 2>/dev/null || true
    fi
    rm -f "$log"
    rm -rf "$fixture"
}
trap cleanup EXIT INT TERM
"$1" --assets "$3" --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 0 --seat covenant --seat wayfarers >"$log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-unauthenticated port=[1-9][0-9]*$' "$log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then
        cat "$log"; exit 1
    fi
    attempt=$((attempt + 1))
    sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
status=0
"$2" "$port" "$3" "$fixture" || status=$?
kill -TERM "$pid"
wait "$pid" || status=$?
pid=
cat "$log"
[ "$status" -eq 0 ] && grep -Eq '^LOCAL_RPC connected=3 accepted=3 rejected=4 malformed=2 limited=[1-9][0-9]* reply_failures=0$' "$log"
