#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;jointed=$4;typed=$5;stains=$6;native=$7
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-stain-combat.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
mkdir "$root/typed_anatomy"
mod="$root/typed_anatomy"
cp "$typed/catalog.lua" "$mod/catalog.lua"
cp "$jointed/anatomy.schema" "$mod/anatomy.schema"
cat "$jointed/scenario.lua" "$typed/scenario.lua" >"$mod/scenario.lua"
cat "$jointed/match.lua" "$typed/match.lua" "$stains/match.lua" >"$mod/match.lua"
printf '%s\n' session_catalog.lua veinbash.lua match.lua economy.lua environment.lua >"$root/authority.manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/authority.manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
# Test-only deterministic real WeatherConfig: clear for 10 s, then one
# selectable rain profile. Ordinary native environment transitions remain.
sed -e 's/transition_seconds=12/transition_seconds=1/' \
 -e 's/weather("Clear",42,180,300/weather("Clear",0,10,10/' \
 -e 's/weather("Overcast",25,/weather("Overcast",0,/' \
 -e 's/weather("Rain",20,80,150,.82,.62/weather("Rain",1,30,30,.82,1/' \
 -e 's/weather("Storm",7,/weather("Storm",0,/' \
 -e 's/weather("Mist",6,/weather("Mist",0,/' \
 "$assets/environment.lua" >"$root/stage/environment.lua"
dir="$root/stage/mods/typed_anatomy";cp "$dir/match.lua" "$root/match.lua"
"$native" "$root/stage" "$root/blocked.save" joint
sed 's/{key="blunt",vitality=.25,tissue=1,joint=0}/{key="blunt",vitality=.25,tissue=1,joint=0,release_tissue=1}/' "$root/match.lua" >"$dir/match.lua"
"$native" "$root/stage" "$root/blocked.save" tissue
sed 's/part.fluid={key="fixture_fluid",ul_per_tissue=16,cut_ul=40}/part.fluid=nil/' "$root/match.lua" >"$dir/match.lua"
"$native" "$root/stage" "$root/blocked.save" no-fluid
sed 's/part.fluid={key="fixture_fluid"/part.fluid={key="unknown_fluid"/' "$root/match.lua" >"$dir/match.lua"
"$native" "$root/stage" "$root/blocked.save" reject
