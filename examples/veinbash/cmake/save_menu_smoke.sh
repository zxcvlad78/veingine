#!/bin/sh
set -eu
client=$1
assets=$2
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-save-smoke.XXXXXX")
trap 'rm -rf -- "$root"' EXIT HUP INT TERM
mkdir "$root/valid" "$root/invalid" "$root/generated"
printf sentinel > "$root/protected.vbsave"
ln -s "$root/protected.vbsave" "$root/valid/evil.vbsave"
"$client" --assets "$assets" --save-dir "$root/valid" --menu-smoke-save
test -s "$root/valid/smoke.vbsave"
test "$(cat "$root/protected.vbsave")" = sentinel
# A symlink pointing outside the save directory is never a selectable save.
cp "$root/valid/smoke.vbsave" "$root/external.vbsave"
ln -s "$root/external.vbsave" "$root/valid/aaa.vbsave"
"$client" --assets "$assets" --save-dir "$root/valid" --menu-smoke-load
cmp "$root/valid/smoke.vbsave" "$root/external.vbsave"
# A bad version/CRC in a test-owned copy must return to the retry menu.
cp "$root/valid/smoke.vbsave" "$root/invalid/smoke.vbsave"
printf '\000' | dd of="$root/invalid/smoke.vbsave" bs=1 seek=0 count=1 conv=notrunc 2>/dev/null
"$client" --assets "$assets" --save-dir "$root/invalid" --menu-smoke-load-invalid

# Actual generated V4 climate+terrain session; wrong seed is rejected and
# exact selected profile resumes the same authoritative tick and live order.
"$client" --assets "$assets" --save-dir "$root/generated" --map-generation 4 --map-seed 42 --menu-smoke-save
"$client" --assets "$assets" --save-dir "$root/generated" --map-generation 4 --map-seed 43 --menu-smoke-load-invalid
"$client" --assets "$assets" --save-dir "$root/generated" --map-generation 4 --map-seed 42 --menu-smoke-load
