#!/bin/sh
set -eu
probe=$1;assets=$2;fixture=$3;python=$4
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-chunk.XXXXXX");trap 'rm -rf -- "$root"' EXIT INT TERM
for own in 512 1023 4095;do
    "$python" "$fixture/../snapshot_chunk_fixture.py" "$fixture" "$root" "$own" 1
    cp "$assets/environment.lua" "$root/"
    "$probe" codec "$root" "$((own+1))"
done
"$python" "$fixture/../snapshot_chunk_fixture.py" "$fixture" "$root" 4095 4095
"$probe" transport "$root" 4096
