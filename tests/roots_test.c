/* roots_test.c - every certificate of the system CA bundle must verify against the built-in root table (self-signed roots) */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32; typedef uint64_t u64; typedef int64_t i64;
static u32 net_ms(void) { return 0; } static u32 net_rand(void) { return 1; } static u64 net_now(void) { return 0; }
static int net_parse_ip(const char *s, u32 *o) { (void)s; (void)o; return 0; }
static int tcp_read(int i, u8 *b, int m) { (void)i; (void)b; (void)m; return 0; } static int tcp_write(int i, const u8 *b, int n) { (void)i; (void)b; return n; }
static int tcp_eof(int i) { (void)i; return 0; } static u32 tcp_room(int i) { (void)i; return 4000; }
#include "tls.h"
static int b64v(int c) { return c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' ? 62 : c == '/' ? 63 : -1; }
int main(int argc, char **argv) {
    FILE *f = fopen(argc > 1 ? argv[1] : "/etc/ssl/certs/ca-certificates.crt", "r");
    if (!f) { printf("roots: skipped (no CA bundle)\n"); return 0; }
    static char line[200]; static u8 der[8192]; int dn = 0, in = 0, total = 0, ok = 0, unsupported = 0, bad = 0;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, "-----BEGIN", 10)) { in = 1; dn = 0; continue; }
        if (!strncmp(line, "-----END", 8)) {
            in = 0; total++;
            static struct cert c;
            if (!x509_parse(der, (u32)dn, &c)) { bad++; continue; }
            if (!c.ktype || !c.sigalg) { unsupported++; continue; }
            if (tls_root_try(&c)) ok++; else { printf("self-signed root does not verify (sigalg %d ktype %d)\n", c.sigalg, c.ktype); bad++; }
            continue;
        }
        if (!in) continue;
        u32 acc = 0; int bits = 0;
        for (char *p = line; *p; p++) { int v = b64v(*p); if (v < 0) continue; acc = acc << 6 | (u32)v; bits += 6; if (bits >= 8) { bits -= 8; der[dn++] = (u8)(acc >> bits); acc &= (1u << bits) - 1; } }
    }
    printf("roots: %d in the bundle, %d verified by the built-in table, %d use unsupported algorithms, %d failed (table has %d)\n", total, ok, unsupported, bad, TLS_ROOTS_N);
    return bad != 0;
}
