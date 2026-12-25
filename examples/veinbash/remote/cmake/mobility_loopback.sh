#!/bin/sh
set -eu
cmake=$1;builder=$2;source=$3;assets=$4;server=$5;client=$6;work=$7;out=$8
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-mobility-graphical.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
# Test-only manifest from the exact authored asset tree. No local or product
# files are modified. Existing author-role composer validates all paths.
(cd "$assets";find . -type f -print | sed 's@^./@@' | LC_ALL=C sort) >"$root/manifest"
"$cmake" "-Dassets=$assets" "-Dmanifest=$root/manifest" "-Dmod=$source" "-Doutput=$root/stage" -P "$builder"
sh "$work" "$server" "$client" "$root/stage" "$out" mobility_graphical --mobility-work-smoke
