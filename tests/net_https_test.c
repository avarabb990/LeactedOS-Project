/* net_https_test.c - https:// through the whole stack (DHCP, DNS, TCP, HTTP client, TLS) against a real openssl s_server.
 * Port 443 of the fake network is bridged to 127.0.0.1:$TLS_PORT.  Run by tests/tls_interop.sh. */
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32; typedef uint64_t u64; typedef int64_t i64;
#define FAKE_BRIDGE
static u32 now_ms;
static u32 rng = 777;
static int nic_send(const u8 *f, int n);
static int nic_recv(u8 *b, int max);
static u32 net_ms(void) { return now_ms; }
static u32 net_rand(void) { rng = rng * 1664525u + 1013904223u; return rng >> 8; }
static u64 net_now(void) { return 20261129120000ULL; }
#include "net.h"
#include "tests/fakenet.h"
static int nic_send(const u8 *f, int n) { return fake_send(f, n); }
static int nic_recv(u8 *b, int max) { return fake_recv(b, max); }
static int run_until_http(int max_ms) { for (int t = 0; t < max_ms; t += 5) { net_poll(); srv_tick(); now_ms += 5; if (!http_active()) return t; } return -1; }
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s  (http_st=%d msg='%s' code=%d len=%u)\n", __LINE__, #c, http_st, http_msg, http_code, http_len); exit(1); } } while (0)
int main(void) {
    const char *p = getenv("TLS_PORT"), *r = getenv("TLS_ROOT");
    if (!p || !r) { printf("net https: skipped\n"); return 0; }
    bridge_port = atoi(p);
    u8 der[4096]; FILE *f = fopen(r, "rb"); int dn = (int)fread(der, 1, sizeof der, f); fclose(f); CHECK(tls_add_root(der, (u32)dn));
    u8 *mid = malloc(100000); f = fopen("tests/out/tls/mid.bin", "rb"); CHECK(fread(mid, 1, 100000, f) == 100000); fclose(f);
    memcpy(net_mac, "\x52\x54\x00\x12\x34\x56", 6); net_have_nic = 1; http_tcp_up = 1;
    dhcp_start(); for (int t = 0; t < 200; t += 5) { net_poll(); srv_tick(); now_ms += 5; }
    CHECK(net_ip == cli_ip);
    http_proxy_on = 0;
    http_start("https://x.wild.test/mid.bin"); CHECK(run_until_http(30000) >= 0);
    CHECK(http_st == H_DONE && http_code == 200 && http_tls && http_secure == 2 && http_len == 100000 && !memcmp(http_body, mid, 100000));
    printf("https download through the full stack ok (100000 bytes, verified certificate)\n");
    http_start("https://x.wild.test/nothere"); CHECK(run_until_http(30000) >= 0); CHECK(http_st == H_DONE && http_len < 1000);
    http_start("https://local.test/mid.bin"); CHECK(run_until_http(30000) >= 0); CHECK(http_st == H_ERR && strstr(http_msg, "different site") && !http_len);
    tls_verify = 0;
    http_start("https://local.test/mid.bin"); CHECK(run_until_http(30000) >= 0); CHECK(http_st == H_DONE && http_secure == 1 && http_len == 100000);
    tls_verify = 1;
    http_start("https://x.wild.test:443/mid.bin"); CHECK(run_until_http(30000) >= 0); CHECK(http_st == H_DONE && http_secure == 2);
    http_start("https://x.wild.test/mid.bin"); for (int i = 0; i < 40; i++) { net_poll(); srv_tick(); now_ms += 5; } http_cancel();   /* stop in the middle */
    http_start("https://x.wild.test/mid.bin"); CHECK(run_until_http(30000) >= 0); CHECK(http_st == H_DONE);
    for (int i = 0; i < NT; i++) CHECK(!tcps[i].used);
    free(mid); printf("NET HTTPS TESTS PASSED\n");
    return 0;
}
