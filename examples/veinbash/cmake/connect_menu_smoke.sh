#!/bin/sh
set -eu
server=$1;client=$2;assets=$3;out=$4;mode=${5:-success}
mkdir -p "$out"
log="$out/server.log"
pid=
cleanup(){ if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi; }
trap cleanup EXIT INT TERM
map=reach_of_the_fallen; flag=--menu-smoke-connect-port;transport=loopback-unauthenticated
address=localhost;bind=127.0.0.1
if [ "$mode" = address ] || [ "$mode" = auth-address ]; then address=127.0.0.2;bind=$address;fi
if [ "$mode" = refusal ]; then map=reach_of_the_fallen_procedural;flag=--menu-smoke-connect-refusal-port;fi
tls_ca= tls_host= principal= ticket=
if [ "$mode" = tls ] || [ "$mode" = tls-refusal ] || [ "$mode" = auth ] || [ "$mode" = auth-refusal ] || [ "$mode" = auth-address ]; then
    [ "$#" -eq 11 ]
    tls_ca=$6;tls_host=localhost;cert=$8;key=$9
    transport=loopback-tls-unauthenticated
    if [ "$mode" = tls-refusal ]; then flag=--menu-smoke-connect-refusal-port;tls_host=wrong.invalid;fi
    if [ "$mode" = auth ] || [ "$mode" = auth-refusal ] || [ "$mode" = auth-address ]; then
        transport=loopback-tls-authenticated;principal=test-principal-menu
        umask 077
        . "$(dirname "$0")/../server/cmake/admission_fixture.sh"
        admission_fixture_init "$(dirname "$tls_ca")/menu-credentials"
        admission_fixture_ticket ticket "$principal" covenant
        admission_fixture_ticket wrong
        ticket="$credential_root/ticket"
        if [ "$mode" = auth-refusal ]; then flag=--menu-smoke-connect-refusal-port;ticket="$credential_root/wrong";fi
        set -- --tls-cert "$cert" --tls-key "$key" --admission-file "$roster" --admission-pending 1
    else set -- --tls-cert "$cert" --tls-key "$key" --seat covenant;fi
else
    set -- --seat covenant
fi
if [ "$mode" = address ] || [ "$mode" = auth-address ]; then set -- --port 0 --bind-address "$bind" "$@";else set -- --loopback-port 0 "$@";fi
"$server" --assets "$assets" --catalog session_catalog.lua --map "$map" "$@" >"$log" 2>&1 &
pid=$!
attempt=0
while ! grep -Eq "^HEADLESS_READY .*transport=$transport port=[1-9][0-9]*$" "$log"; do
    if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 100 ]; then cat "$log"; exit 1;fi
    attempt=$((attempt+1));sleep .05
done
port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
status=0
if [ -n "$tls_ca" ]; then set -- --tls-ca "$tls_ca" --tls-host "$tls_host";else set --;fi
if [ -n "$principal" ]; then set -- "$@" --principal "$principal" --ticket-file "$ticket";fi
if [ "$mode" = address ] || [ "$mode" = auth-address ]; then set -- --menu-smoke-connect-address "$address" "$@";fi
"$client" --assets "$assets" "$flag" "$port" --capture "$out/menu.bmp" --menu-world-capture "$out/remote.bmp" "$@" >"$out/client.log" 2>&1 || status=$?
kill -TERM "$pid";wait "$pid" || status=$?;pid=
cat "$log" "$out/client.log"
[ "$status" -eq 0 ] && [ -s "$out/menu.bmp" ] && [ -s "$out/remote.bmp" ] || exit 1
if [ "$mode" = auth-refusal ]; then
    grep -q 'Seat authentication denied' "$out/client.log" &&
    grep -q "Connect refusal: actual remote failure returned to retained menu without local simulation PASS" "$out/client.log" &&
    grep -Eq "^LOCAL_RPC connected=0 accepted=0 rejected=0 malformed=0 limited=0 reply_failures=0$" "$log" &&
    grep -q '^LOCAL_AUTH accepted=0 denied=1 timeout=0$' "$log" &&
    ! grep -Eq "^Veinbash frame cap:|^REMOTE_READY|^REMOTE_MOVED" "$out/client.log"
    exit $?
fi
if [ "$mode" = tls-refusal ]; then
    grep -q 'TLS server certificate verification failed' "$out/client.log" &&
    grep -q "Connect refusal: actual remote failure returned to retained menu without local simulation PASS" "$out/client.log" &&
    grep -Eq "^LOCAL_RPC connected=0 accepted=0 rejected=0 malformed=0 limited=0 reply_failures=0$" "$log" &&
    ! grep -Eq "^Veinbash frame cap:|^REMOTE_READY|^REMOTE_MOVED" "$out/client.log"
    exit $?
fi
if [ "$mode" = refusal ]; then
    grep -q "Remote fault state=5 reason=2" "$out/client.log" &&
    grep -q "Connect refusal: actual remote failure returned to retained menu without local simulation PASS" "$out/client.log" &&
    grep -Eq "^LOCAL_RPC connected=1 accepted=0 rejected=0 malformed=0 limited=0 reply_failures=0$" "$log" &&
    ! grep -Eq "^Veinbash frame cap:|^REMOTE_READY|^REMOTE_MOVED" "$out/client.log"
    exit $?
fi
grep -Fxq "Connect menu: actual ECS text fields, invalid remote address rejected, valid $address port selected PASS" "$out/client.log" &&
grep -Eq '^REMOTE_MOVED seat=covenant actor=[1-9][0-9]* tick=[1-9][0-9]* ordinal=[1-9][0-9]* submitted=[1-9][0-9]* drawcalls=[1-9][0-9]*$' "$out/client.log" &&
grep -Eq '^REMOTE_HUD seat=covenant keyboard_move=1 ecs_click_stop=1 selected=[1-9][0-9]* actions=[1-9][0-9]*$' "$out/client.log" &&
grep -Eq '^LOCAL_RPC connected=1 accepted=[1-9][0-9]* rejected=[0-9]+ malformed=0 limited=[0-9]+ reply_failures=0$' "$log" &&
! grep -q '^Veinbash frame cap:' "$out/client.log" &&
{ { [ "$mode" != auth ] && [ "$mode" != auth-address ]; } || grep -q '^LOCAL_AUTH accepted=1 denied=0 timeout=0$' "$log"; }
