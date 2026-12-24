#!/bin/sh
set -eu
server=$1; client=$2; assets=$3; out=$4
map=${5:-reach_of_the_fallen}; transport=loopback-unauthenticated; tls_ca=; smoke=${7:---smoke}
if [ "$map" = --tls-fixture ]; then
    [ "$#" -eq 11 ];map=reach_of_the_fallen;tls_ca=$6;transport=loopback-tls-unauthenticated;smoke=--smoke
    set -- --tls-cert "$8" --tls-key "$9"
elif [ "$#" -ge 6 ]; then set -- --map-seed "$6"; else set --; fi
mkdir -p "$out"
server_log="$out/server.log"
a_log="$out/a.log"
b_log="$out/b.log"
pid= a= b=
cleanup(){
    for process in "$a" "$b" "$pid"; do
        if [ -n "$process" ]; then kill -TERM "$process" 2>/dev/null || true; wait "$process" 2>/dev/null || true; fi
    done
}
trap cleanup EXIT INT TERM
"$server" --assets "$assets" --catalog session_catalog.lua --map "$map" "$@" --loopback-port 0 --seat covenant --seat wayfarers >"$server_log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq "^HEADLESS_READY .*transport=$transport port=[1-9][0-9]*$" "$server_log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then cat "$server_log"; exit 1; fi
    attempt=$((attempt + 1)); sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$server_log")
if [ -n "$tls_ca" ]; then set -- --tls-ca "$tls_ca" --tls-host localhost;fi
"$client" --assets "$assets" --map "$map" "$@" --port "$port" "$smoke" --capture "$out/a.bmp" >"$a_log" 2>&1 &
a=$!
"$client" --assets "$assets" --map "$map" "$@" --port "$port" "$smoke" --capture "$out/b.bmp" >"$b_log" 2>&1 &
b=$!
status=0
wait "$a" || status=$?; a=
wait "$b" || status=$?; b=
kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$server_log" "$a_log" "$b_log"
[ "$status" -eq 0 ] || exit "$status"
grep -Eq '^REMOTE_MOVED seat=(covenant|wayfarers) actor=[1-9][0-9]* tick=[1-9][0-9]* ordinal=[1-9][0-9]* submitted=[1-9][0-9]* drawcalls=[1-9][0-9]*$' "$a_log"
grep -Eq '^REMOTE_MOVED seat=(covenant|wayfarers) actor=[1-9][0-9]* tick=[1-9][0-9]* ordinal=[1-9][0-9]* submitted=[1-9][0-9]* drawcalls=[1-9][0-9]*$' "$b_log"
seat_a=$(sed -n 's/^REMOTE_MOVED seat=\([^ ]*\).*/\1/p' "$a_log")
seat_b=$(sed -n 's/^REMOTE_MOVED seat=\([^ ]*\).*/\1/p' "$b_log")
[ "$seat_a" != "$seat_b" ] && [ -s "$out/a.bmp" ] && [ -s "$out/b.bmp" ]
grep -Eh '^REMOTE_PLACED seat=(covenant|wayfarers) building=[1-9][0-9]* tick=[1-9][0-9]* ordinal=[1-9][0-9]*$' "$a_log" "$b_log"
grep -Eq '^REMOTE_STOPPED seat=(covenant|wayfarers) actor=[1-9][0-9]* sequence=[1-9][0-9]* tick=[1-9][0-9]*$' "$a_log"
grep -Eq '^REMOTE_STOPPED seat=(covenant|wayfarers) actor=[1-9][0-9]* sequence=[1-9][0-9]* tick=[1-9][0-9]*$' "$b_log"
grep -Eq '^REMOTE_HUD seat=(covenant|wayfarers) keyboard_move=1 ecs_click_stop=1 selected=[1-9][0-9]* actions=[1-9][0-9]*$' "$a_log"
grep -Eq '^REMOTE_HUD seat=(covenant|wayfarers) keyboard_move=1 ecs_click_stop=1 selected=[1-9][0-9]* actions=[1-9][0-9]*$' "$b_log"
grep -Eq '^LOCAL_RPC connected=2 accepted=([5-9]|[1-9][0-9]+) rejected=[0-9]+ malformed=0 limited=[0-9]+ reply_failures=0$' "$server_log"
if [ "$smoke" = "--service-stall-smoke" ];then
    grep -Eh '^REMOTE_STALL elapsed_ms=[1-9][0-9]* network_polls=[1-9][0-9]* pinned_ordinal=[1-9][0-9]* PASS=1$' "$a_log" "$b_log"
fi
