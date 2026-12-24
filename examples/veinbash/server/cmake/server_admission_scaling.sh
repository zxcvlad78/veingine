#!/bin/sh
set -eu
server=$1;client=$2;assets=$3;fixture=$4;python=$5;count=$6;ca=$7;cert=$9;shift 9;key=$1
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-scaling.XXXXXX");pid=
cleanup(){ if [ -n "$pid" ];then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi;rm -rf -- "$root"; }
trap cleanup EXIT INT TERM
umask 077
mkdir "$root/world" "$root/credentials"
"$python" "$fixture/../scaling_fixture.py" "$fixture" "$root/world" "$count"
cp "$assets/environment.lua" "$root/world/"
. "$(dirname "$0")/admission_fixture.sh"
admission_fixture_init "$root/credentials"
i=$count
while [ "$i" -gt 0 ];do i=$((i-1));seat=$(printf 'seat%03d' "$i");admission_fixture_ticket "$seat" "principal-$seat" "$seat";done
"$server" --assets "$root/world" --catalog session_catalog.lua --map multiseat_fixture --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$roster" --admission-pending "$count" --admission-timeout-ms 2000 >"$root/server.log" 2>&1 &
pid=$!;attempts=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-tls-authenticated port=[1-9][0-9]*$' "$root/server.log";do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempts" -ge 120 ];then cat "$root/server.log";exit 1;fi
    attempts=$((attempts+1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$root/server.log")
if ! "$client" "$root/world" "$port" "$ca" "$root/credentials";then cat "$root/server.log";exit 1;fi
awk '/^VmHWM:/{print "SCALING_SERVER_PEAK_RSS_KIB=" $2}' "/proc/$pid/status"
status=0;kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$root/server.log";test "$status" -eq 0
grep -q '^HEADLESS_STOPPED .*dropped_ns=0' "$root/server.log"
accepted=$((count*6));rejected=$((count*4));connected=$((count+1))
grep -Eq "^LOCAL_RPC connected=$connected accepted=$accepted rejected=$rejected malformed=1 limited=0 reply_failures=0$" "$root/server.log"
grep -Eq "^LOCAL_AUTH accepted=$connected denied=0 timeout=$count$" "$root/server.log"
