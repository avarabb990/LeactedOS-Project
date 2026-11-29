/* crypto_test.c - checks tlscrypto.h against known answers and Python/OpenSSL (via files written by tests/crypto_vectors.py) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32; typedef uint64_t u64; typedef int64_t i64;
#include "tlscrypto.h"
static int fails;
static void hex(const char *s, u8 *o) { for (; s[0]; s += 2) *o++ = (u8)((s[0] <= '9' ? s[0] - '0' : (s[0] | 32) - 'a' + 10) << 4 | (s[1] <= '9' ? s[1] - '0' : (s[1] | 32) - 'a' + 10)); }
static void chk(const char *n, int ok) { if (!ok) { printf("FAIL %s\n", n); fails++; } }
static int hexeq(const u8 *a, const char *h, int n) { u8 b[256]; hex(h, b); return !memcmp(a, b, (size_t)n); }
int main(int argc, char **argv) {
    u8 o[64];
    sha256((const u8 *)"abc", 3, o); chk("sha256", hexeq(o, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32));
    tc_hash(2, (const u8 *)"abc", 3, o); chk("sha384", hexeq(o, "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7", 48));
    tc_hash(3, (const u8 *)"abc", 3, o); chk("sha512", hexeq(o, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f", 64));
    u8 big[1000]; for (int i = 0; i < 1000; i++) big[i] = (u8)i;
    sha256(big, 1000, o); { FILE *f = fopen("tests/out/v_sha256_1000", "w"); for (int i = 0; i < 32; i++) fprintf(f, "%02x", o[i]); fclose(f); }
    tc_hash(3, big, 1000, o); { FILE *f = fopen("tests/out/v_sha512_1000", "w"); for (int i = 0; i < 64; i++) fprintf(f, "%02x", o[i]); fclose(f); }
    /* AES-GCM, test case 4 of the GCM spec */
    struct gcm g; u8 key[16], iv[12], pt[60], aad[20], ct[60], tag[16], exp[80];
    hex("feffe9928665731c6d6a8f9467308308", key); hex("cafebabefacedbaddecaf888", iv);
    hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", pt);
    hex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad);
    gcm_setkey(&g, key); gcm_seal(&g, iv, aad, 20, pt, 60, ct, tag);
    chk("gcm ct", hexeq(ct, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091", 60));
    chk("gcm tag", hexeq(tag, "5bc94fbc3221a5db94fae95ae7121a47", 16));
    chk("gcm open", gcm_open(&g, iv, aad, 20, ct, 60, exp, tag) == 0 && !memcmp(exp, pt, 60));
    tag[3] ^= 1; chk("gcm bad tag", gcm_open(&g, iv, aad, 20, ct, 60, exp, tag) != 0);
    /* X25519, RFC 7748 */
    u8 a[32], b[32], r[32];
    hex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", a); hex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", b);
    x25519(r, a, b); chk("x25519 v1", hexeq(r, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", 32));
    hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a); u8 pa[32], pb[32], s1[32], s2[32];
    x25519_base(pa, a); chk("x25519 pub", hexeq(pa, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", 32));
    hex("5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb", b); x25519_base(pb, b);
    x25519(s1, a, pb); x25519(s2, b, pa); chk("x25519 dh", !memcmp(s1, s2, 32) && hexeq(s1, "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742", 32));
    /* PRF against Python's HMAC-based P_SHA256 */
    u8 prf[100]; tls_prf((const u8 *)"secret", 6, "label", (const u8 *)"seed", 4, prf, 100);
    { FILE *f = fopen("tests/out/v_prf", "w"); for (int i = 0; i < 100; i++) fprintf(f, "%02x", prf[i]); fclose(f); }
    /* signature checks from files made by tests/crypto_vectors.py:  kind,hex... lines */
    FILE *f = argc > 1 ? fopen(argv[1], "r") : NULL; int nv = 0;
    static char line[20000];
    while (f && fgets(line, sizeof line, f)) {
        char *tok[8]; int nt = 0; for (char *p = strtok(line, " \n"); p && nt < 8; p = strtok(NULL, " \n")) tok[nt++] = p;
        if (nt < 6) continue;
        static u8 d[8][700]; int len[8];
        for (int i = 1; i < nt; i++) { len[i] = (int)strlen(tok[i]) / 2; if (len[i] > 700) len[i] = 700; hex(tok[i], d[i]); }
        int expect = atoi(tok[nt - 1]);
        if (!strcmp(tok[0], "rsa")) {   /* rsa kind mod exp hash sig expect */
            int ok = rsa_verify(d[2], (u32)len[2], d[3], (u32)len[3], atoi(tok[1]), d[4], d[5], (u32)len[5]);
            if (ok != expect) { printf("FAIL rsa vector %d (got %d)\n", nv, ok); fails++; }
        } else if (!strcmp(tok[0], "ec")) {  /* ec curve pub hash r s expect */
            int ok = ecdsa_verify(atoi(tok[1]), d[2], (u32)len[2], d[3], (u32)len[3], d[4], (u32)len[4], d[5], (u32)len[5]);
            if (ok != expect) { printf("FAIL ec vector %d (got %d)\n", nv, ok); fails++; }
        }
        nv++;
    }
    printf("crypto: %d signature vectors, %s\n", nv, fails ? "FAILED" : "OK");
    return fails != 0;
}
