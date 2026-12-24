#!/bin/sh
set -eu
server=$1
client=$2
assets=$3
fixture=$4
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-server-save.XXXXXX")
pid=
cleanup() {
    if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true; wait "$pid" 2>/dev/null || true; fi
    rm -rf -- "$root"
}
trap cleanup EXIT INT TERM
mkdir "$root/shipped" "$root/fixture"
for f in session_catalog.lua veinbash.lua match.lua economy.lua environment.lua; do cp "$assets/$f" "$root/shipped/$f"; done
for f in session_catalog.lua veinbash.lua match.lua economy.lua; do cp "$fixture/$f" "$root/fixture/$f"; done
cp "$assets/environment.lua" "$root/fixture/environment.lua"
authored() { "$server" --assets "$root/shipped" --catalog session_catalog.lua --map reach_of_the_fallen "$@"; }
authored --ticks 2 --save-on-stop "$root/authored.save" >"$root/authored.log"
grep -q 'HEADLESS_SAVE_WRITTEN tick=2' "$root/authored.log"
authored --load-save "$root/authored.save" --ticks 1 --save-on-stop "$root/authored-next.save" >"$root/authored-next.log"
grep -q 'HEADLESS_READY .* tick=2 transport=disabled' "$root/authored-next.log"
grep -q 'HEADLESS_SAVE_WRITTEN tick=3' "$root/authored-next.log"
cp "$root/authored.save" "$root/authored-copy.save"
if authored --ticks 1 --save-on-stop "$root/authored.save" >"$root/reject.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/reject.log"
cmp "$root/authored-copy.save" "$root/authored.save"
ln -s "$root/authored-copy.save" "$root/linked.save"
if authored --ticks 1 --save-on-stop "$root/linked.save" --replace-save yes >"$root/reject.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/reject.log"
cmp "$root/authored-copy.save" "$root/authored.save"
# Malformed persistence options never create a session.
for option in replace-without-target zero-budget overflow-budget duplicate-limit; do
    case "$option" in
      replace-without-target) set -- --replace-save yes ;;
      zero-budget) set -- --save-on-stop "$root/malformed.save" --save-row-limit 0 ;;
      overflow-budget) set -- --save-on-stop "$root/malformed.save" --save-file-mib 18446744073709551615 ;;
      duplicate-limit) set -- --save-on-stop "$root/malformed.save" --save-scratch-mib 1 --save-scratch-mib 2 ;;
    esac
    code=0; authored --ticks 1 "$@" >"$root/reject.log" 2>&1 || code=$?
    test "$code" -eq 2
    ! grep -q HEADLESS_READY "$root/reject.log"
done
test ! -e "$root/malformed.save"

authored --load-save "$root/authored.save" --ticks 1 --save-on-stop "$root/authored.save" --replace-save yes >"$root/replace.log"
grep -q 'HEADLESS_SAVE_WRITTEN tick=3' "$root/replace.log"
cp "$root/authored.save" "$root/corrupt.save"
size=$(wc -c <"$root/corrupt.save")
printf '\377' | dd of="$root/corrupt.save" bs=1 seek=$((size - 1)) count=1 conv=notrunc 2>/dev/null
if authored --load-save "$root/corrupt.save" --ticks 1 >"$root/reject.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/reject.log"
grep -q HEADLESS_LOAD_REJECTED "$root/reject.log"
# Exact root authority source bytes mismatch, even though a comment has no gameplay effect.
printf '\n-- changed source identity\n' >>"$root/shipped/veinbash.lua"
if authored --load-save "$root/authored.save" --ticks 1 >"$root/reject.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/reject.log"
grep -q HEADLESS_LOAD_REJECTED "$root/reject.log"
# Explicit constrained budget must fail without creating a partial file.
if authored --ticks 1 --save-on-stop "$root/too-small.save" --save-row-limit 1 >"$root/reject.log" 2>&1; then exit 1; fi
test ! -e "$root/too-small.save"
grep -q HEADLESS_SAVE_FAILED "$root/reject.log"
generated(){ "$server" --assets "$root/shipped" --catalog session_catalog.lua --map reach_of_the_fallen_shoregroves "$@"; }
generated --map-seed 42 --ticks 2 --save-on-stop "$root/seed42.save" >"$root/seed42.log"
grep -q 'HEADLESS_READY .* generation=4 seed=42 .* tick=0 ' "$root/seed42.log"
if generated --map-seed 43 --load-save "$root/seed42.save" --ticks 1 >"$root/reject.log" 2>&1; then exit 1; fi
! grep -q HEADLESS_READY "$root/reject.log"
grep -q HEADLESS_LOAD_REJECTED "$root/reject.log"
generated --map-seed 42 --load-save "$root/seed42.save" --ticks 3 --save-on-stop "$root/seed42-next.save" >"$root/seed42-next.log"
grep -q 'HEADLESS_READY .* generation=4 seed=42 .* tick=2 ' "$root/seed42-next.log"
grep -q 'HEADLESS_SAVE_WRITTEN tick=5' "$root/seed42-next.log"
printf "Dedicated shipped checkpoint bytes=%s, V4 seed42 bytes=%s\n" "$(wc -c <"$root/authored.save")" "$(wc -c <"$root/seed42.save")"
echo "Dedicated shipped operator finite ticks, exact V4 seed, explicit replacement, source and CRC rejection PASS"
launch(){
    log=$1; shift
    "$server" --assets "$root/fixture" --catalog session_catalog.lua --map persistence_fixture --loopback-port 0 --seat blue "$@" >"$log" 2>&1 &
    pid=$!
    attempts=0
    while ! grep -Eq '^HEADLESS_READY .*port=[1-9][0-9]*$' "$log"; do
        if ! kill -0 "$pid" 2>/dev/null || [ "$attempts" -ge 120 ]; then cat "$log"; exit 1; fi
        attempts=$((attempts+1)); sleep .05
    done
    port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
}
stop(){
    kill -TERM "$pid"; wait "$pid"; pid=
    grep -q HEADLESS_SAVE_WRITTEN "$1"
    grep -q HEADLESS_STOPPED "$1"
    cat "$1"
}
# The path did not exist during startup, but another local writer wins it
# before clean stop. No-clobber must still preserve that writer's bytes.
launch "$root/race.log" --save-on-stop "$root/race.save"
printf protected >"$root/race.save"
kill -TERM "$pid"
code=0;wait "$pid" || code=$?
pid=
test "$code" -eq 1
test "$(cat "$root/race.save")" = protected
grep -q HEADLESS_SAVE_FAILED "$root/race.log"
grep -q HEADLESS_FAILED "$root/race.log"
echo "Dedicated operator output created after READY: no-clobber preserved competing bytes PASS"
launch "$root/first.log" --save-on-stop "$root/first.save"
"$client" initial "$root/fixture" "$port"
stop "$root/first.log"
launch "$root/second.log" --load-save "$root/first.save" --save-on-stop "$root/second.save"
"$client" resume "$root/fixture" "$port" "$root/first.save"
stop "$root/second.log"
"$client" verify "$root/fixture" "$root/first.save" "$root/second.save"
