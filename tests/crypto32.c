/* crypto32.c - tlscrypto.h built the way the kernel is built (32-bit, freestanding, -O2, no SSE, no libgcc) and run as a Linux i386 program.
 * Known answers + the Python-made signature / ECDH vectors in tests/out/vec32.h. */
typedef __UINT8_TYPE__ u8; typedef __UINT16_TYPE__ u16; typedef __UINT32_TYPE__ u32; typedef __INT32_TYPE__ i32; typedef __UINT64_TYPE__ u64; typedef __INT64_TYPE__ i64;
typedef __SIZE_TYPE__ size_t;
void *memcpy(void *d, const void *s, size_t n) { u8 *a = d; const u8 *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, size_t n) { u8 *a = d; while (n--) *a++ = (u8)c; return d; }
int memcmp(const void *x, const void *y, size_t n) { const u8 *a = x, *b = y; while (n--) { if (*a != *b) return *a < *b ? -1 : 1; a++; b++; } return 0; }
#include "tlscrypto.h"
#include "tests/out/vec32.h"
static int fails, checks;
static void out(const char *s) { int n = 0; while (s[n]) n++; int r; __asm__ volatile("int $0x80" : "=a"(r) : "a"(4), "b"(1), "c"(s), "d"(n) : "memory"); }
static void chk(const char *n, int ok) { checks++; if (!ok) { out("FAIL "); out(n); out("\n"); fails++; } }
static int hv(char c) { return c <= '9' ? c - '0' : (c | 32) - 'a' + 10; }
static int hex(const char *s, u8 *o) { int n = 0; while (s[0] && s[1] && s[0] != ' ' && s[0] != '\n') { o[n++] = (u8)(hv(s[0]) << 4 | hv(s[1])); s += 2; } return n; }
static int hexeq(const u8 *a, const char *h, int n) { u8 b[300]; hex(h, b); return !memcmp(a, b, (size_t)n); }
static u8 d[8][700]; static int len[8];
int main32(void) {
    u8 o[64];
    sha256((const u8 *)"abc", 3, o); chk("sha256", hexeq(o, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", 32));
    tc_hash(2, (const u8 *)"abc", 3, o); chk("sha384", hexeq(o, "cb00753f45a35e8bb5a03d699ac65007272c32ab0eded1631a8b605a43ff5bed8086072ba1e7cc2358baeca134c825a7", 48));
    tc_hash(3, (const u8 *)"abc", 3, o); chk("sha512", hexeq(o, "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f", 64));
    struct gcm g; u8 key[16], iv[12], pt[60], aad[20], ct[60], tag[16];
    hex("feffe9928665731c6d6a8f9467308308", key); hex("cafebabefacedbaddecaf888", iv);
    hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a721c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39", pt);
    hex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad);
    gcm_setkey(&g, key); gcm_seal(&g, iv, aad, 20, pt, 60, ct, tag);
    chk("gcm", hexeq(ct, "42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091", 60) && hexeq(tag, "5bc94fbc3221a5db94fae95ae7121a47", 16));
    u8 a[32], b[32], r[32];
    hex("a546e36bf0527c9d3b16154b82465edd62144c0ac1fc5a18506a2244ba449ac4", a); hex("e6db6867583030db3594c1a424b15f7c726624ec26b3353b10a903a6d0ab1c4c", b);
    x25519(r, a, b); chk("x25519", hexeq(r, "c3da55379de9c6908e94ea4df28d084f32eccf03491c71f754b4075577a28552", 32));
    hex("77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a", a); x25519_base(r, a); chk("x25519 base", hexeq(r, "8520f0098930a754748b7ddcb43ef75a0dbf3a0d26381af4eba4a98eaa9b4e6a", 32));
    const char *p = vecs; int nv = 0;
    while (*p) {
        const char *tok[8]; int nt = 0;
        while (*p && *p != '\n' && nt < 8) { tok[nt++] = p; while (*p && *p != ' ' && *p != '\n') p++; if (*p == ' ') p++; }
        if (*p == '\n') p++;
        if (nt < 5) continue;
        for (int i = 1; i < nt; i++) len[i] = hex(tok[i], d[i]);
        int kind = tok[1][0] - '0';
        if (tok[0][0] == 'r') { int expect = tok[nt - 1][0] - '0'; chk("rsa", rsa_verify(d[2], (u32)len[2], d[3], (u32)len[3], kind, d[4], d[5], (u32)len[5]) == expect); }
        else if (tok[0][1] == 'c' && tok[0][2] == 'd') {      /* ecdh curve priv peer shared pub */
            u8 sh[48], pub[96]; int cv = tok[1][0] - '0';
            chk("ecdh shared", ecdh_shared(cv, d[2], d[3], sh) && !memcmp(sh, d[4], (size_t)len[4]));
            chk("ecdh pub", ecdh_pub(cv, d[2], pub) && !memcmp(pub, d[5], (size_t)len[5]));
        } else { int expect = tok[nt - 1][0] - '0'; chk("ecdsa", ecdsa_verify(kind, d[2], (u32)len[2], d[3], (u32)len[3], d[4], (u32)len[4], d[5], (u32)len[5]) == expect); }
        nv++;
    }
    out(fails ? "crypto32: FAILED\n" : "crypto32: OK (32-bit build, kernel flags)\n");
    (void)nv;
    return fails != 0;
}
__asm__(".globl _start\n_start:\n call main32\n mov %eax,%ebx\n mov $1,%eax\n int $0x80\n");
