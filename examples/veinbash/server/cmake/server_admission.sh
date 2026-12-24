#!/bin/sh
set -eu
server=$1;client=$2;assets=$3;fixture=$4;python=$5;ca=$6;cert=$8;key=$9
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-admission.XXXXXX")
pid=
cleanup(){ if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi;rm -rf -- "$root"; }
trap cleanup EXIT INT TERM
umask 077
mkdir "$root/world" "$root/credentials"
cp "$fixture/"*.lua "$root/world/"
cp "$assets/environment.lua" "$root/world/"
 . "$(dirname "$0")/admission_fixture.sh"
admission_fixture_init "$root/credentials"
admission_fixture_ticket ticket0 test-principal-alpha gold
admission_fixture_ticket ticket1 test-principal-beta green
admission_fixture_ticket ticket2 test-principal-gamma red
admission_fixture_ticket ticket3 test-principal-delta blue
admission_fixture_ticket wrong
cp "$root/credentials/ticket0" "$root/credentials/insecure";chmod 0644 "$root/credentials/insecure"
base(){ "$server" --assets "$root/world" --catalog session_catalog.lua --map multiseat_fixture "$@"; }
reject(){
    if base "$@" >"$root/reject.log" 2>&1;then cat "$root/reject.log";exit 1;fi
    ! grep -q '^HEADLESS_READY' "$root/reject.log"
}
reject --loopback-port 0 --admission-file "$roster" --ticks 1
reject --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$roster" --seat blue --ticks 1
reject --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --seat blue --admission-pending 2 --ticks 1
for mode in principal seat digest unknown malformed;do
    bad="$root/credentials/bad"
    awk -F '\t' -v mode="$mode" 'BEGIN{OFS="\t"} NR==2{p=$1;s=$2;d=$3}
      NR==3{if(mode=="principal")$1=p;else if(mode=="seat")$2=s;else if(mode=="digest")$3=d;
        else if(mode=="unknown")$2="unknown-seat";else if(mode=="malformed")$3="not-hex"} {print}' "$roster" >"$bad"
    reject --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$bad" --ticks 1
done
cp "$roster" "$root/credentials/world-readable";chmod 0644 "$root/credentials/world-readable"
reject --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$root/credentials/world-readable" --ticks 1
mkfifo "$root/credentials/fifo"
reject --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$root/credentials/fifo" --ticks 1
launch(){
    log=$1;shift
    "$server" --assets "$root/world" --catalog session_catalog.lua --map multiseat_fixture --loopback-port 0 --tls-cert "$cert" --tls-key "$key" --admission-file "$roster" --admission-pending 2 --admission-timeout-ms 700 "$@" >"$log" 2>&1 &
    pid=$!
    attempts=0
    while ! grep -Eq '^HEADLESS_READY .*transport=loopback-tls-authenticated port=[1-9][0-9]*$' "$log";do
        if ! kill -0 "$pid" 2>/dev/null || [ "$attempts" -ge 120 ];then cat "$log";exit 1;fi
        attempts=$((attempts+1));sleep .05
    done
    port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
}
stop(){
    status=0;kill -TERM "$pid";wait "$pid" || status=$?;pid=
    cat "$1";test "$status" -eq 0
    grep -q '^HEADLESS_STOPPED .*dropped_ns=0' "$1"
    grep -Eq '^LOCAL_RPC connected=6 accepted=6 rejected=1 malformed=0 limited=0 reply_failures=0$' "$1"
}
launch "$root/first.log" --save-on-stop "$root/first.save"
"$client" "$root/world" "$port" "$ca" "$root/credentials"
stop "$root/first.log"
grep -Eq '^LOCAL_AUTH accepted=6 denied=11 timeout=2$' "$root/first.log"
# Credentials/digests/principal names are not portable simulation state.
# Compare bytes in private temporary files directly, never echo them.
"$python" - "$root/first.save" "$root/credentials" <<'PY'
import pathlib,sys
data=pathlib.Path(sys.argv[1]).read_bytes()
root=pathlib.Path(sys.argv[2])
for line in (root/'roster').read_text().splitlines()[1:]:
    principal,seat,digest=line.split('\t')
    if principal.encode() in data or digest.encode() in data or bytes.fromhex(digest) in data:
        raise SystemExit("Unexpected fixture credential in checkpoint")
for i in range(4):
    ticket=(root/f'ticket{i}').read_text().strip()
    if ticket.encode() in data or bytes.fromhex(ticket) in data:
        raise SystemExit("Unexpected fixture credential in checkpoint")
print("Operator checkpoint contains no fixture principals, tickets or digests PASS")
PY
launch "$root/second.log" --load-save "$root/first.save"
"$client" "$root/world" "$port" "$ca" "$root/credentials" "$root/first.save"
stop "$root/second.log"
grep -Eq '^LOCAL_AUTH accepted=6 denied=2 timeout=0$' "$root/second.log"
