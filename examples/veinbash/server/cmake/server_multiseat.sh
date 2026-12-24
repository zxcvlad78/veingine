#!/bin/sh
set -eu
server=$1
client=$2
assets=$3
fixture=$4
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-server-seats.XXXXXX")
pid=
cleanup(){
    if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
    rm -rf -- "$root"
}
trap cleanup EXIT INT TERM
cp "$fixture/"*.lua "$root/"
cp "$assets/environment.lua" "$root/"
launch(){
    log=$1; shift
    "$server" --assets "$root" --catalog session_catalog.lua --map multiseat_fixture --loopback-port 0 --seat blue --seat red --seat green --seat gold "$@" >"$log" 2>&1 &
    pid=$!
    attempts=0
    while ! grep -Eq '^HEADLESS_READY .*port=[1-9][0-9]*$' "$log"; do
        if ! kill -0 "$pid" 2>/dev/null || [ "$attempts" -ge 120 ]; then cat "$log"; exit 1; fi
        attempts=$((attempts+1)); sleep .05
    done
    port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
}
stop(){
    kill -TERM "$pid";wait "$pid";pid=
    cat "$1"
    grep -q '^HEADLESS_STOPPED .*dropped_ns=0' "$1"
    # A timed-out overflow socket may remain in the kernel backlog until one
    # slot frees; its queued hello can complete before its FIN is drained.
    # It never got a published projection or a mutation in the client test.
    grep -Eq '^LOCAL_RPC connected=(6|7) accepted=6 rejected=3 ' "$1"
}
# Duplicate authored identity should never bind a listener or announce READY.
if "$server" --assets "$root" --catalog session_catalog.lua --map multiseat_fixture --loopback-port 0 --seat blue --seat blue --ticks 1 >"$root/duplicate.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/duplicate.log"
launch "$root/first.log" --save-on-stop "$root/four.save"
"$client" "$root" "$port"
stop "$root/first.log"
grep -q HEADLESS_SAVE_WRITTEN "$root/first.log"
printf "Four-player checkpoint bytes=%s\n" "$(wc -c <"$root/four.save")"
launch "$root/second.log" --load-save "$root/four.save"
"$client" "$root" "$port" "$root/four.save"
stop "$root/second.log"
