#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;jointed=$5;visual=$6;native=$7;tool=$8;client=$9;shift 9;out=$1
mkdir -p "$out"
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-joint-visual.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
mkdir "$root/jointed_visual"
mod="$root/jointed_visual"
cp "$jointed/scenario.lua" "$jointed/anatomy.schema" "$mod/"
cat "$jointed/match.lua" "$visual/match.lua" >"$mod/match.lua"
cp "$visual/catalog.lua" "$visual/client.lua" "$visual/visuals.lua" "$visual/assets.manifest" "$mod/"
cp -R "$visual/assets" "$mod/assets"
"$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$native" "$root/stage" "$root/joints.save" jointed_visual >"$out/native.log" 2>&1 || { cat "$out/native.log";exit 1; }
grep -q 'Hierarchy: independent tissue/joint' "$out/native.log"
"$tool" pack "$root/stage" "$root/stage/runtime-assets.manifest" "$root/visual.vngpck"
"$tool" verify "$root/visual.vngpck"
"$client" --asset-pack "$root/visual.vngpck" --menu-smoke-session --menu-equipment-capture "$out/joint" >"$out/actual.log" 2>&1 || { cat "$out/actual.log";exit 1; }
grep -q 'Jointed actual body: both rigs, intact/hand/forearm/arm/foot/shin/thigh, actual unequipped stock retained PASS' "$out/actual.log"
for rig in roadwarden salvager; do
 for stage in intact hand forearm upper_arm foot shin thigh; do test -s "$out/joint-$rig-$stage.bmp";done
done
mkdir "$root/saves";cp "$root/joints.save" "$root/saves/smoke.vbsave"
"$client" --asset-pack "$root/visual.vngpck" --save-dir "$root/saves" --menu-smoke-load --menu-equipment-capture "$out/joint" >"$out/restored.log" 2>&1 || { cat "$out/restored.log";exit 1; }
grep -q 'Jointed actual body restore: real saved inherited loss and carried wardrobe preserved PASS' "$out/restored.log"
test -s "$out/joint-restored-roadwarden.bmp"
dir="$root/stage/mods/jointed_visual"
cp "$dir/visuals.lua" "$root/parts.lua"
# Baseline actual same fixture/camera without partitioned visual role.
cp "$assets/visuals.lua" "$dir/visuals.lua"
"$client" --assets "$root/stage" --menu-smoke-session --menu-equipment-capture "$out/baseline" >"$out/baseline.log" 2>&1 || { cat "$out/baseline.log";exit 1; }
grep -q 'Jointed intact original body visual baseline PASS' "$out/baseline.log"
for rig in roadwarden salvager; do test -s "$out/baseline-$rig-intact.bmp";done
# Explicitly refuse V2 body-state-driven garment sections before render.
sed 's/field=field,present=part.mesh/field=field,present=part.mesh,slot="torso",resource=fit.rig.."_torso"/' "$root/parts.lua" >"$dir/visuals.lua"
if "$client" --assets "$root/stage" --menu-smoke-session --menu-equipment-capture "$out/rejected" >"$out/garment-rejected.log" 2>&1;then cat "$out/garment-rejected.log";exit 1;fi
grep -F 'Jointed anatomy wearable requires independent item section state:' "$out/garment-rejected.log"
cat "$out/actual.log" "$out/restored.log" "$out/baseline.log"
