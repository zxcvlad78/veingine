#!/bin/sh
set -eu
server=$1;client=$2;native_test=$3;assets=$4;fixture=$5;out=$6
mkdir -p "$out"
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-schema-runtime.XXXXXX")
pid=
cleanup(){ if [ -n "$pid" ]; then kill -TERM "$pid" 2>/dev/null || true;wait "$pid" 2>/dev/null || true;fi;rm -rf -- "$root"; }
trap cleanup EXIT INT TERM
cp -a "$assets/." "$root/"
mkdir "$root/schema" "$root/saves"
cp "$fixture/"*.schema "$root/schema/"
cp "$fixture/session_catalog.lua" "$root/session_catalog.lua"
sed 's/{id="roadwarden",components={/{id="roadwarden",components={["mod.marker"]={},["mod.skill"]={score=3.25},/' "$root/veinbash.lua" >"$root/schema_scenario.lua"
grep -q 'mod.marker' "$root/schema_scenario.lua"
"$native_test" "$root" >"$out/native.log" 2>&1 || { cat "$out/native.log"; exit 1; }
grep -q 'actual map and selected mod native ECS' "$out/native.log"
"$client" --assets "$root" --menu-smoke-session --capture "$out/mod-menu.bmp" --menu-world-capture "$out/mod-world.bmp" >"$out/local.log" 2>&1 || { cat "$out/local.log";exit 1; }
grep -q 'Main menu: actual ECS Start created and rendered match PASS' "$out/local.log"
# The first map explicitly declares the schema list; actual local save menu
# retains its exact source identity. Server old source also supports save.
"$client" --assets "$root" --save-dir "$root/saves" --menu-smoke-save >"$out/save.log" 2>&1 || { cat "$out/save.log";exit 1; }
"$client" --assets "$root" --save-dir "$root/saves" --menu-smoke-load >"$out/load.log" 2>&1 || { cat "$out/load.log";exit 1; }
grep -q 'exact tick and reconstructed visible world PASS' "$out/load.log"
"$server" --assets "$root" --catalog session_catalog.lua --map a_schema --ticks 2 --save-on-stop "$root/server.save" >"$out/server-save.log"
grep -q 'HEADLESS_SAVE_WRITTEN tick=2' "$out/server-save.log"
"$server" --assets "$root" --catalog session_catalog.lua --map a_schema --load-save "$root/server.save" --ticks 1 >"$out/server-load.log"
grep -q 'HEADLESS_READY .* tick=2 transport=disabled' "$out/server-load.log"
start(){
    log=$1
    "$server" --assets "$root" --catalog session_catalog.lua --map a_schema --loopback-port 0 --seat covenant >"$log" 2>&1 &
    pid=$!;attempt=0
    while ! grep -Eq '^HEADLESS_READY .*transport=loopback-unauthenticated port=[1-9][0-9]*$' "$log"; do
        if ! kill -0 "$pid" 2>/dev/null || [ "$attempt" -ge 120 ]; then cat "$log";exit 1;fi
        attempt=$((attempt+1));sleep .05
    done
    port=$(sed -n 's/^HEADLESS_READY .* port=\([0-9]*\)$/\1/p' "$log")
}
stop(){ kill -TERM "$pid";wait "$pid";pid=; }
start "$out/match-server.log"
"$client" --assets "$root" --menu-smoke-connect-port "$port" --capture "$out/connect.bmp" --menu-world-capture "$out/remote.bmp" >"$out/match-client.log" 2>&1 || { cat "$out/match-client.log";exit 1; }
stop
grep -q '^REMOTE_MOVED seat=covenant' "$out/match-client.log"
# Only exact schema bytes change. Roles, map key and source paths remain identical.
start "$out/mismatch-server.log"
printf '\n# changed schema bytes after server pins exact data\n' >>"$root/schema/skill.schema"
"$client" --assets "$root" --menu-smoke-connect-refusal-port "$port" --capture "$out/refused-menu.bmp" --menu-world-capture "$out/refused.bmp" >"$out/mismatch-client.log" 2>&1 || { cat "$out/mismatch-client.log";exit 1; }
stop
grep -q 'Remote fault state=5 reason=2' "$out/mismatch-client.log"
grep -q 'Connect refusal: actual remote failure returned to retained menu without local simulation PASS' "$out/mismatch-client.log"
! grep -q '^REMOTE_MOVED' "$out/mismatch-client.log"
# Exact changed schema bytes also invalidate both save routes before publication.
if "$server" --assets "$root" --catalog session_catalog.lua --map a_schema --load-save "$root/server.save" --ticks 1 >"$out/rejected-save.log" 2>&1; then exit 1; fi
grep -q HEADLESS_LOAD_REJECTED "$out/rejected-save.log"
! grep -q HEADLESS_READY "$out/rejected-save.log"
"$client" --assets "$root" --save-dir "$root/saves" --menu-smoke-load-invalid >"$out/local-rejected-save.log" 2>&1 || { cat "$out/local-rejected-save.log";exit 1; }
grep -q 'retained retry page PASS' "$out/local-rejected-save.log"
# Invalid selected schema graph and source cases never publish authority.
reject_start(){
    name=$1;shift
    if "$server" --assets "$root" --catalog session_catalog.lua --map a_schema --ticks 1 "$@" >"$out/$name.log" 2>&1; then exit 1;fi
    ! grep -q HEADLESS_READY "$out/$name.log"
}
reject_start duplicate-schemas --mod test_mod
cp "$root/session_catalog.lua" "$root/catalog-copy.lua"
sed 's@schema/skill.schema@schema/nope.schema@g' "$root/catalog-copy.lua" >"$root/session_catalog.lua"
reject_start missing-schema
cp "$root/catalog-copy.lua" "$root/session_catalog.lua"
cp "$root/schema/skill.schema" "$root/skill-copy.schema"
sed 's/^veingine-schema.*1$/veingine-schema	2/; /component.*mod.skill/a require	mod.marker' "$root/skill-copy.schema" >"$root/schema/skill.schema"
reject_start cycle-schema
sed 's/field.*rank.*7$/field	rank	Rank	u32	-1/' "$root/skill-copy.schema" >"$root/schema/skill.schema"
reject_start invalid-default
printf '%s\n' "Schema runtime invalid duplicate, missing, cycle and default: no HEADLESS_READY PASS"
cat "$out/native.log" "$out/local.log" "$out/match-client.log" "$out/mismatch-client.log"
puts="Schema runtime: actual mod menu, native custom ECS/MatchSave, same-map schema exact matching TCP and byte mismatch rejection PASS"
printf '%s\n' "$puts"
