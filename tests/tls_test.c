/* tls_test.c - the real tls.h client against a real TLS server (openssl s_server), over a local socket.
 *   tls_test HOST PORT SNI ROOT.der|- OUT_FILE [noverify]     prints "OK <suite> verified=N bytes=M" or "ERR <message>"
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32; typedef uint64_t u64; typedef int64_t i64;
static int fd = -1, at_eof;
static u32 net_ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (u32)(t.tv_sec * 1000 + t.tv_nsec / 1000000); }
static u32 net_rand(void) { return (u32)rand(); }
static u64 net_now(void) {
    const char *f = getenv("FAKE_NOW"); if (f) return strtoull(f, 0, 10);
    time_t t = time(0); struct tm *g = gmtime(&t);
    return ((((u64)(g->tm_year + 1900) * 100 + (u64)(g->tm_mon + 1)) * 100 + (u64)g->tm_mday) * 100 + (u64)g->tm_hour) * 10000 + (u64)g->tm_min * 100 + (u64)g->tm_sec;
}
static int net_parse_ip(const char *s, u32 *out) { struct in_addr a; if (inet_pton(AF_INET, s, &a) != 1) return 0; *out = ntohl(a.s_addr); return 1; }
#define TCP_TXB 4096
static int tcp_read(int i, u8 *b, int max) { (void)i; if (getenv("TLS_TRICKLE")) { int cap = 1 + (int)(rand() % 7); if (max > cap) max = cap; } int n = (int)recv(fd, b, (size_t)max, 0); if (n == 0) { at_eof = 1; return 0; } return n < 0 ? 0 : n; }
static int tcp_write(int i, const u8 *b, int n) { (void)i; return (int)send(fd, b, (size_t)n, 0); }
static int tcp_eof(int i) { (void)i; return at_eof; }
static u32 tcp_room(int i) { (void)i; return 4000; }
#include "tls.h"
int main(int argc, char **argv) {
    if (argc < 6) return 2;
    fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = { 0 }; a.sin_family = AF_INET; a.sin_port = htons((u16)atoi(argv[2])); inet_pton(AF_INET, argv[1], &a.sin_addr);
    if (connect(fd, (struct sockaddr *)&a, sizeof a)) { printf("ERR connect\n"); return 1; }
    fcntl(fd, F_SETFL, O_NONBLOCK);
    if (argc > 6) tls_verify = 0;
    if (strcmp(argv[4], "-")) { u8 der[4096]; FILE *f = fopen(argv[4], "rb"); int n = (int)fread(der, 1, sizeof der, f); fclose(f); if (!tls_add_root(der, (u32)n)) { printf("ERR root\n"); return 1; } }
    if (tls_begin(0, argv[3]) < 0) { printf("ERR %s\n", tls_err()); return 1; }
    u32 t0 = net_ms(); int r = 0;
    while ((r = tls_step()) == 0 && net_ms() - t0 < 10000) usleep(1000);
    if (r != 1 || tls.st != TS_OPEN) { printf("ERR %s\n", r < 0 ? tls_err() : "timeout"); return 1; }
    const char *path = getenv("GET_PATH"); if (!path) path = "/";
    char req[300]; snprintf(req, sizeof req, "GET %s HTTP/1.0\r\nHost: x\r\n\r\n", path);
    if (tls_write((const u8 *)req, (int)strlen(req)) != (int)strlen(req)) { printf("ERR write\n"); return 1; }
    FILE *out = fopen(argv[5], "wb"); u32 total = 0; u8 buf[4096]; t0 = net_ms();
    for (;;) {
        int n = tls_read(buf, sizeof buf);
        if (n > 0) { fwrite(buf, 1, (size_t)n, out); total += (u32)n; t0 = net_ms(); continue; }
        if (tls_failed()) { printf("ERR %s (after %u bytes)\n", tls_err(), total); return 1; }
        if (tls_eof()) break;
        if (net_ms() - t0 > 10000) { printf("ERR read timeout\n"); return 1; }
        usleep(500);
    }
    fclose(out);
    tls_close();
    printf("OK %s verified=%d bytes=%u\n", tls_suite_name(), tls.secure, total);
    return 0;
}
