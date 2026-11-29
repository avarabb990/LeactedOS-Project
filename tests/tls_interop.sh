#!/bin/sh
# TLS client (tls.h) against real openssl s_server: RSA / ECDSA chains, SHA-384 signatures, wrong host, expired, untrusted, big download
cd "$(dirname "$0")/.."
command -v openssl >/dev/null || { echo "tls interop: skipped (no openssl)"; exit 0; }
python3 tests/tls_certs.py >/dev/null || exit 1
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -I. -o tests/out/tls_test tests/tls_test.c || exit 1
D=tests/out/tls; PORT=24433; FAIL=0
CHAINFILE=chain
GROUPS_ARG=X25519:P-256:P-384
serve() {   # tag cipher
    tag=$1; cipher=$2
    (cd $D && exec openssl s_server -quiet -accept $PORT -tls1_2 -cipher "$cipher" -groups "$GROUPS_ARG" -cert $tag.leaf.pem -cert_chain $tag.$CHAINFILE.pem -key $tag.key -WWW >/dev/null 2>&1) &
    SPID=$!; sleep 0.4
}
run() {     # name tag cipher expect-regex  sni  root-tag [extra client args]
    name=$1; tag=$2; cipher=$3; want=$4; sni=$5; roottag=$6; shift 6
    serve $tag "$cipher"
    out=$(./tests/out/tls_test 127.0.0.1 $PORT $sni $D/$roottag.root.der $D/out.bin "$@" 2>&1 | tail -1)
    kill $SPID 2>/dev/null; wait $SPID 2>/dev/null
    case "$out" in $want) echo "  ok   $name: $out";; *) echo "  FAIL $name: $out (wanted $want)"; FAIL=1;; esac
}
RSA=ECDHE-RSA-AES128-GCM-SHA256; ECD=ECDHE-ECDSA-AES128-GCM-SHA256
run "RSA chain"              rsa      $RSA "OK ECDHE-RSA*verified=1*"       localhost rsa
run "ECDSA P-256 chain"      ec       $ECD "OK ECDHE-ECDSA*verified=1*"     localhost ec
run "RSA-4096 > P-384 > P-256 (SHA-384)" mixed $ECD "OK ECDHE-ECDSA*verified=1*" localhost mixed
run "P-384 root > RSA (SHA-512 intermediate)" mixed2 $RSA "OK ECDHE-RSA*verified=1*" localhost mixed2
run "wildcard host"          rsa      $RSA "ERR Certificate is for a different site" a.b.wild.test rsa
run "wildcard ok"            rsa      $RSA "OK*verified=1*"                 x.wild.test rsa
run "IP address host"        rsa      $RSA "OK*verified=1*"                 127.0.0.1 rsa
run "wrong host name"        wronghost $RSA "ERR Certificate is for a different site" localhost wronghost
run "expired certificate"    expired  $RSA "ERR Certificate has expired*"   localhost expired
run "untrusted root"         untrusted $RSA "ERR Certificate is not trusted*" localhost rsa
run "wrong host, verify off" wronghost $RSA "OK*verified=0*"                localhost wronghost noverify
run "clock far in the past is ignored when unset" rsa $RSA "OK*verified=1*" localhost rsa
GROUPS_ARG=P-256; run "key exchange on P-256 (RSA cert)" rsa $RSA "OK ECDHE-RSA*verified=1*" localhost rsa
run "key exchange on P-256 (ECDSA cert)" ec $ECD "OK ECDHE-ECDSA*verified=1*" localhost ec
GROUPS_ARG=P-384; run "key exchange on P-384" mixed $ECD "OK ECDHE-ECDSA*verified=1*" localhost mixed
GROUPS_ARG=X25519:P-256:P-384
CHAINFILE=chainroot; run "server also sends the root" rsa $RSA "OK*verified=1*" localhost rsa; CHAINFILE=chain
TLS_TRICKLE=1; export TLS_TRICKLE; run "bytes arrive 1-7 at a time" mixed $ECD "OK*verified=1*" localhost mixed; unset TLS_TRICKLE
# big download through many records, checked byte for byte
serve rsa $RSA
GET_PATH=/big.bin ./tests/out/tls_test 127.0.0.1 $PORT localhost $D/rsa.root.der $D/out.bin | tail -1
kill $SPID 2>/dev/null; wait $SPID 2>/dev/null
python3 - <<'P' || FAIL=1
d = open("tests/out/tls/out.bin", "rb").read()
i = d.index(b"\r\n\r\n") + 4
ok = d[i:] == open("tests/out/tls/big.bin", "rb").read()
print("  ok   300000-byte download identical" if ok else "  FAIL download differs (%d bytes)" % (len(d) - i))
raise SystemExit(0 if ok else 1)
P
# the whole stack: DHCP, DNS, TCP, HTTP client and TLS against s_server (port 443 of the fake network is bridged to it)
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -I. -o tests/out/net_https_test tests/net_https_test.c || exit 1
serve rsa $RSA
TLS_PORT=$PORT TLS_ROOT=$D/rsa.root.der ./tests/out/net_https_test > $D/nh.txt 2>&1 || FAIL=1; sed 's/^/  /' $D/nh.txt | tail -4
kill $SPID 2>/dev/null; wait $SPID 2>/dev/null
[ $FAIL = 0 ] && echo "TLS INTEROP PASSED" || { echo "TLS INTEROP FAILED"; exit 1; }
