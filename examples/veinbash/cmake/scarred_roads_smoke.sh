#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;mod=$5;native=$6;server=$7;tool=$8;client=$9;shift 9;out=$1
mkdir -p "$out"
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-scarred.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
stage(){
    "$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$1" "-Doutput=$2" -P "$builder"
}
stage "$mod" "$root/stage"
stage "$mod" "$root/duplicate-stage"
diff -qr "$root/stage" "$root/duplicate-stage"
# Explicit payload only, byte identical, no Blender source packed.
while IFS= read -r entry; do
    cmp "$mod/assets/$entry" "$root/stage/mods/scarred_roads/assets/$entry"
    grep -Fxq "mods/scarred_roads/assets/$entry" "$root/stage/runtime-assets.manifest"
done < "$mod/assets.manifest"
test ! -e "$root/stage/mods/scarred_roads/art"
mkdir "$root/invalid"
cp -R "$mod" "$root/invalid/scarred_roads"
invalid="$root/invalid/scarred_roads"
reject_manifest(){
    if stage "$invalid" "$root/bad-stage" >"$out/$1.log" 2>&1; then
        cat "$out/$1.log";exit 1
    fi
    test ! -e "$root/bad-stage"
}
printf '../catalog.lua\n' >"$invalid/assets.manifest";reject_manifest asset-traversal
printf 'missing.tex\n' >"$invalid/assets.manifest";reject_manifest asset-missing
entry=$(head -n1 "$mod/assets.manifest")
printf '%s\n%s\n' "$entry" "$entry" >"$invalid/assets.manifest";reject_manifest asset-duplicate
printf '%s;%s\n' "$entry" "$entry" >"$invalid/assets.manifest";reject_manifest asset-semicolon
ln -s "$mod/assets/models" "$invalid/assets/linked"
printf 'linked/%s\n' "${entry#models/}" >"$invalid/assets.manifest";reject_manifest asset-symlink-parent
ln -s "$mod/assets/$entry" "$invalid/assets/link.skmesh"
printf 'link.skmesh\n' >"$invalid/assets.manifest";reject_manifest asset-symlink
mkfifo "$invalid/assets/special.tex"
printf 'special.tex\n' >"$invalid/assets.manifest";reject_manifest asset-special
rm "$invalid/assets.manifest"
ln -s "$mod/assets.manifest" "$invalid/assets.manifest";reject_manifest manifest-symlink
if stage "$mod" "$root/stage" >"$out/existing-stage.log" 2>&1; then exit 1;fi
if "$cmake" "-Dassets=$root/stage" "-Dmanifest=$root/stage/runtime-assets.manifest" "-Dmod=$mod" "-Doutput=$root/collision" -P "$builder" >"$out/asset-collision.log" 2>&1; then exit 1;fi
test ! -e "$root/collision"
"$native" "$root/stage" "$root/scarred.save" "$root/corrupt.save" >"$out/native.log" 2>&1 || { cat "$out/native.log";exit 1; }
grep -q 'valid-CRC corrupt restore rejection, exact MatchSave reload PASS' "$out/native.log"
grep -q 'effective combat support, removal and exact saved reservation PASS' "$out/native.log"
grep -q 'valid-CRC stale reservation rejected, exact saved missing region and replacement PASS' "$out/native.log"
grep -q 'Scarred multi-region boundary: both human rigs, actual regional impact and finite left replacement, boot ownership, exact MatchSave reload PASS' "$out/native.log"
dir="$root/stage/mods/scarred_roads"
cp "$dir/match.lua" "$root/match.lua"
cp "$dir/anatomy.schema" "$root/anatomy.schema"
reject(){
    if "$server" --assets "$root/stage" --catalog session_catalog.lua --map reach_of_the_fallen --mod scarred_roads --ticks 1 >"$out/$1.log" 2>&1; then
        cat "$out/$1.log";exit 1
    fi
    ! grep -q '^HEADLESS_READY' "$out/$1.log"
}
sed 's/field="tail"/field="missing_region"/' "$root/match.lua" >"$dir/match.lua"
reject missing-region
sed 's/field="tail"/field="left_hindleg"/' "$root/match.lua" >"$dir/match.lua"
reject duplicate-region
sed 's/capacity=14/capacity=0/' "$root/match.lua" >"$dir/match.lua"
reject invalid-capacity
sed 's/slot="left_arm_support"/slot="head"/' "$root/match.lua" >"$dir/match.lua"
reject incompatible-support-slot
sed 's/resource="ashwood_left_armature"/resource="absent_armature"/' "$root/match.lua" >"$dir/match.lua"
reject missing-support-resource
sed 's/slot="right_arm_support",resource="ashwood_right_armature"/slot="left_arm_support",resource="ashwood_left_armature"/' "$root/match.lua" >"$dir/match.lua"
reject duplicate-support-reservation
sed 's/floor=.85/floor=1.1/' "$root/match.lua" >"$dir/match.lua"
reject invalid-support-floor
sed 's/attack_weight=3,loss=/attack_weight=0,loss=/' "$root/match.lua" >"$dir/match.lua"
reject ineffective-support
sed 's/loss={threshold=.15,slots={"held"}},//' "$root/match.lua" >"$dir/match.lua"
reject replacement-without-loss
sed 's/threshold=.15/threshold=1/' "$root/match.lua" >"$dir/match.lua"
reject invalid-loss-threshold
sed 's/left_arm",capacity=12,hit_weight=2,attack_weight=3,loss={threshold=.15,slots={}}/left_arm",capacity=12,hit_weight=2,attack_weight=3,loss={threshold=.15,slots={"held"}}/' "$root/match.lua" >"$dir/match.lua"
reject ambiguous-dependent-slot
sed 's/resource="ashwood_right_prosthesis"/resource="absent_prosthesis"/' "$root/match.lua" >"$dir/match.lua"
reject missing-replacement-resource
sed 's/floor=.70/floor=1.1/' "$root/match.lua" >"$dir/match.lua"
reject invalid-replacement-floor
cp "$root/match.lua" "$dir/match.lua"
sed 's/field.*tail.*Tail.*f32.*1$/field\ttail\tTail\tf32\t2/' "$root/anatomy.schema" >"$dir/anatomy.schema"
reject invalid-default
sed 's/field.*tail.*Tail.*f32.*1$/field\ttail\tTail\tu32\t1/' "$root/anatomy.schema" >"$dir/anatomy.schema"
reject wrong-field-type
sed 's/field.*right_arm.*Right arm.*f32.*1$/field	right_arm	Right arm	f32	0.1/' "$root/anatomy.schema" >"$dir/anatomy.schema"
reject noncanonical-lost-default
cp "$root/anatomy.schema" "$dir/anatomy.schema"
"$tool" pack "$root/stage" "$root/stage/runtime-assets.manifest" "$root/scarred.vngpck"
"$tool" verify "$root/scarred.vngpck"
"$client" --asset-pack "$root/scarred.vngpck" --menu-smoke-session --capture "$out/menu.bmp" --menu-world-capture "$out/world.bmp" >"$out/menu.log" 2>&1 || { cat "$out/menu.log";exit 1; }
grep -q '1 resolved mods).*scenario=mods/scarred_roads/scenario.lua' "$out/menu.log"
grep -q 'actual ECS Start created and rendered match PASS' "$out/menu.log"
"$client" --asset-pack "$root/scarred.vngpck" --menu-smoke-session --menu-equipment-capture "$out/brace" >"$out/equipment.log" 2>&1 || { cat "$out/equipment.log";exit 1; }
grep -q 'actual lost distal body+sleeve removed, stump/replacement exclusive, no structural churn when unchanged PASS' "$out/equipment.log"
for phase in before equipped removed before-loss lost stump-before replacement stump-after replacement-again; do test -s "$out/brace-$phase.bmp";done
# Independently captured native authority save, restored through actual
# retained SDL menu with the exact selected mod and reconstructed sections.
mkdir "$root/saves"
cp "$root/scarred.save.support.replacement" "$root/saves/smoke.vbsave"
"$client" --asset-pack "$root/scarred.vngpck" --save-dir "$root/saves" --menu-smoke-load --menu-equipment-capture "$out/brace" >"$out/restored.log" 2>&1 || { cat "$out/restored.log";exit 1; }
grep -q 'missing distal region + exact equipped replacement reconstructed at launch, detach/reinstall sparse visual PASS' "$out/restored.log"
for phase in restored restored-stump restored-replacement; do test -s "$out/brace-$phase.bmp";done
cp "$root/scarred.save.regions" "$root/saves/smoke.vbsave"
"$client" --asset-pack "$root/scarred.vngpck" --save-dir "$root/saves" --menu-smoke-load --menu-equipment-capture "$out/brace" >"$out/multi.log" 2>&1 || { cat "$out/multi.log";exit 1; }
grep -q 'Scarred restored multi-region: both actual human rigs, simultaneous missing regions, section-only boot reservation/no dummy mesh, left replacement exclusive PASS' "$out/multi.log"
for phase in multi-roadwarden multi-roadwarden-stump multi-roadwarden-replacement multi-salvager; do test -s "$out/brace-$phase.bmp";done
# Same joint count is not enough: select a real incompatible native mesh
# from the other authored rig while keeping the original binding/material.
cp "$dir/visuals.lua" "$root/correct-visuals.lua"
sed 's/resource="ashwood_"\.\.side\.\."_armature",mesh=mesh}/resource="ashwood_"..side.."_armature",mesh=fit.rig=="roadwarden" and "mods\/scarred_roads\/assets\/models\/salvager_ashwood_"..side.."_armature.skmesh" or mesh}/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
if cmp -s "$root/correct-visuals.lua" "$dir/visuals.lua"; then exit 1;fi
if "$client" --assets "$root/stage" --menu-smoke-session >"$out/rig-mismatch.log" 2>&1; then
    cat "$out/rig-mismatch.log";exit 1
