#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;mod=$4;native=$5;server=$6
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-mobility.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
printf '%s\n' session_catalog.lua veinbash.lua match.lua economy.lua environment.lua >"$root/authority.manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/authority.manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$native" "$root/stage" "$root/mobility.save"
if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod mobility_fixture --loopback-port 0 --seat covenant --ticks 1 >"$root/unsupported.log" 2>&1;then cat "$root/unsupported.log";exit 1;fi
grep -q '^Locomotion profiles require a newer effective-speed network protocol$' "$root/unsupported.log"
! grep -q '^HEADLESS_READY' "$root/unsupported.log"
dir="$root/stage/mods/mobility_fixture";cp "$dir/match.lua" "$root/match.lua"
reject(){
 if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod mobility_fixture --ticks 1 >"$root/reject.log" 2>&1;then cat "$root/reject.log";exit 1;fi
 ! grep -q '^HEADLESS_READY' "$root/reject.log"
}
sed 's/{load=.8,speed=0}/{load=.2,speed=0}/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/{load=1,speed=0}/{load=1,speed=1}/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/locomotion_budget_kib=128/locomotion_budget_kib=1/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/id="gait",load_curve/id="wrong",load_curve/' "$root/match.lua" >"$dir/match.lua";reject
printf '%s\n' 'Malformed burden curve, budget and unresolved profile rejected before READY PASS'
