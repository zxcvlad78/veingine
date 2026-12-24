#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;mod=$4;native=$5;server=$6
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-joints.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
printf '%s\n' session_catalog.lua veinbash.lua match.lua economy.lua environment.lua >"$root/authority.manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/authority.manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$native" "$root/stage" "$root/joints.save"
dir="$root/stage/mods/jointed_anatomy";cp "$dir/match.lua" "$root/match.lua"
reject(){
 if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod jointed_anatomy --ticks 1 >"$root/reject.log" 2>&1;then cat "$root/reject.log";exit 1;fi
 ! grep -q '^HEADLESS_READY' "$root/reject.log"
}
sed 's/parent="torso",capacity=10/parent="head",capacity=10/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/parent="torso",capacity=10/parent="absent",capacity=10/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/field="head_joint"/field="head"/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/field="head_joint"/field="unknown_joint"/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/version=2,component="jointed.human"/version=1,component="jointed.human"/' "$root/match.lua" >"$dir/match.lua";reject
printf '%s\n' 'Joint hierarchy malformed cyclic, unknown, aliased connection and wrong author version reject before READY PASS'
