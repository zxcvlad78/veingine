#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;mod=$5;client=$6;capture=$7
mode=${8:-legacy}
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-inventory-popup.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
"$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
key=$(basename "$mod")
set -- --assets "$root/stage" --scenario "mods/$key/scenario.lua" --match "mods/$key/match.lua" --economy "mods/$key/economy.lua" --view "mods/$key/client.lua" --capture "$capture"
case "$mode" in
 legacy) "$client" "$@" --inventory-smoke; test -s "$capture-drag.bmp";;
 grid) "$client" "$@" --visuals "mods/$key/visuals.lua" --inventory-grid-smoke; test -s "$capture-small.bmp";;
 *) exit 2;;
esac
test -s "$capture"
