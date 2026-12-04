/* A very small C library for the DOOM port: just what doomgeneric calls.
 * No floating point. Files come from the OS "big file" API (read only);
 * printf output goes to the Terminal. */
#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>
#include "../leact.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include "doomapp.h"

const struct leact_api *lc_api;
void *lc_jb[5];            /* exit() jumps back here (set by doomapp.c before every call into the game) */
int lc_exit_code;
char lc_errmsg[200];
int errno;

/* ---------------------------------------------------------------- 64-bit division (gcc calls these) */
static uint64_t udiv64(uint64_t a, uint64_t b, uint64_t *rem) {
    if (b == 0) { if (rem) *rem = 0; return 0; }
    if ((b >> 32) == 0) {
        uint32_t bl = (uint32_t)b, ah = (uint32_t)(a >> 32), al = (uint32_t)a, qh = 0, ql, r;
        if (ah >= bl) { qh = ah / bl; ah %= bl; }
        __asm__("divl %4" : "=a"(ql), "=d"(r) : "a"(al), "d"(ah), "r"(bl));
        if (rem) *rem = r;
        return ((uint64_t)qh << 32) | ql;
    }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((a >> i) & 1);
        if (r >= b) { r -= b; q |= 1ull << i; }
    }
    if (rem) *rem = r;
    return q;
}
uint64_t __udivdi3(uint64_t a, uint64_t b) { return udiv64(a, b, 0); }
uint64_t __umoddi3(uint64_t a, uint64_t b) { uint64_t r; udiv64(a, b, &r); return r; }
int64_t __divdi3(int64_t a, int64_t b) {
    int neg = 0; uint64_t ua = (uint64_t)a, ub = (uint64_t)b;
    if (a < 0) { ua = 0 - ua; neg ^= 1; }
    if (b < 0) { ub = 0 - ub; neg ^= 1; }
    uint64_t q = udiv64(ua, ub, 0);
    return neg ? (int64_t)(0 - q) : (int64_t)q;
}
int64_t __moddi3(int64_t a, int64_t b) {
    uint64_t ua = a < 0 ? 0 - (uint64_t)a : (uint64_t)a, ub = b < 0 ? 0 - (uint64_t)b : (uint64_t)b, r;
    udiv64(ua, ub, &r);
    return a < 0 ? (int64_t)(0 - r) : (int64_t)r;
}

/* ---------------------------------------------------------------- heap */
#define HEAP_SZ (7u * 1024 * 1024 + 512 * 1024)
static uint8_t heap[HEAP_SZ] __attribute__((aligned(16)));
struct blk { uint32_t size, used; };
static int heap_ready;
static void heap_init(void) { struct blk *b = (struct blk *)heap; b->size = HEAP_SZ - 8; b->used = 0; heap_ready = 1; }
void *malloc(size_t n) {
    if (!heap_ready) heap_init();
    n = (n + 15) & ~15u; if (!n) n = 16;
    struct blk *b = (struct blk *)heap, *end = (struct blk *)(heap + HEAP_SZ);
    while (b < end) {
        if (!b->used) {
            struct blk *nx = (struct blk *)((uint8_t *)b + 8 + b->size);
            while (nx < end && !nx->used) { b->size += 8 + nx->size; nx = (struct blk *)((uint8_t *)b + 8 + b->size); }
            if (b->size >= n) {
                if (b->size >= n + 8 + 16) {
                    struct blk *r = (struct blk *)((uint8_t *)b + 8 + n);
                    r->size = b->size - n - 8; r->used = 0; b->size = n;
                }
                b->used = 1;
                return (uint8_t *)b + 8;
            }
        }
        b = (struct blk *)((uint8_t *)b + 8 + b->size);
    }
    return 0;
}
void free(void *p) { if (p) ((struct blk *)((uint8_t *)p - 8))->used = 0; }
void *calloc(size_t n, size_t m) { void *p = malloc(n * m); if (p) memset(p, 0, n * m); return p; }
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    struct blk *b = (struct blk *)((uint8_t *)p - 8);
    if (b->size >= n) return p;
    void *q = malloc(n);
    if (q) { memcpy(q, p, b->size); free(p); }
    return q;
}

