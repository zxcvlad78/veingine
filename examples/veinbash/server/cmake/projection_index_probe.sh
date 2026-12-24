#!/bin/sh
set -eu
probe=$1;assets=$2;fixture=$3;python=$4
root=$(mktemp -d "${TMPDIR:-/tmp}/veinbash-index.XXXXXX")
trap 'rm -rf -- "$root"' EXIT INT TERM
run_hidden(){
    "$python" "$fixture/../projection_fixture.py" "$fixture" "$root" hidden "$1" "$2"
    cp "$assets/environment.lua" "$root/"
    "$probe" "$root" "$((1+$1))"
}
run_hidden 128 128
run_hidden 128 1024
run_hidden 128 10000
run_hidden 511 1
run_hidden 512 1
for seats in 8 32;do
    "$python" "$fixture/../scaling_fixture.py" "$fixture" "$root" "$seats"
    cp "$assets/environment.lua" "$root/"
    "$probe" "$root" multi
    "$python" "$fixture/../projection_fixture.py" "$fixture" "$root" dense "$seats" 128
    "$probe" "$root" multi
done
