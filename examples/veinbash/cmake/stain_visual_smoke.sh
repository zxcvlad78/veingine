#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;jointed=$5;typed=$6;stains=$7;native=$8;client=$9;shift 9;out=$1
mkdir -p "$out"
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-stain-visual.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
mkdir "$root/typed_anatomy" "$root/saves"
mod="$root/typed_anatomy"
cat "$typed/catalog.lua" >"$mod/catalog.lua"
printf '%s\n' 'data.mods[#data.mods].overrides.visuals="mods/typed_anatomy/visuals.lua"' >>"$mod/catalog.lua"
cp "$jointed/anatomy.schema" "$mod/anatomy.schema"
cat "$jointed/scenario.lua" "$typed/scenario.lua" >"$mod/scenario.lua"
cat "$jointed/match.lua" "$typed/match.lua" "$stains/match.lua" "$stains/visual_observer.lua" >"$mod/match.lua"
cp "$stains/visuals.lua" "$stains/assets.manifest" "$mod/"
cp -R "$stains/assets" "$mod/assets"
"$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
sed -e 's/transition_seconds=12/transition_seconds=1/' \
 -e 's/weather("Clear",42,180,300/weather("Clear",0,10,10/' \
 -e 's/weather("Overcast",25,/weather("Overcast",0,/' \
 -e 's/weather("Rain",20,80,150,.82,.62/weather("Rain",1,30,30,.82,1/' \
 -e 's/weather("Storm",7,/weather("Storm",0,/' \
 -e 's/weather("Mist",6,/weather("Mist",0,/' \
 "$assets/environment.lua" >"$root/stage/environment.lua"
"$native" "$root/stage" "$root/rain.save" joint "$root/saves/smoke.vbsave" >"$out/native.log" 2>&1 || { cat "$out/native.log";exit 1; }
"$client" --assets "$root/stage" --save-dir "$root/saves" --menu-smoke-load --menu-stain-capture "$out/stain" >"$out/client.log" 2>&1 || { cat "$out/client.log";exit 1; }
grep -q 'Actual stain rendering:.*three actual terrain frames PASS' "$out/client.log"
for stage in wet dry washed;do test -s "$out/stain-$stage.bmp";done
cat "$out/native.log" "$out/client.log"
