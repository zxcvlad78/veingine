#!/bin/sh
set -eu
cmake=$1;builder=$2;assets=$3;manifest=$4;mod=$5;client=$6;capture=$7
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-inventory-popup.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
"$cmake" "-Dassets=$assets" "-Dmanifest=$manifest" "-Dmod=$mod" "-Doutput=$root/stage" -P "$builder"
"$client" --assets "$root/stage" --scenario mods/inventory_popup/scenario.lua --match mods/inventory_popup/match.lua --economy mods/inventory_popup/economy.lua --view mods/inventory_popup/client.lua --inventory-smoke --capture "$capture"
test -s "$capture"
test -s "$capture-drag.bmp"
