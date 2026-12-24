#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;jointed=$4;typed=$5;armor=$6;native=$7;server=$8
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-armor.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
mkdir "$root/armor_anatomy";mod="$root/armor_anatomy"
cp "$armor/catalog.lua" "$armor/economy.lua" "$jointed/anatomy.schema" "$mod/"
cat "$jointed/scenario.lua" "$typed/scenario.lua" "$armor/scenario.lua" >"$mod/scenario.lua"
cat "$jointed/match.lua" "$typed/match.lua" "$armor/match.lua" >"$mod/match.lua"
printf '%s\n' session_catalog.lua veinbash.lua match.lua economy.lua environment.lua >"$root/authority.manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/authority.manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$native" "$root/stage" "$root/armor.save"
if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod armor_anatomy --loopback-port 0 --seat covenant --ticks 1 >"$root/unsupported.log" 2>&1;then cat "$root/unsupported.log";exit 1;fi
grep -q '^Armor profiles require a newer exact-item condition network protocol$' "$root/unsupported.log"
! grep -q '^HEADLESS_READY' "$root/unsupported.log"
dir="$root/stage/mods/armor_anatomy"
cp "$dir/scenario.lua" "$root/scenario.lua";cp "$dir/match.lua" "$root/match.lua"
reject(){
 if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod armor_anatomy --ticks 1 >"$root/reject.log" 2>&1;then cat "$root/reject.log";exit 1;fi
 ! grep -Eqi 'HEADLESS_READY|AddressSanitizer|UndefinedBehaviorSanitizer|runtime error:|Segmentation fault|Aborted' "$root/reject.log"
 grep -Eq 'Headless (MatchRuntime|asset decode failed)' "$root/reject.log"
}
sed 's/anchor="torso",layer=0/anchor="right_hand",layer=0/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/layer=1/layer=0/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/field="right_hand",coverage=1/field="missing_joint",coverage=1/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/type="sever",attenuation=.5,wear=1/type="missing_type",attenuation=.5,wear=1/' "$root/match.lua" >"$dir/match.lua";reject
sed 's/attenuation=.5,wear=1/attenuation=.5,wear=0/' "$root/match.lua" >"$dir/match.lua";reject
cp "$root/match.lua" "$dir/match.lua"
sed 's/p.components.armor_profile={key="outer_coat"}/p.components.armor_profile={key="missing_profile"}/' "$root/scenario.lua" >"$dir/scenario.lua";reject
sed 's/p.components.instance_item={};p.components.durability={current=2,maximum=2};p.components.armor_profile=/p.components.armor_profile=/' "$root/scenario.lua" >"$dir/scenario.lua";reject
printf '%s\n' 'Armor malformed anchor/overlap/coverage/type/wear/profile/commodity reject before READY PASS'
