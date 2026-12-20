/* Tiny C runtime for the Alpine VM app: memory functions, a bump allocator with two arenas, 64-bit division, no-op printing. */
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include "vmrt.h"

void *memcpy(void *d, const void *s, size_t n) { void *r = d; __asm__ volatile("cld; rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory"); return r; }
void *memmove(void *d, const void *s, size_t n) {
    uint8_t *a = d; const uint8_t *b = s;
    if (a == b || !n) return d;
    if (a < b || a >= b + n) return memcpy(d, s, n);
    while (n--) a[n] = b[n];
    return d;
}
void *memset(void *d, int c, size_t n) { void *r = d; __asm__ volatile("cld; rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory"); return r; }
int memcmp(const void *a, const void *b, size_t n) { const uint8_t *x = a, *y = b; for (size_t i = 0; i < n; i++) if (x[i] != y[i]) return x[i] - y[i]; return 0; }
size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
int strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }

/* ---- allocator: small things come from a static 2 MB heap, big things (the guest's RAM) from the huge block ---- */
static uint8_t small_heap[2u << 20] __attribute__((aligned(16)));
static uint32_t small_used;
static uint8_t *big_base; static uint32_t big_size, big_used;
void vmrt_set_big(void *base, uint32_t size) { big_base = base; big_size = size; big_used = 0; small_used = 0; }
void *malloc(size_t n) {
    n = (n + 15) & ~(size_t)15;
    if (n >= (1u << 20) && big_base) {
        big_used = (big_used + 4095) & ~4095u;
        if (n > big_size - big_used) return 0;
        void *p = big_base + big_used; big_used += n; return p;
    }
    if (n > sizeof small_heap - small_used) return 0;
    void *p = small_heap + small_used; small_used += n; return p;
}
void free(void *p) { (void)p; }                  /* nothing is ever freed: the VM is built once */
void *realloc(void *p, size_t n) {
    if (!p) return malloc(n);
    void *q = malloc(n);
    if (q) {                                      /* the old size is unknown: copy what can be there (callers only grow) */
        size_t m = n;
        uint8_t *lo = small_heap, *hi = small_heap + sizeof small_heap;
        if ((uint8_t *)p >= lo && (uint8_t *)p < hi) { size_t room = (size_t)(hi - (uint8_t *)p); if (m > room) m = room; }
        memcpy(q, p, m);
    }
    return q;
}

/* ---- 64-bit division (no libgcc) ---- */
static uint64_t udivmod64(uint64_t n, uint64_t d, uint64_t *rem) {
    if (d == 0) { if (rem) *rem = 0; return 0; }
    if ((d >> 32) == 0) {
        uint32_t dd = (uint32_t)d, hi = (uint32_t)(n >> 32), lo = (uint32_t)n, q1 = 0, q0, r;
        if (hi >= dd) { q1 = hi / dd; hi %= dd; }
        __asm__("divl %4" : "=a"(q0), "=d"(r) : "a"(lo), "d"(hi), "r"(dd) : "cc");
        if (rem) *rem = r;
        return ((uint64_t)q1 << 32) | q0;
    }
    uint64_t q = 0, r = 0;
    for (int i = 63; i >= 0; i--) {
        uint64_t top = r >> 63;                       /* the shift below would lose this bit: then r is certainly >= d */
        r = (r << 1) | ((n >> i) & 1);
        if (top || r >= d) { r -= d; q |= (uint64_t)1 << i; }
    }
    if (rem) *rem = r;
    return q;
}
uint64_t __udivmoddi4(uint64_t n, uint64_t d, uint64_t *r) { return udivmod64(n, d, r); }
uint64_t __udivdi3(uint64_t n, uint64_t d) { return udivmod64(n, d, 0); }
uint64_t __umoddi3(uint64_t n, uint64_t d) { uint64_t r; udivmod64(n, d, &r); return r; }
int64_t __divdi3(int64_t n, int64_t d) { int neg = (n < 0) ^ (d < 0); uint64_t q = udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, 0); return neg ? -(int64_t)q : (int64_t)q; }
int64_t __moddi3(int64_t n, int64_t d) { uint64_t r; udivmod64(n < 0 ? -(uint64_t)n : (uint64_t)n, d < 0 ? -(uint64_t)d : (uint64_t)d, &r); return n < 0 ? -(int64_t)r : (int64_t)r; }

/* ---- printing from the emulator core is not wanted: swallow it ---- */
void *stderr;
int printf(const char *f, ...) { (void)f; return 0; }
int fprintf(void *s, const char *f, ...) { (void)s; (void)f; return 0; }
int vprintf(const char *f, va_list ap) { (void)f; (void)ap; return 0; }
int vfprintf(void *s, const char *f, va_list ap) { (void)s; (void)f; (void)ap; return 0; }
void abort(void) { for (;;) __asm__ volatile("hlt"); }
void exit(int c) { (void)c; for (;;) __asm__ volatile("hlt"); }

/* virtio.c also contains a PCI transport; we only use MMIO, so these are never called */
int snprintf(char *b, unsigned long n, const char *f, ...) { if (n) b[0] = 0; return 0; }
void *pci_register_device(void) { return 0; }
void pci_device_set_config16(void) {}
void pci_device_set_config8(void) {}
int pci_add_capability(void) { return -1; }
void *pci_device_get_irq(void) { return 0; }
void *pci_device_get_mem_map(void) { return 0; }
void *pci_register_bar(void) { return 0; }
void *pci_device_get_dma_ptr(void) { return 0; }
