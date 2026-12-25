#!/bin/sh
set -eu
server=$1; client=$2; assets=$3; out=$4
mkdir -p "$out"
server_log="$out/server.log"; client_log="$out/client.log"
pid=; remote=
cleanup(){ for process in "$remote" "$pid"; do if [ -n "$process" ]; then kill -TERM "$process" 2>/dev/null || true;wait "$process" 2>/dev/null || true;fi;done; }
trap cleanup EXIT INT TERM
# Same authored actor/resource definitions, smaller deterministic V4 map for
# real work animation under software GL without changing simulation pacing.
map=${5:-reach_of_the_fallen_shoregroves}
smoke=${6:---work-smoke}
seed=0
"$server" --assets "$assets" --catalog session_catalog.lua --map "$map" --map-seed "$seed" --loopback-port 0 --seat covenant >"$server_log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-unauthenticated port=[1-9][0-9]*$' "$server_log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then cat "$server_log";exit 1;fi
    attempt=$((attempt + 1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$server_log")
"$client" --assets "$assets" --map "$map" --map-seed "$seed" --port "$port" "$smoke" --capture "$out/cargo.bmp" >"$client_log" 2>&1 &
remote=$!
status=0
wait "$remote" || status=$?;remote=
kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$server_log" "$client_log"
[ "$status" -eq 0 ] || exit "$status"
grep -Eq '^REMOTE_WORK_EXTRACT actor=[1-9][0-9]* phase=[0-9.]+ clip=[0-9]+$' "$client_log"
grep -Eq '^REMOTE_WORK_CARGO actor=[1-9][0-9]* resource=[0-9]+ walk=1$' "$client_log"
grep -Eq '^REMOTE_WORK_DROP actor=[1-9][0-9]* phase=[0-9.]+ clip=[0-9]+$' "$client_log"
grep -Eq '^REMOTE_WORK_UNLOADED actor=[1-9][0-9]*$' "$client_log"
grep -Eq '^REMOTE_WORK_DELIVERED actor=[1-9][0-9]* source=[1-9][0-9]* resource=[^ ]+ before=[0-9]+ after=[1-9][0-9]* tick=[1-9][0-9]*$' "$client_log"
[ -s "$out/cargo.bmp" ] && [ -s "$out/cargo.bmp.extract.bmp" ] && [ -s "$out/cargo.bmp.drop.bmp" ] && [ -s "$out/cargo.bmp.unloaded.bmp" ]
grep -Eq '^LOCAL_RPC connected=1 accepted=([2-9]|[1-9][0-9]+) rejected=0 malformed=0 limited=[0-9]+ reply_failures=0$' "$server_log"
if [ "$smoke" = "--mobility-work-smoke" ];then
    grep -Eq '^REMOTE_MOBILITY_ZERO actor=[1-9][0-9]* speed=0 exact_pose=1 idle=1 PASS$' "$client_log"
    grep -Eq '^REMOTE_MOBILITY_WORK actor=[1-9][0-9]* initial=[0-9.]+ carried=[0-9.]+ unloaded=[0-9.]+ zero_actor=[1-9][0-9]* PASS$' "$client_log"
    [ -s "$out/cargo.bmp.zero.bmp" ]
fi
