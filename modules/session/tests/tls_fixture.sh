#!/bin/sh
# Ephemeral local test-only CA/certificates. No production key, account or
# system trust-store changes. OpenSSL is the configured crypto provider.
set -eu
openssl=$1
shift
export VEINGINE_TLS_TEST_OPENSSL="$openssl"
dir=$(mktemp -d "${TMPDIR:-/tmp}/veingine-tls.XXXXXX")
trap 'rm -rf -- "$dir"' EXIT INT TERM
umask 077
cd "$dir"
"$openssl" req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -sha256 -nodes -days 2 \
    -subj '/CN=Veingine isolated test CA' -addext 'basicConstraints=critical,CA:TRUE' \
    -addext 'keyUsage=critical,keyCertSign,cRLSign' -keyout ca.key -out ca.pem >/dev/null 2>&1
"$openssl" req -x509 -newkey ec -pkeyopt ec_paramgen_curve:P-256 -sha256 -nodes -days 2 \
    -subj '/CN=Veingine unrelated test CA' -addext 'basicConstraints=critical,CA:TRUE' \
    -addext 'keyUsage=critical,keyCertSign,cRLSign' -keyout wrong.key -out wrong.pem >/dev/null 2>&1
"$openssl" req -new -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
    -subj '/CN=wrong.invalid' -keyout server.key -out server.csr >/dev/null 2>&1
cat > leaf.ext <<'EXT'
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature
extendedKeyUsage=serverAuth
subjectAltName=DNS:localhost,IP:127.0.0.1
EXT
"$openssl" x509 -req -in server.csr -CA ca.pem -CAkey ca.key -CAcreateserial -days 1 -sha256 \
    -extfile leaf.ext -out server.pem >/dev/null 2>&1
"$openssl" req -new -newkey ec -pkeyopt ec_paramgen_curve:P-256 -nodes \
    -subj '/CN=localhost' -keyout cn.key -out cn.csr >/dev/null 2>&1
cat > cn.ext <<'EXT'
basicConstraints=critical,CA:FALSE
keyUsage=critical,digitalSignature
extendedKeyUsage=serverAuth
EXT
"$openssl" x509 -req -in cn.csr -CA ca.pem -CAkey ca.key -CAserial ca.srl -days 1 -sha256 \
    -extfile cn.ext -out cn.pem >/dev/null 2>&1
"$@" "$dir/ca.pem" "$dir/wrong.pem" "$dir/server.pem" "$dir/server.key" "$dir/cn.pem" "$dir/cn.key"
