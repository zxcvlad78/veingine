#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;jointed=$4;typed=$5;native=$6;server=$7
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-typed.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
mkdir "$root/typed_anatomy"
mod="$root/typed_anatomy"
cp "$typed/catalog.lua" "$mod/catalog.lua"
cp "$jointed/anatomy.schema" "$mod/anatomy.schema"
cat "$jointed/scenario.lua" "$typed/scenario.lua" >"$mod/scenario.lua"
cat "$jointed/match.lua" "$typed/match.lua" >"$mod/match.lua"
printf '%s\n' session_catalog.lua veinbash.lua match.lua economy.lua environment.lua >"$root/authority.manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/authority.manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$native" "$root/stage" "$root/typed.save"
dir="$root/stage/mods/typed_anatomy"
cp "$dir/scenario.lua" "$root/scenario.lua"
cp "$dir/match.lua" "$root/match.lua"
reject(){
 if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod typed_anatomy --ticks 1 >"$root/reject.log" 2>&1;then cat "$root/reject.log";exit 1;fi
 ! grep -q '^HEADLESS_READY' "$root/reject.log"
}
sed 's/key="claw_cut"}/key="missing_profile"}/' "$root/scenario.lua" >"$dir/scenario.lua";reject
sed 's/p.components.attack_damage_profile={key="claw_cut"}/p.components.attack_damage_profile={key="claw_cut"};p.components.attack.period_ns=1;p.components.attack.impact_ns=1/' "$root/scenario.lua" >"$dir/scenario.lua";reject
sed 's/if p.id=="roadwarden" then p.components.attack_damage_profile/if p.id=="timber" then p.components.attack_damage_profile/' "$root/scenario.lua" >"$dir/scenario.lua";reject
cp "$root/scenario.lua" "$dir/scenario.lua"
sed 's/share=1000000/share=999999/' "$root/match.lua" >"$dir/match.lua";reject
sed '/^data.damage={/,/^}/d' "$root/match.lua" >"$dir/match.lua";reject
printf '%s\n' 'Typed damage unknown profile, invalid actor, sub-step cadence, missing catalog and incomplete shares reject before READY PASS'
