#!/bin/sh
set -eu
server=$1; client=$2; assets=$3; out=$4
# Test-only authored clock fixture; the same immutable altered bytes are
# loaded by both server and remote AssetServer and enter authority identity.
# Real simulation—not a network test mutation or local presentation clock.
scene="$out/scene"
mkdir -p "$scene"
cp -a "$assets/." "$scene/"
sed -e 's/day_seconds=1200/day_seconds=16/' -e 's/initial_weather=1,/initial_weather=3,/'     "$assets/environment.lua" >"$scene/environment.lua"
grep -q 'day_seconds=16,' "$scene/environment.lua"
grep -q 'initial_weather=3,' "$scene/environment.lua"
server_log="$out/server.log"; client_log="$out/client.log"
pid=; remote=
cleanup(){ for process in "$remote" "$pid"; do if [ -n "$process" ]; then kill -TERM "$process" 2>/dev/null || true;wait "$process" 2>/dev/null || true;fi;done; }
trap cleanup EXIT INT TERM
map=reach_of_the_fallen_shoregroves
"$server" --assets "$scene" --catalog session_catalog.lua --map "$map" --map-seed 0 --loopback-port 0 --seat covenant >"$server_log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-unauthenticated port=[1-9][0-9]*$' "$server_log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then cat "$server_log";exit 1;fi
    attempt=$((attempt + 1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$server_log")
"$client" --assets "$scene" --map "$map" --map-seed 0 --port "$port" --environment-smoke --capture "$out/day.bmp" >"$client_log" 2>&1 &
remote=$!
status=0
wait "$remote" || status=$?;remote=
kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$server_log" "$client_log"
[ "$status" -eq 0 ] || exit "$status"
grep -Eq '^REMOTE_ENVIRONMENT_CAPTURE mode=day tick=[1-9][0-9]* .* submitted=[1-9][0-9]*$' "$client_log"
grep -Eq '^REMOTE_ENVIRONMENT_CAPTURE mode=night tick=[1-9][0-9]* .* submitted=[1-9][0-9]*$' "$client_log"
[ -s "$out/day.bmp" ] && [ -s "$out/day.bmp.night.bmp" ] && ! cmp -s "$out/day.bmp" "$out/day.bmp.night.bmp"
grep -Eq '^LOCAL_RPC connected=1 accepted=0 rejected=0 malformed=0 limited=[0-9]+ reply_failures=0$' "$server_log"