/* ---------------------------------------------------------------- strings, ctype */
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
char *strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) ; return r; }
char *strncpy(char *d, const char *s, size_t n) { size_t i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
char *strcat(char *d, const char *s) { strcpy(d + strlen(d), s); return d; }
char *strncat(char *d, const char *s, size_t n) { char *e = d + strlen(d); size_t i = 0; for (; i < n && s[i]; i++) e[i] = s[i]; e[i] = 0; return d; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int strncmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { if (*a != *b) return (unsigned char)*a - (unsigned char)*b; if (!*a) break; } return 0; }
int toupper(int c) { return c >= 'a' && c <= 'z' ? c - 32 : c; }
int tolower(int c) { return c >= 'A' && c <= 'Z' ? c + 32 : c; }
int isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
int isdigit(int c) { return c >= '0' && c <= '9'; }
int isalpha(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
int isalnum(int c) { return isalpha(c) || isdigit(c); }
int isupper(int c) { return c >= 'A' && c <= 'Z'; }
int islower(int c) { return c >= 'a' && c <= 'z'; }
int isprint(int c) { return c >= 32 && c < 127; }
int ispunct(int c) { return isprint(c) && c != ' ' && !isalnum(c); }
int isxdigit(int c) { return isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
int strcasecmp(const char *a, const char *b) { while (*a && tolower((unsigned char)*a) == tolower((unsigned char)*b)) { a++; b++; } return tolower((unsigned char)*a) - tolower((unsigned char)*b); }
int strncasecmp(const char *a, const char *b, size_t n) { for (; n; n--, a++, b++) { int d = tolower((unsigned char)*a) - tolower((unsigned char)*b); if (d) return d; if (!*a) break; } return 0; }
char *strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
char *strrchr(const char *s, int c) { const char *r = 0; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
char *strstr(const char *h, const char *n) {
    size_t l = strlen(n); if (!l) return (char *)h;
    for (; *h; h++) if (*h == *n && !strncmp(h, n, l)) return (char *)h;
    return 0;
}
void *memchr(const void *s, int c, size_t n) { const unsigned char *p = s; for (; n; n--, p++) if (*p == (unsigned char)c) return (void *)p; return 0; }
char *strdup(const char *s) { size_t n = strlen(s) + 1; char *p = malloc(n); if (p) memcpy(p, s, n); return p; }
char *strerror(int e) { (void)e; return "error"; }
int abs(int x) { return x < 0 ? -x : x; }
long labs(long x) { return x < 0 ? -x : x; }
static unsigned long parse_num(const char *s, char **e, int base, int *neg) {
    while (isspace((unsigned char)*s)) s++;
    *neg = 0; if (*s == '-') { *neg = 1; s++; } else if (*s == '+') s++;
    if ((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) { s += 2; base = 16; }
    else if (base == 0) base = s[0] == '0' ? 8 : 10;
    unsigned long v = 0;
    for (;; s++) {
        int d = isdigit((unsigned char)*s) ? *s - '0' : isalpha((unsigned char)*s) ? tolower(*s) - 'a' + 10 : 99;
        if (d >= base) break;
        v = v * (unsigned)base + (unsigned)d;
    }
    if (e) *e = (char *)s;
    return v;
}
long strtol(const char *s, char **e, int base) { int n; unsigned long v = parse_num(s, e, base, &n); return n ? -(long)v : (long)v; }
unsigned long strtoul(const char *s, char **e, int base) { int n; return parse_num(s, e, base, &n); }
int atoi(const char *s) { return (int)strtol(s, 0, 10); }
long atol(const char *s) { return strtol(s, 0, 10); }
char *getenv(const char *n) { (void)n; return 0; }
int system(const char *c) { (void)c; return -1; }
static unsigned rnd_state = 1;
int rand(void) { rnd_state = rnd_state * 1103515245u + 12345u; return (int)((rnd_state >> 16) & 32767); }
void srand(unsigned s) { rnd_state = s; }
void exit(int c) { lc_exit_code = c; __builtin_longjmp(lc_jb, 1); }
void abort(void) { exit(134); }

/* ---------------------------------------------------------------- printf */
static int fmt_num(char *out, uint64_t v, int base, int upper) {
    char t[24]; int n = 0; const char *dg = upper ? "0123456789ABCDEF" : "0123456789abcdef";
    if (!v) t[n++] = '0';
    while (v) { uint64_t r; v = udiv64(v, (uint64_t)base, &r); t[n++] = dg[(int)r]; }
    for (int i = 0; i < n; i++) out[i] = t[n - 1 - i];
    return n;
}
int vsnprintf(char *buf, size_t size, const char *f, va_list ap) {
    size_t o = 0;
#define PUT(ch) do { if (o + 1 < size) buf[o] = (ch); o++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int left = 0, zero = 0, plus = 0, alt = 0, space = 0, w = 0, prec = -1, lng = 0;
        for (;; f++) { if (*f == '-') left = 1; else if (*f == '0') zero = 1; else if (*f == '+') plus = 1; else if (*f == '#') alt = 1; else if (*f == ' ') space = 1; else break; }
        if (*f == '*') { w = va_arg(ap, int); if (w < 0) { left = 1; w = -w; } f++; } else while (isdigit((unsigned char)*f)) w = w * 10 + (*f++ - '0');
        if (*f == '.') { f++; prec = 0; if (*f == '*') { prec = va_arg(ap, int); f++; } else while (isdigit((unsigned char)*f)) prec = prec * 10 + (*f++ - '0'); }
        while (*f == 'l' || *f == 'h' || *f == 'z' || *f == 'j' || *f == 't') { if (*f == 'l') lng++; f++; }
        char tmp[40]; const char *s = tmp; int n = 0; char sign = 0;
        switch (*f) {
        case 'd': case 'i': {
            int64_t v = lng >= 2 ? va_arg(ap, int64_t) : (int64_t)va_arg(ap, int);
            uint64_t u = (uint64_t)v; if (v < 0) { sign = '-'; u = 0 - u; } else if (plus) sign = '+'; else if (space) sign = ' ';
            n = fmt_num(tmp, u, 10, 0); break; }
        case 'u': case 'x': case 'X': case 'o': case 'p': {
            uint64_t u = lng >= 2 ? va_arg(ap, uint64_t) : (uint64_t)va_arg(ap, unsigned);
            int base = *f == 'u' ? 10 : *f == 'o' ? 8 : 16;
            if (*f == 'p') alt = 1;
            n = fmt_num(tmp, u, base, *f == 'X');
            if (alt && base == 16 && u) { /* 0x prefix */ for (int i = n; i >= 0; i--) tmp[i + 2] = tmp[i]; tmp[0] = '0'; tmp[1] = *f == 'X' ? 'X' : 'x'; n += 2; }
            break; }
        case 'c': tmp[0] = (char)va_arg(ap, int); n = 1; break;
        case 's': { s = va_arg(ap, const char *); if (!s) s = "(null)"; n = 0; while (s[n] && (prec < 0 || n < prec)) n++; break; }
        case '%': tmp[0] = '%'; n = 1; break;
        default: PUT('%'); if (*f) PUT(*f); else f--; continue;
        }
        if (prec >= 0 && (*f == 'd' || *f == 'i' || *f == 'u' || *f == 'x' || *f == 'X')) { int z = prec - n; if (z > 0) { /* zero-pad digits */
            char t2[40]; int k = 0; for (int i = 0; i < z && k < 30; i++) t2[k++] = '0'; for (int i = 0; i < n && k < 39; i++) t2[k++] = tmp[i]; for (int i = 0; i < k; i++) tmp[i] = t2[i]; n = k; } zero = 0; }
        int pad = w - n - (sign ? 1 : 0);
        if (!left && !zero) while (pad-- > 0) PUT(' ');
        if (sign) PUT(sign);
        if (!left && zero) while (pad-- > 0) PUT('0');
        for (int i = 0; i < n; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (size) buf[o < size ? o : size - 1] = 0;
    return (int)o;
#undef PUT
}
int vsprintf(char *s, const char *f, va_list ap) { return vsnprintf(s, 1u << 30, f, ap); }
int snprintf(char *s, size_t n, const char *f, ...) { va_list ap; va_start(ap, f); int r = vsnprintf(s, n, f, ap); va_end(ap); return r; }
int sprintf(char *s, const char *f, ...) { va_list ap; va_start(ap, f); int r = vsnprintf(s, 1u << 30, f, ap); va_end(ap); return r; }

/* ---------------------------------------------------------------- stdio: read-only files from the OS, console output */
struct lc_file { int h; uint32_t pos, size; int err, eof; };
static struct lc_file lc_in = { -2 }, lc_out = { -3 }, lc_err = { -4 }, lc_fs[4];
static int lc_fs_used[4];
struct lc_file *stdin = &lc_in, *stdout = &lc_out, *stderr = &lc_err;
static void console(const char *s, int n) { char t[200]; if (n > 190) n = 190; memcpy(t, s, (size_t)n); t[n] = 0; if (lc_api && lc_api->log) lc_api->log(t); }
FILE *fopen(const char *name, const char *mode) {
    if (!lc_api || !name || mode[0] != 'r' || strchr(mode, '+')) { errno = ENOENT_; return 0; }
    const char *b = name, *p;
    for (p = name; *p; p++) if (*p == '/' || *p == '\\') b = p + 1;
    int h = lc_api->bigfile_open(b);
    if (h < 0) { errno = ENOENT_; return 0; }
    for (int i = 0; i < 4; i++) if (!lc_fs_used[i]) { lc_fs_used[i] = 1; lc_fs[i].h = h; lc_fs[i].pos = 0; lc_fs[i].size = lc_api->bigfile_size(h); lc_fs[i].err = lc_fs[i].eof = 0; return &lc_fs[i]; }
    lc_api->bigfile_close(h); return 0;
}
int fclose(FILE *f) { for (int i = 0; i < 4; i++) if (f == &lc_fs[i] && lc_fs_used[i]) { lc_api->bigfile_close(lc_fs[i].h); lc_fs_used[i] = 0; } return 0; }
size_t fread(void *p, size_t sz, size_t cnt, FILE *f) {
    if (!f || f->h < 0 || !sz || !cnt) return 0;
    uint32_t want = (uint32_t)(sz * cnt);
    int got = lc_api->bigfile_read(f->h, f->pos, p, want);
    if (got < 0) got = 0;
    f->pos += (uint32_t)got; if ((uint32_t)got < want) f->eof = 1;
    return (size_t)got / sz;
}
int fseek(FILE *f, long off, int wh) {
    if (!f || f->h < 0) return -1;
    long np = wh == 0 ? off : wh == 1 ? (long)f->pos + off : (long)f->size + off;
    if (np < 0) return -1;
    f->pos = (uint32_t)np; f->eof = 0; return 0;
}
long ftell(FILE *f) { return f && f->h >= 0 ? (long)f->pos : -1; }
int feof(FILE *f) { return f ? f->eof : 1; }
int fgetc(FILE *f) { unsigned char c; return fread(&c, 1, 1, f) == 1 ? c : -1; }
char *fgets(char *s, int n, FILE *f) { int i = 0; while (i < n - 1) { int c = fgetc(f); if (c < 0) break; s[i++] = (char)c; if (c == '\n') break; } if (!i) return 0; s[i] = 0; return s; }
size_t fwrite(const void *p, size_t sz, size_t n, FILE *f) {
    if (f && (f->h == -3 || f->h == -4)) {
        console(p, (int)(sz * n));
        if (f->h == -4) { size_t l = strlen(lc_errmsg), k = sz * n; if (l + k >= sizeof lc_errmsg) k = sizeof lc_errmsg - 1 - l; memcpy(lc_errmsg + l, p, k); lc_errmsg[l + k] = 0; }
        return n;
    }
    return 0;
}
int fflush(FILE *f) { (void)f; return 0; }
int fputc(int c, FILE *f) { char ch = (char)c; return fwrite(&ch, 1, 1, f) ? c : -1; }
int fputs(const char *s, FILE *f) { fwrite(s, 1, strlen(s), f); return 0; }
int putchar(int c) { return fputc(c, stdout); }
int puts(const char *s) { fputs(s, stdout); fputc('\n', stdout); return 0; }
int vfprintf(FILE *f, const char *fmt, va_list ap) { char t[256]; int n = vsnprintf(t, sizeof t, fmt, ap); if (n > 255) n = 255; fwrite(t, 1, (size_t)n, f); return n; }
int vprintf(const char *fmt, va_list ap) { return vfprintf(stdout, fmt, ap); }
int printf(const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(stdout, fmt, ap); va_end(ap); return r; }
int fprintf(FILE *f, const char *fmt, ...) { va_list ap; va_start(ap, fmt); int r = vfprintf(f, fmt, ap); va_end(ap); return r; }
int remove(const char *n) { (void)n; return -1; }
int rename(const char *a, const char *b) { (void)a; (void)b; return -1; }
int mkdir(const char *p, int m) { (void)p; (void)m; return -1; }
int access(const char *p, int m) { (void)p; (void)m; return -1; }
void setbuf(FILE *f, char *b) { (void)f; (void)b; }

/* sscanf: %d %i %x %o %s %c, enough for doom's config parsing */
int sscanf(const char *s, const char *f, ...) {
    va_list ap; va_start(ap, f); int cnt = 0;
    for (; *f; f++) {
        if (isspace((unsigned char)*f)) { while (isspace((unsigned char)*s)) s++; continue; }
        if (*f != '%') { if (*s != *f) break; s++; continue; }
        f++;
        if (*f == 'd' || *f == 'i' || *f == 'x' || *f == 'o' || *f == 'u') {
            char *e; int neg; int base = *f == 'x' ? 16 : *f == 'o' ? 8 : *f == 'i' ? 0 : 10;
            const char *t = s; while (isspace((unsigned char)*t)) t++;
            unsigned long v = parse_num(t, &e, base, &neg);
            if (e == t) break;
            *va_arg(ap, int *) = neg ? -(int)v : (int)v; s = e; cnt++;
        } else if (*f == 's') {
            while (isspace((unsigned char)*s)) s++;
            char *d = va_arg(ap, char *); if (!*s) break;
            while (*s && !isspace((unsigned char)*s)) *d++ = *s++;
            *d = 0; cnt++;
        } else if (*f == 'c') { if (!*s) break; *va_arg(ap, char *) = *s++; cnt++; }
        else break;
    }
    va_end(ap); return cnt;
}