fi
! grep -q 'actual ECS Start created and rendered match PASS' "$out/rig-mismatch.log"
grep -F 'Wearable rig mismatch: mods/scarred_roads/assets/models/salvager_ashwood_left_armature.skmesh' "$out/rig-mismatch.log"
cp "$root/correct-visuals.lua" "$dir/visuals.lua"
reject_visual(){
    if "$client" --assets "$root/stage" --menu-smoke-session >"$out/$1.log" 2>&1; then
        cat "$out/$1.log";exit 1
    fi
    ! grep -q 'actual ECS Start created and rendered match PASS' "$out/$1.log"
}
sed 's/field=arm,present=body\[arm\]/field=side=="right" and "absent_region" or arm,present=body[arm]/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual section-unknown-region
grep -F 'Unbound anatomy region or incompatible replacement:' "$out/section-unknown-region.log"
sed 's/cover_resource=item/cover_resource=side=="right" and "ashwood_right_armature" or item/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual section-wrong-cover
grep -F 'Unbound anatomy region or incompatible replacement:' "$out/section-wrong-cover.log"
sed 's/present=body\[arm\],missing=stump/present=fit.rig=="roadwarden" and side=="right" and "mods\/scarred_roads\/assets\/models\/salvager_rigged_right_forearm.skmesh" or body[arm],missing=stump/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual section-rig-mismatch
grep -F 'Region section rig mismatch: mods/scarred_roads/assets/models/salvager_rigged_right_forearm.skmesh' "$out/section-rig-mismatch.log"
cp "$root/correct-visuals.lua" "$dir/visuals.lua"
sed 's/min_pixels=level.min_pixels/min_pixels=level.min_pixels+(i==1 and string.find(stem,"_right_forearm",1,true) and 1 or 0)/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual section-lod-mismatch
grep -F 'region section LOD threshold differs from core' "$out/section-lod-mismatch.log"
sed 's/section(arm,sleeves\[arm\],torso.slot,torso.resource)/&; &/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual section-duplicate
grep -F 'duplicate region section' "$out/section-duplicate.log"
sed '/section(leg,footwear\[leg\],boots.slot,boots.resource)/d' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual coreless-empty
grep -F 'section-only wearable has no region section' "$out/coreless-empty.log"
sed 's/min_pixels=level.min_pixels/min_pixels=level.min_pixels+(i==1 and string.find(stem,"_boots_left_lower_leg",1,true) and 1 or 0)/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual coreless-peer-lod
grep -F 'region section LOD threshold differs from core' "$out/coreless-peer-lod.log"
sed 's/cover_slot=support,cover_resource=item/cover_slot=boots.slot,cover_resource=boots.resource/' "$root/correct-visuals.lua" >"$dir/visuals.lua"
reject_visual coreless-cover
grep -F 'Region section has no compatible wearable or visible cover:' "$out/coreless-cover.log"
cp "$root/correct-visuals.lua" "$dir/visuals.lua"
cp "$dir/client.lua" "$root/correct-client.lua"
sed 's/data.presentation.max_entities=12731/data.presentation.max_entities=12730/' "$root/correct-client.lua" >"$dir/client.lua"
if "$client" --assets "$root/stage" --menu-smoke-session --menu-equipment-capture "$out/insufficient" >"$out/section-capacity.log" 2>&1; then
    cat "$out/section-capacity.log";exit 1
fi
grep -F 'Client presentation entity ceiling is insufficient' "$out/section-capacity.log"
cp "$root/correct-client.lua" "$dir/client.lua"
cat "$out/native.log" "$out/menu.log" "$out/equipment.log" "$out/restored.log" "$out/multi.log"
printf '%s\n' 'Scarred Roads: malformed author definitions reject before HEADLESS_READY, packed native SDL/OpenGL menu PASS'
