#!/bin/sh
set -eu
server=$1;client=$2;assets=$3;ca=$4;wrong_ca=$5;cert=$6;key=$7;wrong_key=$9
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-game-tls.XXXXXX")
pid=
cleanup(){ if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi;rm -rf -- "$root"; }
trap cleanup EXIT INT TERM
base(){ "$server" --assets "$assets" --catalog session_catalog.lua --map reach_of_the_fallen "$@"; }
reject(){
    if base "$@" >"$root/reject.log" 2>&1; then cat "$root/reject.log";exit 1;fi
    ! grep -q '^HEADLESS_READY' "$root/reject.log"
}
reject --loopback-port 0 --seat covenant --tls-cert "$cert" --ticks 1
reject --tls-cert "$cert" --tls-key "$key" --ticks 1
# No socket may be opened for an externally reachable unauthenticated listener.
reject --port 0 --bind-address 0.0.0.0 --seat covenant --ticks 1
reject --port 0 --bind-address 0.0.0.0 --seat covenant --tls-cert "$cert" --tls-key "$key" --ticks 1
reject --port 0 --bind-address :: --seat covenant --tls-cert "$cert" --tls-key "$key" --ticks 1
reject --port 0 --bind-address 0.0.0.0 --tls-cert "$cert" --tls-key "$key" --admission-file "$root/missing-roster" --ticks 1
reject --loopback-port 0 --seat covenant --tls-cert "$cert" --tls-key "$wrong_key" --ticks 1
cp "$key" "$root/insecure.key";chmod 0644 "$root/insecure.key"
reject --loopback-port 0 --seat covenant --tls-cert "$cert" --tls-key "$root/insecure.key" --ticks 1
mkfifo "$root/not-certificate"
reject --loopback-port 0 --seat covenant --tls-cert "$root/not-certificate" --tls-key "$key" --ticks 1
"$server" --assets "$assets" --catalog session_catalog.lua --map reach_of_the_fallen --loopback-port 0 --seat covenant --seat wayfarers --tls-cert "$cert" --tls-key "$key" >"$root/server.log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq '^HEADLESS_READY .*transport=loopback-tls-unauthenticated port=[1-9][0-9]*$' "$root/server.log";do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 120 ];then cat "$root/server.log";exit 1;fi
    attempt=$((attempt+1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$root/server.log")
status=0
"$client" "$assets" "$port" "$ca" "$wrong_ca" || status=$?
kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$root/server.log"
[ "$status" -eq 0 ] && grep -Eq '^LOCAL_RPC connected=3 accepted=3 rejected=0 malformed=0 limited=0 reply_failures=0$' "$root/server.log"
