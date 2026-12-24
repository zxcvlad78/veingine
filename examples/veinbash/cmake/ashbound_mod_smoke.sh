#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;mod=$5;native=$6;tool=$7;client=$8;out=$9
mkdir -p "$out"
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-ashbound.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
build(){ "$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$mod" "-Doutput=$1" -P "$builder"; }
build "$root/stage"
build "$root/rebuild"
diff -r "$root/stage" "$root/rebuild"
if build "$root/stage" >"$out/no-clobber.log" 2>&1; then exit 1;fi
printf '../outside.lua\nsession_catalog.lua\n' >"$root/escaped.manifest"
if "$cmake" "-Dassets=$assets" "-Dmanifest=$root/escaped.manifest" "-Dmod=$mod" "-Doutput=$root/rejected" -P "$builder" >"$out/escape.log" 2>&1; then exit 1;fi
test ! -e "$root/rejected"
"$native" "$root/stage" "$root/ashbound.save" >"$out/economy.log" 2>&1 || { cat "$out/economy.log";exit 1; }
grep -q 'actual finite harvest, cord production, recruitment with schema require, exact save/reload PASS' "$out/economy.log"
"$tool" pack "$root/stage" "$root/stage/runtime-assets.manifest" "$root/ashbound.vngpck"
"$tool" verify "$root/ashbound.vngpck"
"$client" --asset-pack "$root/ashbound.vngpck" --menu-smoke-session --capture "$out/menu.bmp" --menu-world-capture "$out/world.bmp" >"$out/menu.log" 2>&1 || { cat "$out/menu.log";exit 1; }
grep -q '1 resolved mods).*scenario=mods/ashbound/scenario.lua' "$out/menu.log"
grep -q 'actual ECS Start created and rendered match PASS' "$out/menu.log"
cat "$out/economy.log" "$out/menu.log"
