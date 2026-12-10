/* ccrt.c - what ClassiCube needs from a C runtime on LeactedOS: 64-bit division and a little libm (x87). */
#include <stdint.h>
#include <stddef.h>

static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
    if (d == 0) { if (rem) *rem = 0; return 0; }
    if ((d >> 32) == 0) {                              /* divisor fits 32 bits: one or two hardware divides */
        uint32_t dd = (uint32_t)d, hi = (uint32_t)(n >> 32), lo = (uint32_t)n, q1 = 0, q0, r;
        if (hi >= dd) { q1 = hi / dd; hi %= dd; }
        __asm__("divl %4" : "=a"(q0), "=d"(r) : "a"(lo), "d"(hi), "r"(dd) : "cc");
        if (rem) *rem = r;
        return ((uint64_t)q1 << 32) | q0;
    }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        if (r >= d) { r -= d; q |= (uint64_t)1 << i; }
    }
    if (rem) *rem = r;
    return q;
}
uint64_t __udivdi3(uint64_t n, uint64_t d) { return udivmod64(n, d, 0); }
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; udivmod64(n, d, &r); return r; }
int64_t __divdi3(int64_t n, int64_t d) {
    int neg = (n < 0) ^ (d < 0);
    uint64_t q = udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, 0);
    return neg ? -(int64_t)q : (int64_t)q;
}
int64_t __moddi3(int64_t n, int64_t d) {
    uint64_t r; udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r);
    return n < 0 ? -(int64_t)r : (int64_t)r;
}

/* ---- a little libm on the x87 unit (the kernel never touches the FPU, apps may use it) ---- */
float sqrtf(float x) { float r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
double sqrt(double x) { double r; __asm__("fsqrt" : "=t"(r) : "0"(x)); return r; }
float sinf(float x) { float r; __asm__("fsin" : "=t"(r) : "0"(x)); return r; }
float cosf(float x) { float r; __asm__("fcos" : "=t"(r) : "0"(x)); return r; }
float tanf(float x) { return sinf(x) / cosf(x); }
float atan2f(float y, float x) { float r; __asm__("fpatan" : "=t"(r) : "0"(x), "u"(y) : "st(1)"); return r; }
float atanf(float x) { return atan2f(x, 1.0f); }
float fabsf(float x) { return x < 0 ? -x : x; }
float floorf(float x) { float r; unsigned short cw, n; __asm__ volatile("fnstcw %0" : "=m"(cw)); n = (cw & 0xF3FF) | 0x0400; __asm__ volatile("fldcw %0" : : "m"(n)); __asm__("frndint" : "=t"(r) : "0"(x)); __asm__ volatile("fldcw %0" : : "m"(cw)); return r; }
float ceilf(float x) { float r; unsigned short cw, n; __asm__ volatile("fnstcw %0" : "=m"(cw)); n = (cw & 0xF3FF) | 0x0800; __asm__ volatile("fldcw %0" : : "m"(n)); __asm__("frndint" : "=t"(r) : "0"(x)); __asm__ volatile("fldcw %0" : : "m"(cw)); return r; }
float log2f_(float x) { float r; __asm__("fld1; fxch; fyl2x" : "=t"(r) : "0"(x) : "st(1)"); return r; }
float logf(float x) { return log2f_(x) * 0.69314718056f; }
float expf(float x) { float r; double t = (double)x * 1.4426950408889634; double ip; __asm__("frndint" : "=t"(ip) : "0"(t)); double fr = t - ip, e; __asm__("f2xm1" : "=t"(e) : "0"(fr)); e += 1.0; __asm__("fscale" : "=t"(r) : "0"(e), "u"(ip)); return r; }
float powf(float b, float e) { if (b <= 0) return b == 0 ? (e == 0 ? 1.0f : 0.0f) : 0.0f; return expf(e * logf(b)); }
