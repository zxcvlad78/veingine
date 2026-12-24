#!/bin/sh
set -eu
server=$1;probe=$2;assets=$3;fixture=$4;python=$5;ca=$6;cert=$8;key=$9
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-chunk-live.XXXXXX");pid=
cleanup(){ if [ -n "$pid" ];then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi;rm -rf -- "$root"; }
trap cleanup EXIT INT TERM
umask 077
mkdir "$root/world" "$root/credentials"
"$python" "$fixture/../snapshot_chunk_fixture.py" "$fixture" "$root/world" 4095 4095
cp "$assets/environment.lua" "$root/world/"
. "$(dirname "$0")/admission_fixture.sh"
admission_fixture_init "$root/credentials"
admission_fixture_ticket blue principal-blue blue
admission_fixture_ticket red principal-red red
"$server" --assets "$root/world" --catalog session_catalog.lua --map multiseat_fixture --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$roster" --snapshot-rows 8192 --snapshot-mib 4 --snapshot-pending-mib 4 >"$root/server.log" 2>&1 &
pid=$!;tries=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-tls-authenticated port=[1-9][0-9]*$' "$root/server.log";do
    if ! kill -0 "$pid" 2>/dev/null || [ "$tries" -ge 120 ];then cat "$root/server.log";exit 1;fi
    tries=$((tries+1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$root/server.log")
if ! "$probe" live "$root/world" 4096 "$port" "$ca" "$root/credentials";then cat "$root/server.log";exit 1;fi
status=0;kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$root/server.log";test "$status" -eq 0
grep -q '^LOCAL_RPC connected=2 accepted=2 rejected=0 malformed=0 limited=0 reply_failures=0$' "$root/server.log"
grep -q '^LOCAL_AUTH accepted=2 denied=0 timeout=0$' "$root/server.log"
grep -q '^HEADLESS_STOPPED .*dropped_ns=0' "$root/server.log"
