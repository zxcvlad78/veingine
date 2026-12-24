# Source-only helper for ephemeral, private test roster/tickets. No test
# secret is printed, passed in argv, shipped or written outside fixture dir.
admission_fixture_init(){
    credential_root=$1
    mkdir -p "$credential_root";chmod 0700 "$credential_root"
    roster="$credential_root/roster"
    printf 'VEINBASH_ADMISSION_V1\n' >"$roster"
}
admission_fixture_ticket(){
    "$VEINGINE_TLS_TEST_OPENSSL" rand 32 >"$credential_root/raw"
    od -An -tx1 -v "$credential_root/raw" | tr -d ' \n' >"$credential_root/$1"
    printf '\n' >>"$credential_root/$1"
    digest=$("$VEINGINE_TLS_TEST_OPENSSL" dgst -sha256 -binary "$credential_root/raw" | od -An -tx1 -v | tr -d ' \n')
    rm "$credential_root/raw"
    if [ "$#" -eq 3 ]; then printf '%s\t%s\t%s\n' "$2" "$3" "$digest" >>"$roster";fi
    unset digest
}
