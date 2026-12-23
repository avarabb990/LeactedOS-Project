/*
 * LeactedOS XP Edition 2.0
 * Rebuilt from the original LeactedOS XP kernel binary, with fixes and upgrades.
 *
 * Hardware: x86 (32-bit), multiboot, Bochs/QEMU "std" VGA (VBE dispi), PS/2
 * keyboard + mouse, ATA PIO primary master, PIT timer, CMOS RTC, PC speaker.
 */
#include <stdint.h>
#include <stddef.h>
#include <stdarg.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t i32;
#define OS_VERSION  "v31.1"        /* every release has a number and a codename */
#define OS_CODENAME "Modern"
typedef int16_t i16;
typedef uint64_t u64;
typedef int64_t i64;

#include "sdk/lapp_load.h"      /* LAPP app format: header check + relocation */

#ifdef HOST
#include <string.h>
#else
/* freestanding libc bits the compiler may call for */
#define NOPAT __attribute__((optimize("no-tree-loop-distribute-patterns")))
/* rep movs/stos: one instruction instead of a byte loop (the desktop copies and fills megabytes every frame; this is what keeps it
 * usable when the CPU is emulated, e.g. in QEMU without KVM) */
NOPAT void *memset(void *d, int c, size_t n) {
    void *r = d; u32 w = (u8)c * 0x01010101u; size_t q = n >> 2;
    __asm__ volatile("rep stosl" : "+D"(d), "+c"(q) : "a"(w) : "memory");
    n &= 3; __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"((u8)c) : "memory");
    return r;
}
NOPAT void *memcpy(void *d, const void *s, size_t n) {
    void *r = d; size_t q = n >> 2;
    __asm__ volatile("rep movsl" : "+D"(d), "+S"(s), "+c"(q) : : "memory");
    n &= 3; __asm__ volatile("rep movsb" : "+D"(d), "+S"(s), "+c"(n) : : "memory");
    return r;
}
NOPAT void *memmove(void *d, const void *s, size_t n) {
    u8 *p = d; const u8 *q = s;
    if (p < q && (size_t)(q - p) >= 4) return memcpy(d, s, n);          /* forward copy, words never overlap themselves */
    if (p < q) { while (n--) *p++ = *q++; }
    else { p += n; q += n; while (n--) *--p = *--q; }
    return d;
}
NOPAT int memcmp(const void *a, const void *b, size_t n) {
    const u8 *p = a, *q = b;
    while (n--) { if (*p != *q) return *p - *q; p++; q++; }
    return 0;
}
NOPAT size_t strlen(const char *s) { size_t n = 0; while (s[n]) n++; return n; }
#endif

#include "font.h"
#include "sintab.h"
#include "logo.h"

/* ------------------------------------------------------------------ */
/* Port I/O                                                            */
/* ------------------------------------------------------------------ */
#ifndef HOST
static inline void outb(u16 p, u8 v) { __asm__ volatile("outb %0,%1" ::"a"(v), "Nd"(p)); }
static inline u8 inb(u16 p) { u8 v; __asm__ volatile("inb %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outw(u16 p, u16 v) { __asm__ volatile("outw %0,%1" ::"a"(v), "Nd"(p)); }
static inline u16 inw(u16 p) { u16 v; __asm__ volatile("inw %1,%0" : "=a"(v) : "Nd"(p)); return v; }
static inline void outl(u16 p, u32 v) { __asm__ volatile("outl %0,%1" ::"a"(v), "Nd"(p)); }
static inline u32 inl(u16 p) { u32 v; __asm__ volatile("inl %1,%0" : "=a"(v) : "Nd"(p)); return v; }
#else
/* host tests: a fake PCI bus and sound card can hook the port space (null = nothing there) */
static u32 (*host_io_in)(u16 port, int size); static void (*host_io_out)(u16 port, int size, u32 v);
static inline void outb(u16 p, u8 v) { if (host_io_out) host_io_out(p, 1, v); }
static inline u8 inb(u16 p) { return host_io_in ? (u8)host_io_in(p, 1) : 0; }
static inline void outw(u16 p, u16 v) { if (host_io_out) host_io_out(p, 2, v); }
static inline u16 inw(u16 p) { return host_io_in ? (u16)host_io_in(p, 2) : 0; }
static inline void outl(u16 p, u32 v) { if (host_io_out) host_io_out(p, 4, v); }
static inline u32 inl(u16 p) { return host_io_in ? host_io_in(p, 4) : 0; }
#endif

/* ------------------------------------------------------------------ */
/* Small string / format helpers                                       */
/* ------------------------------------------------------------------ */
static int kstrcmp(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}
static void kstrcpy(char *d, const char *s, int max) {
    int i = 0;
    while (s[i] && i < max - 1) { d[i] = s[i]; i++; }
    d[i] = 0;
}
static char kupper(char c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static char klower(char c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

static int kvsnprintf(char *b, int n, const char *f, va_list ap) {
    int o = 0;
#define PUT(c) do { if (o < n - 1) b[o] = (c); o++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int zero = 0, wd = 0, left = 0;
        if (*f == '-') { left = 1; f++; }
        if (*f == '0') { zero = 1; f++; }
        if (*f == '*') { wd = va_arg(ap, int); if (wd < 0) wd = 0; f++; }
        else while (*f >= '0' && *f <= '9') { wd = wd * 10 + (*f - '0'); f++; }
        char tmp[16]; int tl = 0;
        switch (*f) {
        case 'd': case 'u': case 'x': {
            u32 u; int neg = 0;
            if (*f == 'd') { i32 v = va_arg(ap, i32); if (v < 0) { neg = 1; u = (u32)0 - (u32)v; } else u = (u32)v; }
            else u = va_arg(ap, u32);
            u32 base = (*f == 'x') ? 16 : 10;
            if (u == 0) tmp[tl++] = '0';
            while (u) { tmp[tl++] = "0123456789abcdef"[u % base]; u /= base; }
            if (neg) tmp[tl++] = '-';
            for (int i = tl; i < wd; i++) PUT(zero ? '0' : ' ');
            while (tl) PUT(tmp[--tl]);
            break;
        }
        case 's': { const char *s = va_arg(ap, const char *); if (!s) s = "(null)";
            int l = 0; while (s[l]) l++;
            if (!left) for (int i = l; i < wd; i++) PUT(' ');
            while (*s) { PUT(*s); s++; }
            if (left) for (int i = l; i < wd; i++) PUT(' ');
            break; }
        case 'c': PUT((char)va_arg(ap, int)); break;
        case '%': PUT('%'); break;
        default: PUT('?'); break;
        }
    }
    if (n > 0) b[o < n ? o : n - 1] = 0;
    return o;
#undef PUT
}
static int ksnprintf(char *b, int n, const char *f, ...) {
    va_list ap; va_start(ap, f);
    int r = kvsnprintf(b, n, f, ap);
    va_end(ap);
    return r;
}

/* ------------------------------------------------------------------ */
/* Global state                                                        */
/* ------------------------------------------------------------------ */
#define MAXW 1280         /* biggest screen we can use */
#define MAXH 1024
static int W = 640, H = 480;   /* current screen size (changed in Settings) */
#define TB_H 28          /* taskbar height */

static u32 back[MAXW * MAXH];  /* double buffer (rows are W pixels apart) */
static u32 bgimg[MAXW * MAXH]; /* pre-rendered wallpaper */
static volatile u32 *lfb;
static volatile u32 ticks;          /* 100 Hz */
static u32 mem_kb;
static int boot_via_multiboot;

#define RGB(r, g, b) (((r) << 16) | ((g) << 8) | (b))

/* ------------------------------------------------------------------ */
/* Interrupts: PIT timer so we can sleep with HLT instead of spinning  */
/* ------------------------------------------------------------------ */
struct idt_entry { u16 lo; u16 sel; u8 zero; u8 flags; u16 hi; } __attribute__((packed));
struct idt_ptr { u16 limit; u32 base; } __attribute__((packed));
static struct idt_entry idt[256];
extern void irq0_stub(void);

void timer_irq(void) {
    ticks++;
    outb(0x20, 0x20);
}

#ifndef HOST
extern void (*const exc_table[32])(void);
#endif
static void idt_set(int n, void (*fn)(void)) {
    u16 cs = 0x08;
#ifndef HOST
    __asm__ volatile("mov %%cs,%0" : "=r"(cs));
#endif
    u32 a = (u32)(uintptr_t)fn;
    idt[n].lo = a & 0xFFFF; idt[n].hi = a >> 16;
    idt[n].sel = cs; idt[n].zero = 0; idt[n].flags = 0x8E;
}

static void irq_init(void) {
#ifndef HOST
    /* remap PIC: IRQ0-7 -> 0x20.., IRQ8-15 -> 0x28.. ; only IRQ0 (timer) enabled.
       Keyboard and mouse are polled, so their IRQs stay masked. */
    outb(0x20, 0x11); outb(0xA0, 0x11);
    outb(0x21, 0x20); outb(0xA1, 0x28);
    outb(0x21, 0x04); outb(0xA1, 0x02);
    outb(0x21, 0x01); outb(0xA1, 0x01);
    outb(0x21, 0xFE); outb(0xA1, 0xFF);
    /* PIT channel 0, 100 Hz */
    outb(0x43, 0x36);
    outb(0x40, 11932 & 0xFF); outb(0x40, 11932 >> 8);
    for (int n = 0; n < 32; n++) idt_set(n, exc_table[n]);
    idt_set(0x20, irq0_stub);
    struct idt_ptr p = { sizeof(idt) - 1, (u32)(uintptr_t)idt };
    __asm__ volatile("lidt %0" ::"m"(p));
    __asm__ volatile("sti");
#endif
}

static void wait_tick(void) {
#ifndef HOST
    __asm__ volatile("hlt");
#endif
}
static void sleep_ticks(u32 n) {
#ifdef HOST
    (void)n;
#else
    u32 t = ticks + n;
    while ((i32)(ticks - t) < 0) wait_tick();
#endif
}

/* ------------------------------------------------------------------ */
/* PC speaker                                                          */
/* ------------------------------------------------------------------ */
static void beep(u32 hz, u32 ms) {
    if (hz < 20) hz = 20;
    if (hz > 20000) hz = 20000;
    u32 d = 1193180 / hz;
    outb(0x43, 0xB6);
    outb(0x42, d & 0xFF); outb(0x42, (d >> 8) & 0xFF);
    outb(0x61, inb(0x61) | 3);
    sleep_ticks(ms / 10 + 1);
    outb(0x61, inb(0x61) & ~3);
}

/* ------------------------------------------------------------------ */
/* CMOS real-time clock                                                */
/* ------------------------------------------------------------------ */
struct rtc { int h, m, s, d, mo, y; };
static u8 cmos(u8 r) { outb(0x70, r); return inb(0x71); }
static void rtc_read(struct rtc *t) {
#ifdef HOST
    t->h = 17; t->m = 32; t->s = 5; t->d = 18; t->mo = 11; t->y = 2026;
    return;
#else
    int guard = 100000;
    while ((cmos(0x0A) & 0x80) && guard--) ;
    u8 s = cmos(0), m = cmos(2), h = cmos(4), d = cmos(7), mo = cmos(8), y = cmos(9), b = cmos(0x0B);
    int pm = h & 0x80; h &= 0x7F;
    if (!(b & 4)) {
        s = (s & 15) + (s >> 4) * 10; m = (m & 15) + (m >> 4) * 10; h = (h & 15) + (h >> 4) * 10;
        d = (d & 15) + (d >> 4) * 10; mo = (mo & 15) + (mo >> 4) * 10; y = (y & 15) + (y >> 4) * 10;
    }
    if (!(b & 2) && pm) { h = (h % 12) + 12; }
    t->s = s; t->m = m; t->h = h % 24; t->d = d; t->mo = mo; t->y = 2000 + y;
#endif
}

/* ------------------------------------------------------------------ */
/* Graphics                                                            */
/* ------------------------------------------------------------------ */
static int clx0 = 0, cly0 = 0, clx1 = 640, cly1 = 480;
static void clip_set(int x, int y, int w, int h) {
    clx0 = x < 0 ? 0 : x; cly0 = y < 0 ? 0 : y;
    clx1 = x + w > W ? W : x + w; cly1 = y + h > H ? H : y + h;
}
static void clip_reset(void) { clx0 = 0; cly0 = 0; clx1 = W; cly1 = H; }

static inline void pset(int x, int y, u32 c) {
    if (x >= clx0 && x < clx1 && y >= cly0 && y < cly1) back[y * W + x] = c;
}
static void rect(int x, int y, int w, int h, u32 c) {
    int x0 = x < clx0 ? clx0 : x, y0 = y < cly0 ? cly0 : y;
    int x1 = x + w > clx1 ? clx1 : x + w, y1 = y + h > cly1 ? cly1 : y + h;
    int n = x1 - x0;
    if (n <= 0) return;
    for (int j = y0; j < y1; j++) {
        u32 *row = &back[j * W + x0];
#ifndef HOST
        if (n > 6) { u32 *d = row; int k = n; __asm__ volatile("rep stosl" : "+D"(d), "+c"(k) : "a"(c) : "memory"); continue; }
#endif
        for (int i = 0; i < n; i++) row[i] = c;
    }
}
static void frame(int x, int y, int w, int h, u32 c) {
    rect(x, y, w, 1, c); rect(x, y + h - 1, w, 1, c);
    rect(x, y, 1, h, c); rect(x + w - 1, y, 1, h, c);
}
static u32 mix(u32 a, u32 b, int t, int max) {
    int ar = (a >> 16) & 255, ag = (a >> 8) & 255, ab = a & 255;
    int br = (b >> 16) & 255, bg = (b >> 8) & 255, bb = b & 255;
    int r = ar + (br - ar) * t / max, g = ag + (bg - ag) * t / max, bl = ab + (bb - ab) * t / max;
    return RGB(r, g, bl);
}
static void gradient_v(int x, int y, int w, int h, u32 c1, u32 c2) {
    for (int j = 0; j < h; j++) rect(x, y + j, w, 1, mix(c1, c2, j, h > 1 ? h - 1 : 1));
}
static void line(int x0, int y0, int x1, int y1, u32 c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy;
    for (;;) {
        pset(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}
static u32 isqrt32(u32 n) {                       /* floor(sqrt(n)), 16 steps */
    u32 r = 0, b = 1u << 30;
    while (b > n) b >>= 2;
    while (b) { if (n >= r + b) { n -= r + b; r = (r >> 1) + b; } else r >>= 1; b >>= 2; }
    return r;
}
static int isqrt(int n) { return n <= 0 ? 0 : (int)isqrt32((u32)n); }
static void fill_circle(int cx, int cy, int r, u32 c) {
    for (int dy = -r; dy <= r; dy++) { int dx = isqrt(r * r - dy * dy); rect(cx - dx, cy + dy, 2 * dx + 1, 1, c); }
}

/* ---- smooth (anti-aliased) shapes ----------------------------------------------------------------------------------
 * Integer maths only.  A pixel on the edge gets the shape colour blended with what is already there, by how much of the
 * pixel the shape covers (16 steps).  Work is only done on the edge pixels; the inside is filled with the fast rect().
 * Distances are kept in half pixels: a circle of radius r has R2 = 2r+1 around a pixel centre; the round corner of a
 * rounded rectangle has R2 = 2r around the corner point between four pixels. */
static int aa_alpha = 255;                                   /* 0..255: how opaque the smooth shapes are (LModern uses this for glass) */
static void aa_px(int x, int y, u32 c, int a16) {            /* a16: 0..16 coverage */
    if (a16 <= 0 || x < clx0 || x >= clx1 || y < cly0 || y >= cly1) return;
    if (aa_alpha < 255) a16 = a16 * aa_alpha / 255;
    if (a16 <= 0) return;
    u32 *d = &back[y * W + x];
    if (a16 >= 16) { *d = c; return; }
    u32 b = *d;
    int r = (((b >> 16) & 255) * (16 - a16) + ((c >> 16) & 255) * a16) >> 4;
    int g = (((b >> 8) & 255) * (16 - a16) + ((c >> 8) & 255) * a16) >> 4;
    int bl = ((b & 255) * (16 - a16) + (c & 255) * a16) >> 4;
    *d = RGB(r, g, bl);
}
/* One row of a disc: pixel k (0,1,2.. away from the centre line) has the offset 2k+off half pixels.  Gives the last fully covered
 * k (kf, -1 if none) and the first k that is not covered at all (kz). */
static void aa_row(int R2, int dy2, int off, int *kf, int *kz) {
    int rf = (R2 - 1) * (R2 - 1) - dy2 * dy2, rz = (R2 + 1) * (R2 + 1) - dy2 * dy2;
    int f = -1, z = 0;
    if (rf >= 0) { int sq = (int)isqrt32((u32)rf); f = sq - off >= 0 ? (sq - off) / 2 : -1; }
    if (rz > 0) { int sq = (int)isqrt32((u32)(rz - 1)) + 1; z = (sq - off + 1) / 2; if (z < 0) z = 0; }       /* smallest k with (2k+off)^2 >= rz */
    *kf = f; *kz = z;
}
static int aa_cov(int R2, int dy2, int off, int k, int kf, int kz) {      /* coverage 0..16 of pixel k */
    if (k <= kf) return 16;
    if (k >= kz) return 0;
    int dx2 = 2 * k + off;
    int d16 = (int)isqrt32((u32)(256 * (dx2 * dx2 + dy2 * dy2)));         /* distance in 1/16 half pixels */
    int a = (16 * (R2 + 1) - d16) / 2;
    return a < 0 ? 0 : a > 16 ? 16 : a;
}
static void aa_rect(int x, int y, int w, int h, u32 c) {               /* solid part: the fast fill, or blended when the shapes are translucent */
    if (aa_alpha >= 255) { rect(x, y, w, h, c); return; }
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) aa_px(x + i, y + j, c, 16);
}
static void fill_circle_aa(int cx, int cy, int r, u32 c) {
    if (r < 0) return;
    int R2 = 2 * r + 1;
    for (int dy = -r; dy <= r; dy++) {
        int kf, kz; aa_row(R2, 2 * dy, 0, &kf, &kz);
        if (kf >= 0) aa_rect(cx - kf, cy + dy, 2 * kf + 1, 1, c);
        for (int k = kf + 1; k < kz; k++) {
            int a = aa_cov(R2, 2 * dy, 0, k, kf, kz);
            aa_px(cx - k, cy + dy, c, a); aa_px(cx + k, cy + dy, c, a);
        }
    }
}
static void ring_circle_aa(int cx, int cy, int r, int t, u32 c) {          /* outline: t pixels thick, inside the radius r */
    if (r < 0 || t <= 0) return;
    if (t > r) { fill_circle_aa(cx, cy, r, c); return; }
    int Ro = 2 * r + 1, Ri = 2 * (r - t) + 1;
    for (int dy = -r; dy <= r; dy++) {
        int kfo, kzo, kfi, kzi;
        aa_row(Ro, 2 * dy, 0, &kfo, &kzo);
        aa_row(Ri, 2 * dy, 0, &kfi, &kzi);
        int k = kfi + 1;                                                    /* everything up to kfi is the hole */
        while (k < kzo) {
            if (k >= kzi && k <= kfo) {                                      /* solid part of the ring */
                int e = kfo; if (k == 0) { aa_rect(cx, cy + dy, 1, 1, c); k = 1; }
                if (k <= e) { aa_rect(cx - e, cy + dy, e - k + 1, 1, c); aa_rect(cx + k, cy + dy, e - k + 1, 1, c); }
                k = e + 1; continue;
            }
            int a = aa_cov(Ro, 2 * dy, 0, k, kfo, kzo) - aa_cov(Ri, 2 * dy, 0, k, kfi, kzi);
            if (a > 0) { aa_px(cx - k, cy + dy, c, a); if (k) aa_px(cx + k, cy + dy, c, a); }
            k++;
        }
    }
}
/* rounded rectangle: filled (t == 0) or an outline of thickness t */
static void rrect_aa(int x, int y, int w, int h, int r, int t, u32 c) {
    if (w <= 0 || h <= 0) return;
    int m = (w < h ? w : h) / 2;
    if (r > m) r = m;
    if (r < 0) r = 0;
    if (t < 0) t = 0;
    if (t > m) t = m;
    if (t >= m && t > 0) t = 0;                                              /* thicker than half the size: it is solid */
    if (t == 0 && r == 0) { aa_rect(x, y, w, h, c); return; }
    int Ro = 2 * r, Ri = r > t ? 2 * (r - t) : 0;
    for (int j = y; j < y + h; j++) {
        int top = j < y + r, bot = j >= y + h - r;
        int inband = top || bot;
        int dy2 = top ? 2 * (y + r - j) - 1 : 2 * (j - (y + h - r)) + 1;
        int edge = (j - y < t) || (y + h - 1 - j < t);                        /* a full-width strip of the outline */
        if (!inband) {
            if (t == 0 || edge) aa_rect(x, j, w, 1, c);
            else { aa_rect(x, j, t, 1, c); aa_rect(x + w - t, j, t, 1, c); }
            continue;
        }
        int kfo, kzo; aa_row(Ro, dy2, 1, &kfo, &kzo);
        if (kzo > r) kzo = r;
        if (kfo >= r) kfo = r - 1;
        if (t == 0) {
            int a0 = x + r - 1 - kfo, a1 = x + w - r + kfo;                    /* solid span between the two corners' full pixels */
            aa_rect(a0, j, a1 - a0 + 1, 1, c);
            for (int k = kfo + 1; k < kzo; k++) {
                int a = aa_cov(Ro, dy2, 1, k, kfo, kzo);
                aa_px(x + r - 1 - k, j, c, a); aa_px(x + w - r + k, j, c, a);
            }
            continue;
        }
        if (edge) aa_rect(x + r, j, w - 2 * r, 1, c);                           /* the straight part between the corners */
        int kfi = -1, kzi = 0;
        if (Ri > 0) { aa_row(Ri, dy2, 1, &kfi, &kzi); if (kfi >= r) kfi = r - 1; }
        int k = kfi + 1;
        while (k < kzo) {
            if (k >= kzi && k <= kfo) {
                int e = kfo;
                aa_rect(x + r - 1 - e, j, e - k + 1, 1, c); aa_rect(x + w - r + k, j, e - k + 1, 1, c);
                k = e + 1; continue;
            }
            int a = aa_cov(Ro, dy2, 1, k, kfo, kzo) - (Ri > 0 ? aa_cov(Ri, dy2, 1, k, kfi, kzi) : 0);
            if (a > 0) { aa_px(x + r - 1 - k, j, c, a); aa_px(x + w - r + k, j, c, a); }
            k++;
        }
    }
}
static void line_aa(int x0, int y0, int x1, int y1, u32 c) {                 /* Wu's line, 1 pixel wide */
    int steep = (y1 > y0 ? y1 - y0 : y0 - y1) > (x1 > x0 ? x1 - x0 : x0 - x1);
    if (steep) { int t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; }
    int dx = x1 - x0, dy = y1 - y0;
    int grad = dx ? (dy * 256) / dx : 0, yy = y0 * 256 + 128;                  /* the line passes y*256+128 at the pixel centre */
    for (int x = x0; x <= x1; x++, yy += grad) {
        int yi = (yy - 128) >> 8, fr = ((yy - 128) & 255) >> 4;                 /* fr: 0..15 sixteenths below yi */
        if (steep) { aa_px(yi, x, c, 16 - fr); aa_px(yi + 1, x, c, fr); }
        else       { aa_px(x, yi, c, 16 - fr); aa_px(x, yi + 1, c, fr); }
    }
}
static void draw_char_s(int x, int y, char ch, u32 c, int s) {
    if ((u8)ch < 32 || (u8)ch > 127) ch = '?';
    const u8 *g = font8[ch - 32];
    for (int r = 0; r < 8; r++)
        for (int b = 0; b < 8; b++)
            if (g[r] & (0x80 >> b)) {
                if (s == 1) pset(x + b, y + r, c); else rect(x + b * s, y + r * s, s, s, c);
            }
}
static void draw_char(int x, int y, char ch, u32 c) { draw_char_s(x, y, ch, c, 1); }
static int draw_str_s(int x, int y, const char *s, u32 c, int sc) {
    for (; *s; s++, x += 8 * sc) draw_char_s(x, y, *s, c, sc);
    return x;
}
static int draw_str(int x, int y, const char *s, u32 c) { return draw_str_s(x, y, s, c, 1); }
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void draw_str_c(int cx, int y, const char *s, u32 c) { draw_str(cx - slen(s) * 4, y, s, c); }
static void blit_argb(int x, int y, int w, int h, const u32 *src) {
    for (int j = 0; j < h; j++) {
        int py = y + j;
        if (py < cly0 || py >= cly1) continue;
        for (int i = 0; i < w; i++) {
            int px = x + i;
            if (px < clx0 || px >= clx1) continue;
            u32 v = src[j * w + i], a = v >> 24;
            if (!a) continue;
            if (a == 255) { back[py * W + px] = v & 0xFFFFFF; continue; }
            u32 d = back[py * W + px];
            u32 r = (((v >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
            u32 g = (((v >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
            u32 b = ((v & 255) * a + (d & 255) * (255 - a)) / 255;
            back[py * W + px] = (r << 16) | (g << 8) | b;
        }
    }
}
static void blit_scaled(int x, int y, int dw, int dh, const u32 *src, int sw, int sh) {   /* nearest neighbour, opaque 0xRRGGBB */
    if (dw < 1 || dh < 1 || sw < 1 || sh < 1 || dw > 2048 || dh > 2048 || sw > 2048 || sh > 2048) return;
    u32 xs = ((u32)sw << 16) / (u32)dw, ys = ((u32)sh << 16) / (u32)dh;
    int i0 = x < clx0 ? clx0 - x : 0, i1 = x + dw > clx1 ? clx1 - x : dw;
    if (i0 >= i1) return;
    for (int j = 0; j < dh; j++) {
        int py = y + j;
        if (py < cly0 || py >= cly1) continue;
        const u32 *row = src + (int)(((u32)j * ys) >> 16) * sw;
        u32 *o = back + py * W + x;
        u32 sx = (u32)i0 * xs;
        for (int i = i0; i < i1; i++, sx += xs) o[i] = row[sx >> 16] & 0xFFFFFF;
    }
}
static void drawf(int x, int y, u32 c, const char *f, ...) {
    char b[96]; va_list ap; va_start(ap, f); kvsnprintf(b, sizeof b, f, ap); va_end(ap);
    draw_str(x, y, b, c);
}

/* XP-ish palette */
/* ---- themes ---- */
struct theme {
    const char *name, *menu_title, *blurb;
    u32 face;
    u32 ta1, ta2, ti1, ti2;            /* title bar gradient: active / inactive */
    u32 frame_a, frame_i;
    u32 txt_a, txt_i;
    u32 menu_bg, menu_fg, menu_hl, menu_hl_fg, menu_h1, menu_h2, menu_edge;
};
enum { TH_XP, TH_UNITY, TH_KDE, TH_LMODERN, N_THEMES };
static const struct theme themes[N_THEMES] = {
    { "Windows XP", "LeactedOS XP", "Blue title bars, green Start",
      RGB(236, 233, 216),
      RGB(58, 129, 243), RGB(0, 88, 230), RGB(157, 180, 232), RGB(122, 150, 223),
      RGB(8, 49, 217), RGB(122, 150, 223), RGB(255, 255, 255), RGB(220, 228, 248),
      RGB(255, 255, 255), RGB(0, 0, 0), RGB(49, 106, 197), RGB(255, 255, 255), RGB(30, 90, 210), RGB(60, 130, 245), RGB(8, 49, 217) },
    { "Ubuntu Unity", "Dash", "Dark panel and left launcher",
      RGB(242, 241, 240),
      RGB(74, 73, 69), RGB(52, 51, 47), RGB(92, 91, 86), RGB(72, 71, 67),
      RGB(52, 51, 47), RGB(72, 71, 67), RGB(223, 219, 210), RGB(150, 147, 140),
      RGB(44, 40, 38), RGB(235, 232, 228), RGB(221, 72, 20), RGB(255, 255, 255), RGB(94, 40, 76), RGB(60, 24, 50), RGB(20, 12, 18) },
    { "KDE Classic", "K Menu", "Blue-gray panel, K menu",
      RGB(238, 238, 238),
      RGB(116, 164, 224), RGB(68, 118, 198), RGB(196, 204, 216), RGB(170, 180, 196),
      RGB(60, 96, 160), RGB(150, 160, 178), RGB(255, 255, 255), RGB(90, 100, 120),
      RGB(244, 244, 246), RGB(20, 20, 30), RGB(60, 110, 190), RGB(255, 255, 255), RGB(92, 142, 210), RGB(50, 100, 180), RGB(60, 96, 160) },
    { "LModern", "Applications", "Light, flat, XFCE style",
      RGB(240, 240, 240),
      RGB(238, 240, 243), RGB(222, 225, 230), RGB(247, 247, 248), RGB(239, 240, 242),
      RGB(168, 174, 184), RGB(204, 207, 212), RGB(46, 52, 54), RGB(140, 146, 152),
      RGB(250, 250, 250), RGB(46, 52, 54), RGB(82, 148, 226), RGB(255, 255, 255), RGB(236, 238, 241), RGB(236, 238, 241), RGB(200, 204, 210) },
};
/* ---- screen size (Bochs/QEMU VBE registers: any of these modes can be switched to at run time) ---- */
static void theme_apply(int id);
static const short scr_modes[][2] = { {640, 480}, {800, 600}, {1024, 768}, {1280, 1024} };
#define N_MODES 4
static int scr_mode;
static void set_mode(int idx);
static int th_id;
static const struct theme *th = &themes[0];
static int show_icons = 1;
static int term_color_idx;
#define C_FACE   (th->face)
#define C_LIGHT  RGB(255, 255, 255)
#define C_DARK   RGB(113, 111, 100)
#define C_BLACK  RGB(0, 0, 0)
#define C_TITLE1 RGB(0, 88, 230)
#define C_TITLE2 RGB(58, 129, 243)
#define C_FRAME  RGB(8, 49, 217)
#define C_TEXT   RGB(0, 0, 0)

static void bevel(int x, int y, int w, int h, int pressed) {
    rect(x, y, w, h, C_FACE);
    u32 a = pressed ? C_DARK : C_LIGHT, b = pressed ? C_LIGHT : C_DARK;
    rect(x, y, w, 1, a); rect(x, y, 1, h, a);
    rect(x, y + h - 1, w, 1, b); rect(x + w - 1, y, 1, h, b);
}
static void button(int x, int y, int w, int h, const char *label, int pressed) {
    bevel(x, y, w, h, pressed);
    draw_str(x + (w - slen(label) * 8) / 2 + pressed, y + (h - 8) / 2 + pressed, label, C_TEXT);
}
static int inrect(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

static void flip(void) {
#ifndef HOST
    u32 n = W * H;
    const u32 *src = back; volatile u32 *dst = lfb;
    __asm__ volatile("rep movsl" : "+S"(src), "+D"(dst), "+c"(n) : : "memory");
#endif
}

/* ------------------------------------------------------------------ */
/* Video mode (Bochs / QEMU std VGA, VirtualBox VBoxVGA)               */
/* ------------------------------------------------------------------ */
static void vbe_write(u16 idx, u16 val) { outw(0x1CE, idx); outw(0x1CF, val); }
static u16 vbe_read(u16 idx) { outw(0x1CE, idx); return inw(0x1CF); }

static u32 pci_read(int bus, int dev, int fn, int off) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    return inl(0xCFC);
}

/* ------------------------------------------------------------------ */
/* Network card: Realtek RTL8139 (qemu ... -nic user,model=rtl8139)    */
/* ------------------------------------------------------------------ */
static int nic_send(const u8 *f, int n);
static int nic_recv(u8 *b, int max);
static u32 net_ms(void);
static u32 net_rand(void);
static u64 net_now(void);
#include "net.h"
#include "js.h"

static void pci_write(int bus, int dev, int fn, int off, u32 v) {
    outl(0xCF8, 0x80000000u | (bus << 16) | (dev << 11) | (fn << 8) | (off & 0xFC));
    outl(0xCFC, v);
}
#include "audio.h"
static u32 net_rng = 0x2545F491u;
static u32 net_rand(void) {
    net_rng ^= ticks * 2654435761u + 0x9E3779B9u;
    net_rng ^= net_rng << 13; net_rng ^= net_rng >> 17; net_rng ^= net_rng << 5;
    return net_rng;
}
static u32 net_ms(void) { return ticks * 10u; }
static u64 net_now(void) {                     /* UTC as YYYYMMDDhhmmss for certificate dates, 0 when the clock looks unset */
    struct rtc t; rtc_read(&t);
    if (t.y < 2024 || t.y > 2100 || t.mo < 1 || t.mo > 12) return 0;
    return ((((u64)t.y * 100 + (u64)t.mo) * 100 + (u64)t.d) * 100 + (u64)t.h) * 10000 + (u64)t.m * 100 + (u64)t.s;
}

#ifdef HOST
static int host_nic_send(const u8 *f, int n);
static int host_nic_recv(u8 *b, int max);
static int host_nic_on;
static int nic_init(void) {
    static const u8 m[6] = { 0x52, 0x54, 0x00, 0x12, 0x34, 0x56 };
    if (!host_nic_on) return 0;
    memcpy(net_mac, m, 6);
    return 1;
}
static int nic_send(const u8 *f, int n) { return host_nic_send(f, n); }
static int nic_recv(u8 *b, int max) { return host_nic_recv(b, max); }
#else
#define RTL_RXLEN 8192
static u16 rtl_io;
static u8 rtl_rx[RTL_RXLEN + 16 + 2048] __attribute__((aligned(16)));
static u8 rtl_tx[4][2048] __attribute__((aligned(16)));
static u32 rtl_off;
static int rtl_txd, rtl_txbusy[4];
static void rtl_rx_setup(void) {
    outb(rtl_io + 0x37, 0x04);                               /* receiver off, transmitter on */
    outl(rtl_io + 0x30, (u32)(unsigned long)rtl_rx);
    outw(rtl_io + 0x3C, 0);                                  /* no interrupts: we poll */
    outl(rtl_io + 0x44, 0x8F);                               /* accept broadcast, multicast, ours; WRAP */
    outb(rtl_io + 0x37, 0x0C);
    rtl_off = 0;
}
static int nic_init(void) {
    for (int bus = 0; bus < 2; bus++)
        for (int dev = 0; dev < 32; dev++) {
            if (pci_read(bus, dev, 0, 0) != 0x813910ECu) continue;
            u32 bar = pci_read(bus, dev, 0, 0x10);
            if (!(bar & 1)) continue;
            rtl_io = (u16)(bar & ~3u);
            pci_write(bus, dev, 0, 4, pci_read(bus, dev, 0, 4) | 7);      /* I/O, memory, bus master */
            outb(rtl_io + 0x52, 0);                                       /* power on */
            outb(rtl_io + 0x37, 0x10);                                    /* reset */
            for (int i = 0; i < 200000 && (inb(rtl_io + 0x37) & 0x10); i++) { }
            for (int i = 0; i < 6; i++) net_mac[i] = inb(rtl_io + i);
            rtl_rx_setup();
            return 1;
        }
    return 0;
}
static int nic_recv(u8 *buf, int max) {
    if (!rtl_io || (inb(rtl_io + 0x37) & 1)) return 0;               /* receive buffer empty */
    const u8 *h = rtl_rx + rtl_off;
    u32 st = (u32)h[0] | (u32)h[1] << 8 | (u32)h[2] << 16 | (u32)h[3] << 24;
    int len = (int)(st >> 16);
    if (!(st & 1) || len < 18 || len > 1800) { rtl_rx_setup(); return 0; }   /* damaged: start over */
    int n = len - 4;                                                  /* drop the CRC */
    if (n > max) n = max;
    memcpy(buf, h + 4, (size_t)n);
    rtl_off = (rtl_off + (u32)len + 4 + 3) & ~3u;
    outw(rtl_io + 0x38, (u16)(rtl_off - 16));
    rtl_off %= RTL_RXLEN;
    return n;
}
static int nic_send(const u8 *f, int n) {
    if (!rtl_io || n > 1792) return -1;
    int d = rtl_txd;
    if (rtl_txbusy[d]) { for (int i = 0; i < 200000 && !(inl(rtl_io + 0x10 + 4 * d) & 0x2000); i++) { } rtl_txbusy[d] = 0; }
    memcpy(rtl_tx[d], f, (size_t)n);
    outl(rtl_io + 0x20 + 4 * d, (u32)(unsigned long)rtl_tx[d]);
    outl(rtl_io + 0x10 + 4 * d, (u32)(n < 60 ? 60 : n));
    rtl_txbusy[d] = 1;
    rtl_txd = (d + 1) & 3;
    return n;
}
#endif
static void net_init(void) {
    net_have_nic = nic_init();
    http_tcp_up = net_have_nic;
    http_proxy_on = 0;                                      /* https:// uses the built-in TLS; `proxy on` still sends it through tools/leact-gateway.py */
    if (net_have_nic) dhcp_start();
}

static void text_fatal(const char *msg) {
#ifndef HOST
    volatile u16 *v = (volatile u16 *)0xB8000;
    for (int i = 0; i < 80 * 25; i++) v[i] = 0x1F20;
    for (int i = 0; msg[i]; i++) v[i] = 0x1F00 | (u8)msg[i];
    for (;;) __asm__ volatile("cli; hlt");
#else
    (void)msg;
#endif
}
static void video_init(void) {
    u32 base = 0;
    for (int bus = 0; bus < 2 && !base; bus++)
        for (int dev = 0; dev < 32; dev++) {
            u32 id = pci_read(bus, dev, 0, 0);
            if (id == 0x11111234u || id == 0xBEEF80EEu) {
                u32 bar = pci_read(bus, dev, 0, 0x10);
                if (!(bar & 1)) { base = bar & ~0xFu; break; }
            }
        }
    if (!base) {
        /* No PCI match: if the VBE registers answer, assume the classic address. */
        if (vbe_read(0) >= 0xB0C0) base = 0xFD000000u;
        else text_fatal("LeactedOS XP needs a Bochs/QEMU standard VGA adapter (qemu -vga std).");
    }
    lfb = (volatile u32 *)(uintptr_t)base;
    vbe_write(4, 0);          /* disable */
    vbe_write(1, W);          /* xres */
    vbe_write(2, H);          /* yres */
    vbe_write(3, 32);         /* bpp */
    vbe_write(6, W);          /* virt width */
    vbe_write(7, H);          /* virt height */
    vbe_write(8, 0); vbe_write(9, 0);
    vbe_write(4, 0x41);       /* enable + LFB */
}

/* ------------------------------------------------------------------ */
/* PS/2 keyboard + mouse (polled)                                      */
/* ------------------------------------------------------------------ */
#define K_UP    0x100
#define K_DOWN  0x101
#define K_LEFT  0x102
#define K_RIGHT 0x103
#define K_DEL   0x104
#define K_PGUP  0x105
#define K_PGDN  0x106
#define K_HOME  0x107
#define K_END   0x108
#define K_ESC   27

static const char sc_lo[] = "\0\x1b" "1234567890-=" "\b\t" "qwertyuiop[]" "\n\0" "asdfghjkl;'`" "\0\\" "zxcvbnm,./" "\0*\0 ";
static const char sc_hi[] = "\0\x1b" "!@#$%^&*()_+" "\b\t" "QWERTYUIOP{}" "\n\0" "ASDFGHJKL:\"~" "\0|" "ZXCVBNM<>?" "\0*\0 ";

static int kq[64], kq_h, kq_t;
static int k_shift, k_ctrl, k_caps, k_ext;
static u8 kheld[256];                  /* 1 while a key is down: scancode, +128 for the grey (E0) keys */

static void kq_push(int k) {
    int n = (kq_t + 1) & 63;
    if (n != kq_h) { kq[kq_t] = k; kq_t = n; }
}
static int kq_pop(void) {
    if (kq_h == kq_t) return 0;
    int k = kq[kq_h]; kq_h = (kq_h + 1) & 63;
    return k;
}

static void kbd_scancode(u8 sc) {
    if (sc == 0xE0) { k_ext = 1; return; }
    int rel = sc & 0x80; u8 code = sc & 0x7F;
    int ext = k_ext; k_ext = 0;
    kheld[(ext ? 128 : 0) | code] = rel ? 0 : 1;
    if (ext) {
        if (rel) return;
        switch (code) {
        case 0x48: kq_push(K_UP); break;
        case 0x50: kq_push(K_DOWN); break;
        case 0x4B: kq_push(K_LEFT); break;
        case 0x4D: kq_push(K_RIGHT); break;
        case 0x53: kq_push(K_DEL); break;
        case 0x49: kq_push(K_PGUP); break;
        case 0x51: kq_push(K_PGDN); break;
        case 0x47: kq_push(K_HOME); break;
        case 0x4F: kq_push(K_END); break;
        case 0x1D: k_ctrl = 1; break;
        case 0x35: kq_push('/'); break;
        case 0x1C: kq_push('\n'); break;
        }
        return;
    }
    if (code == 0x2A || code == 0x36) { k_shift = !rel; return; }
    if (code == 0x1D) { k_ctrl = !rel; return; }
    if (rel) return;
    if (code == 0x3A) { k_caps = !k_caps; return; }
    if (code >= sizeof(sc_lo) - 1) return;
    char c = (k_shift ? sc_hi : sc_lo)[code];
    if (!c) return;
    if (k_caps) {
        if (c >= 'a' && c <= 'z') c -= 32;
        else if (c >= 'A' && c <= 'Z') c += 32;
    }
    if (k_ctrl) {
        char l = klower(c);
        if (l >= 'a' && l <= 'z') { kq_push(l - 'a' + 1); return; }
    }
    kq_push((u8)c);
}

static int mx = 320, my = 240, mbtn;                /* mbtn: bit 0 left, bit 1 right, bit 2 middle */
static u8 mpkt[4]; static int mcyc, msize = 3;      /* msize 4 = the mouse has a wheel (IntelliMouse) */
static int mrel_x, mrel_y, mrel_w;                  /* motion and wheel since the capturing app last asked (API 3) */
static int mcap_want = -1;                          /* window (A_EXT0 + slot) of the app that asked to capture the mouse */
static int mcap_off;                                /* the user pressed Ctrl+Alt: capture is paused until they click the window */
static u32 mcap_hint; static int mcap_msg, mcap_prev;   /* the little "mouse captured / released" notice */
static int mouse_captured(void);

static int mclamp(int v) { return v > 100000 ? 100000 : v < -100000 ? -100000 : v; }
static void mouse_byte(u8 b) {
    if (mcyc == 0 && !(b & 8)) return;           /* out of sync: wait for a flags byte */
    mpkt[mcyc++] = b;
    if (mcyc < msize) return;
    mcyc = 0;
    mbtn = mpkt[0] & 7;
    if (mpkt[0] & 0xC0) return;                  /* overflow: ignore the motion */
    int dx = mpkt[1], dy = mpkt[2];
    if (mpkt[0] & 0x10) dx -= 256;
    if (mpkt[0] & 0x20) dy -= 256;
    if (msize == 4) { int z = mpkt[3] & 15; if (z & 8) z -= 16; mrel_w = mclamp(mrel_w - z); }   /* wheel up = positive */
    mrel_x = mclamp(mrel_x + dx); mrel_y = mclamp(mrel_y - dy);
    if (mouse_captured()) return;                /* a game has the mouse: the arrow stays where it is */
    mx += dx; my -= dy;
    if (mx < 0) mx = 0;
    if (mx > W - 1) mx = W - 1;
    if (my < 0) my = 0;
    if (my > H - 1) my = H - 1;
}

static void input_poll(void) {
#ifndef HOST
    for (int n = 0; n < 64; n++) {
        u8 st = inb(0x64);
        if (!(st & 1)) break;
        u8 d = inb(0x60);
        if (st & 0x20) mouse_byte(d); else kbd_scancode(d);
    }
#endif
}

#ifndef HOST
static int ps2_wait_in(void) { for (int i = 0; i < 100000; i++) if (!(inb(0x64) & 2)) return 1; return 0; }
static int ps2_wait_out(void) { for (int i = 0; i < 100000; i++) if (inb(0x64) & 1) return 1; return 0; }
static void ps2_mouse_cmd(u8 c) {
    ps2_wait_in(); outb(0x64, 0xD4);
    ps2_wait_in(); outb(0x60, c);
    if (ps2_wait_out()) inb(0x60);               /* ACK */
}
#endif
static void ps2_init(void) {
#ifndef HOST
    while (inb(0x64) & 1) inb(0x60);             /* drain */
    ps2_wait_in(); outb(0x64, 0xA8);             /* enable aux port */
    ps2_wait_in(); outb(0x64, 0x20);
    u8 cfg = ps2_wait_out() ? inb(0x60) : 0x47;
    cfg &= ~0x03;                                /* IRQs off: we poll */
    cfg &= ~0x30;                                /* clocks on */
    ps2_wait_in(); outb(0x64, 0x60);
    ps2_wait_in(); outb(0x60, cfg);
    ps2_mouse_cmd(0xF6);                         /* defaults */
    ps2_mouse_cmd(0xF3); ps2_mouse_cmd(200);     /* the magic sample-rate sequence 200,100,80 switches on the wheel */
    ps2_mouse_cmd(0xF3); ps2_mouse_cmd(100);
    ps2_mouse_cmd(0xF3); ps2_mouse_cmd(80);
    ps2_mouse_cmd(0xF2);                         /* what are you? (3 = mouse with wheel) */
    { int id = ps2_wait_out() ? inb(0x60) : 0; if (id == 3) msize = 4; }
    ps2_mouse_cmd(0xF4);                         /* streaming on */
    while (inb(0x64) & 1) inb(0x60);
#endif
}

/* ------------------------------------------------------------------ */
/* ATA PIO: up to four IDE drives (C: D: E: F:), LBA28                 */
/* ------------------------------------------------------------------ */
enum { DT_NONE, DT_EMPTY, DT_LEACTED, DT_FAT };
#define N_DRIVES 4
struct drive { int present; u32 sectors; char model[41]; int type; int fatbits; };
static struct drive drv[N_DRIVES];
#ifdef HOST
static u8 *fakedisk[N_DRIVES];
static u32 fakesect[N_DRIVES];
#endif

static int n_drives(void) { int n = 0; for (int d = 0; d < N_DRIVES; d++) n += drv[d].present ? 1 : 0; return n; }
static void dtype_str(int d, char *o, int n) {
    if (!drv[d].present) kstrcpy(o, "-", n);
    else if (drv[d].type == DT_LEACTED) kstrcpy(o, "LeactedFS", n);
    else if (drv[d].type == DT_FAT) ksnprintf(o, n, "FAT%d", drv[d].fatbits);
    else kstrcpy(o, "Unformatted", n);
}

#ifndef HOST
static const u16 ata_base[2] = { 0x1F0, 0x170 };
static const u16 ata_ctl[2] = { 0x3F6, 0x376 };
static int ata_wait_ready(u16 base) {
    for (int i = 0; i < 1000000; i++) { u8 s = inb(base + 7); if (!(s & 0x80)) return s; }
    return -1;
}
static int ata_wait_drq(u16 base) {
    for (int i = 0; i < 1000000; i++) {
        u8 s = inb(base + 7);
        if (s & 0x21) return 0;                  /* ERR or DF */
        if (!(s & 0x80) && (s & 0x08)) return 1;
    }
    return 0;
}
static void ata_delay(int ch) { for (int i = 0; i < 4; i++) inb(ata_ctl[ch]); }
#endif

static void ata_identify_all(void) {
    for (int d = 0; d < N_DRIVES; d++) {
        memset(&drv[d], 0, sizeof drv[d]);
#ifdef HOST
        if (fakedisk[d] && fakesect[d]) {
            drv[d].present = 1; drv[d].sectors = fakesect[d];
            ksnprintf(drv[d].model, sizeof drv[d].model, "HOST DISK %d", d);
        }
#else
        int ch = d >> 1; u16 base = ata_base[ch];
        if (inb(base + 7) == 0xFF) continue;     /* floating bus: no controller here */
        outb(base + 6, 0xA0 | ((d & 1) << 4)); ata_delay(ch);
        outb(base + 2, 0); outb(base + 3, 0); outb(base + 4, 0); outb(base + 5, 0);
        outb(base + 7, 0xEC); ata_delay(ch);
        if (inb(base + 7) == 0) continue;        /* nothing answers */
        if (ata_wait_ready(base) < 0) continue;
        if (inb(base + 7) & 1) continue;         /* error: not an ATA disk */
        if (inb(base + 4) || inb(base + 5)) continue;   /* ATAPI (CD-ROM) signature */
        if (!ata_wait_drq(base)) continue;
        u16 id[256];
        for (int i = 0; i < 256; i++) id[i] = inw(base);
        u32 sec = id[60] | ((u32)id[61] << 16);
        if (!sec) continue;
        drv[d].sectors = sec;
        for (int i = 0; i < 20; i++) { drv[d].model[i * 2] = id[27 + i] >> 8; drv[d].model[i * 2 + 1] = id[27 + i] & 255; }
        drv[d].model[40] = 0;
        for (int i = 39; i >= 0 && drv[d].model[i] == ' '; i--) drv[d].model[i] = 0;
        drv[d].present = 1;
#endif
    }
}

static int ata_read(int d, u32 lba, int count, void *buf) {
    if (d < 0 || d >= N_DRIVES || !drv[d].present || count < 1 || count > 255 || lba + count > drv[d].sectors) return 0;
#ifdef HOST
    memcpy(buf, fakedisk[d] + (size_t)lba * 512, (size_t)count * 512); return 1;
#else
    int ch = d >> 1; u16 base = ata_base[ch];
    u16 *p = buf;
    if (ata_wait_ready(base) < 0) return 0;
    outb(base + 6, 0xE0 | ((d & 1) << 4) | ((lba >> 24) & 0x0F)); ata_delay(ch);
    outb(base + 2, count); outb(base + 3, lba); outb(base + 4, lba >> 8); outb(base + 5, lba >> 16);
    outb(base + 7, 0x20);
    for (int s = 0; s < count; s++) {
        if (!ata_wait_drq(base)) return 0;
        for (int i = 0; i < 256; i++) *p++ = inw(base);
    }
    return 1;
#endif
}
#ifdef HOST
static int host_fail_after = -1;                 /* tests: fail every write after this many good ones */
#endif
static int ata_write(int d, u32 lba, int count, const void *buf) {
    if (d < 0 || d >= N_DRIVES || !drv[d].present || count < 1 || count > 255 || lba + count > drv[d].sectors) return 0;
#ifdef HOST
    if (host_fail_after == 0) return 0;
    if (host_fail_after > 0) host_fail_after--;
    memcpy(fakedisk[d] + (size_t)lba * 512, buf, (size_t)count * 512); return 1;
#else
    int ch = d >> 1; u16 base = ata_base[ch];
    const u16 *p = buf;
    if (ata_wait_ready(base) < 0) return 0;
    outb(base + 6, 0xE0 | ((d & 1) << 4) | ((lba >> 24) & 0x0F)); ata_delay(ch);
    outb(base + 2, count); outb(base + 3, lba); outb(base + 4, lba >> 8); outb(base + 5, lba >> 16);
    outb(base + 7, 0x30);
    for (int s = 0; s < count; s++) {
        if (!ata_wait_drq(base)) return 0;
        for (int i = 0; i < 256; i++) outw(base, *p++);
    }
    outb(base + 7, 0xE7);                        /* flush cache */
    return ata_wait_ready(base) >= 0;
#endif
}

/* ------------------------------------------------------------------ */
/* FAT12 / FAT16 / FAT32 (512-byte sectors, long names)                */
/* ------------------------------------------------------------------ */
struct fatvol {
    int drive, type;                              /* type: 12, 16 or 32 */
    u32 base, spc, nfats, fat_lba, fatsz, root_lba, root_sectors, root_cluster, data_lba, clusters;
};
struct dent { char name[44]; u32 size; u32 cluster; u32 lba; u16 off; u8 isdir, lfn_count; };
#define MAX_DENT 200

static u8 fat_cache[512]; static int fat_cache_drive = -1; static u32 fat_cache_lba;
static const u8 *fat_sector(int d, u32 lba) {
    if (fat_cache_drive == d && fat_cache_lba == lba) return fat_cache;
    if (!ata_read(d, lba, 1, fat_cache)) { fat_cache_drive = -1; return NULL; }
    fat_cache_drive = d; fat_cache_lba = lba;
    return fat_cache;
}
static u32 rd16(const u8 *p) { return p[0] | (p[1] << 8); }
static u32 rd32(const u8 *p) { return p[0] | (p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24); }

static int is_bpb(const u8 *s) {
    if (s[510] != 0x55 || s[511] != 0xAA) return 0;
    if (s[0] != 0xEB && s[0] != 0xE9) return 0;
    u32 bps = rd16(s + 11), spc = s[13], rsvd = rd16(s + 14), nf = s[16];
    if (bps != 512 || !spc || (spc & (spc - 1)) || !rsvd || nf < 1 || nf > 2) return 0;
    return 1;
}
static int fat_mount(int d, struct fatvol *v) {
    u8 s[512]; u32 base = 0;
    if (!ata_read(d, 0, 1, s)) return 0;
    if (s[510] != 0x55 || s[511] != 0xAA) return 0;
    if (!is_bpb(s)) {                             /* maybe an MBR: look for a FAT partition */
        int found = 0;
        for (int i = 0; i < 4 && !found; i++) {
            const u8 *e = s + 0x1BE + i * 16;
            u8 t = e[4]; u32 lba = rd32(e + 8);
            if ((t == 1 || t == 4 || t == 6 || t == 0xB || t == 0xC || t == 0xE) && lba > 0) { base = lba; found = 1; }
        }
        if (!found || !ata_read(d, base, 1, s) || !is_bpb(s)) return 0;
    }
    u32 spc = s[13], rsvd = rd16(s + 14), nf = s[16], rootent = rd16(s + 17);
    u32 tot = rd16(s + 19) ? rd16(s + 19) : rd32(s + 32);
    u32 fatsz = rd16(s + 22) ? rd16(s + 22) : rd32(s + 36);
    if (!fatsz || !tot) return 0;
    u32 rootsec = (rootent * 32 + 511) / 512;
    u32 meta = rsvd + nf * fatsz + rootsec;
    if (tot <= meta) return 0;
    u32 clusters = (tot - meta) / spc;
    v->drive = d; v->base = base; v->spc = spc; v->nfats = nf; v->fatsz = fatsz;
    v->fat_lba = base + rsvd; v->root_sectors = rootsec;
    v->root_lba = base + rsvd + nf * fatsz;
    v->data_lba = base + meta; v->clusters = clusters;
    v->type = clusters < 4085 ? 12 : clusters < 65525 ? 16 : 32;
    v->root_cluster = 0;
    if (v->type == 32) { v->root_cluster = rd32(s + 44); if (v->root_cluster < 2) return 0; }
    return 1;
}
/* next cluster in a chain, or 0 at the end / on a bad entry */
static u32 fat_next(const struct fatvol *v, u32 c) {
    u32 off = v->type == 12 ? c + c / 2 : v->type == 16 ? c * 2 : c * 4;
    u32 lba = v->fat_lba + off / 512, o = off % 512, val, eoc;
    const u8 *s = fat_sector(v->drive, lba);
    if (!s) return 0;
    if (v->type == 12) {
        u32 lo = s[o], hi;
        if (o == 511) { const u8 *s2 = fat_sector(v->drive, lba + 1); if (!s2) return 0; hi = s2[0]; }
        else hi = s[o + 1];
        val = lo | (hi << 8);
        val = (c & 1) ? val >> 4 : val & 0x0FFF;
        eoc = 0xFF8;
    } else if (v->type == 16) { val = rd16(s + o); eoc = 0xFFF8; }
    else { val = rd32(s + o) & 0x0FFFFFFF; eoc = 0x0FFFFFF8; }
    if (val < 2 || val >= eoc || val >= v->clusters + 2) return 0;
    return val;
}
static int fat_dir_sector(const struct fatvol *v, u32 cluster, u32 idx, u8 *buf);
static int fat_readdir(const struct fatvol *v, u32 cluster, struct dent *out, int max);
/* FAT write helpers used by App Store installs and the general file API. */
static u32 fat_eoc(const struct fatvol *v) { return v->type == 12 ? 0xFF8 : v->type == 16 ? 0xFFF8 : 0x0FFFFFF8; }
static int fat_get_entry(const struct fatvol *v, u32 c, u32 *val) {
    u32 off = v->type == 12 ? c + c / 2 : v->type == 16 ? c * 2 : c * 4;
    u32 lba = v->fat_lba + off / 512, o = off % 512;
    u8 s[512];
    if (!ata_read(v->drive, lba, 1, s)) return 0;
    if (v->type == 12) {
        u32 hi;
        if (o == 511) { u8 s2[512]; if (!ata_read(v->drive, lba + 1, 1, s2)) return 0; hi = s2[0]; }
        else hi = s[o + 1];
        u32 x = s[o] | (hi << 8); *val = (c & 1) ? x >> 4 : x & 0x0FFF;
    } else if (v->type == 16) *val = rd16(s + o);
    else *val = rd32(s + o) & 0x0FFFFFFF;
    return 1;
}
static int fat_set_entry(const struct fatvol *v, u32 c, u32 val) {
    u32 off = v->type == 12 ? c + c / 2 : v->type == 16 ? c * 2 : c * 4;
    u32 lba = v->fat_lba + off / 512, o = off % 512;
    u8 s[512];
    if (!ata_read(v->drive, lba, 1, s)) return 0;
    if (v->type == 12) {
        u32 x = s[o] | (o == 511 ? 0 : s[o + 1] << 8);
        if (c & 1) x = (x & 0x000F) | (val << 4); else x = (x & 0xF000) | (val & 0x0FFF);
        s[o] = (u8)x;
        if (o == 511) {
            u8 s2[512]; if (!ata_read(v->drive, lba + 1, 1, s2)) return 0;
            s2[0] = (u8)(x >> 8); if (!ata_write(v->drive, lba + 1, 1, s2)) return 0;
        } else s[o + 1] = (u8)(x >> 8);
    } else if (v->type == 16) { s[o] = (u8)val; s[o + 1] = (u8)(val >> 8); }
    else { s[o] = (u8)val; s[o + 1] = (u8)(val >> 8); s[o + 2] = (u8)(val >> 16); s[o + 3] = (u8)(val >> 24); }
    if (!ata_write(v->drive, lba, 1, s)) return 0;
    for (u32 f = 1; f < v->nfats; f++) if (!ata_write(v->drive, lba + f * v->fatsz, 1, s)) return 0;
    fat_cache_drive = -1;
    return 1;
}
static int fat_free_chain(const struct fatvol *v, u32 c) {
    u32 guard = v->clusters + 2;
    while (c >= 2 && guard--) {
        u32 n = 0;
        if (!fat_get_entry(v, c, &n)) return 0;
        if (!fat_set_entry(v, c, 0)) return 0;
        c = n >= 2 && n < fat_eoc(v) && n < v->clusters + 2 ? n : 0;
    }
    return 1;
}
static u32 fat_alloc_chain(const struct fatvol *v, u32 count) {
    u32 first = 0, prev = 0;
    for (u32 c = 2; c < v->clusters + 2 && count; c++) {
        u32 x;
        if (!fat_get_entry(v, c, &x) || x) continue;
        if (!fat_set_entry(v, c, fat_eoc(v))) return 0;
        if (prev) if (!fat_set_entry(v, prev, c)) return 0;
        if (!first) first = c;
        prev = c; count--;
    }
    return count ? 0 : first;
}
static int fat_dir_lba(const struct fatvol *v, u32 cluster, u32 idx, u32 *lba);
static int fat_short_name(char *out, const char *name) {
    int i, p = 0;
    memset(out, ' ', 11);
    for (i = 0; name[i] && p < 8; i++) {
        char c = name[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 32);
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))) continue;
        out[p++] = c;
    }
    if (!p) return 0;
    out[8] = 'L'; out[9] = 'A'; out[10] = 'P';
    return 1;
}
static int fat_find_root_file(const struct fatvol *v, const char *name, u32 *cluster, u32 *size) {
    struct dent ents[MAX_DENT];
    u32 root = v->type == 32 ? v->root_cluster : 0;
    int n = fat_readdir(v, root, ents, MAX_DENT);
    char shortname[11]; if (!fat_short_name(shortname, name)) return 0;
    char wanted[44];
    int p = 0;
    while (p < 11 && p < 8 && shortname[p] != ' ') wanted[p] = shortname[p], p++;
    wanted[p++] = '.'; wanted[p++] = 'L'; wanted[p++] = 'A'; wanted[p++] = 'P'; wanted[p] = 0;
    for (int i = 0; i < n; i++) if (!kstrcmp(ents[i].name, wanted) || !kstrcmp(ents[i].name, name)) {
        *cluster = ents[i].cluster; *size = ents[i].size; return 1;
    }
    return 0;
}
static int fat_write_root_file(const struct fatvol *v, const char *name, const void *data, u32 len) {
    u32 oldc = 0, olds = 0;
    if (fat_find_root_file(v, name, &oldc, &olds)) fat_free_chain(v, oldc);
    u32 csz = v->spc * 512, clusters = (len + csz - 1) / csz;
    if (!clusters) clusters = 1;
    u32 first = fat_alloc_chain(v, clusters);
    if (!first) return 0;
    const u8 *p = (const u8 *)data;
    u32 c = first, got = 0;
    while (got < len && c) {
        u32 n = len - got < csz ? len - got : csz;
        u8 sector[512];
        u32 take = 0;
        while (take < n) {
            u32 block = n - take > 512 ? 512 : n - take;
            memcpy(sector, p + got + take, block);
            if (block < sizeof sector) memset(sector + block, 0, sizeof sector - block);
            if (!ata_write(v->drive, v->data_lba + (c - 2) * v->spc + take / 512, 1, sector)) return 0;
            take += block;
        }
        got += n;
        c = fat_next(v, c);
    }
    char shortname[11];
    if (!fat_short_name(shortname, name)) return 0;
    u32 root = v->type == 32 ? v->root_cluster : 0;
    for (u32 idx = 0; idx < 100000; idx++) {
        u8 s[512];
        if (!fat_dir_sector(v, root, idx, s)) break;
        u32 dirlba;
        if (v->type == 32) {
            u32 c = root, hops = idx / v->spc;
            while (hops--) { c = fat_next(v, c); if (!c) break; }
            if (!c) break;
            dirlba = v->data_lba + (c - 2) * v->spc + (idx % v->spc);
        } else dirlba = v->root_lba + idx;
        for (u32 o = 0; o < 512; o += 32) {
            u8 *de = s + o;
            if (de[0] == 0 || de[0] == 0xE5 || !memcmp(de, shortname, 11)) {
                if (de[0] != 0 && de[0] != 0xE5) {
                    u32 old = ((u32)rd16(de + 20) << 16) | rd16(de + 26);
                    if (v->type != 32) old &= 0xFFFF;
                    if (old) fat_free_chain(v, old);
                }
                memset(de, 0, 32);
                memcpy(de, shortname, 11); de[11] = 0x20;
                de[26] = (u8)first; de[27] = (u8)(first >> 8);
                de[20] = (u8)(first >> 16); de[21] = (u8)(first >> 24);
                de[28] = (u8)len; de[29] = (u8)(len >> 8); de[30] = (u8)(len >> 16); de[31] = (u8)(len >> 24);
                return ata_write(v->drive, dirlba, 1, s);
            }
        }
    }
    return 0;
}
static int fat_delete_root_file(const char *name) {
    struct fatvol v; u32 cluster = 0, size = 0;
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present || drv[d].type != DT_FAT) continue;
        if (!fat_mount(d, &v)) continue;
        if (!fat_find_root_file(&v, name, &cluster, &size)) continue;
        u32 root = v.type == 32 ? v.root_cluster : 0;
        u8 s[512];
        for (u32 idx = 0; idx < 100000; idx++) {
            if (!fat_dir_sector(&v, root, idx, s)) break;
            for (u32 o = 0; o < 512; o += 32) {
                u8 *de = s + o;
                if (!memcmp(de, ".          ", 11) || !memcmp(de, "..         ", 11)) continue;
                u32 c = ((u32)rd16(de + 20) << 16) | rd16(de + 26);
                if (v.type != 32) c &= 0xFFFF;
                if (c == cluster) {
                    de[0] = 0xE5;
                    u32 dirlba;
                    if (v.type == 32) {
                        u32 dc = root, hops = idx / v.spc;
                        while (hops--) { dc = fat_next(&v, dc); if (!dc) break; }
                        if (!dc) break;
                        dirlba = v.data_lba + (dc - 2) * v.spc + (idx % v.spc);
                    } else dirlba = v.root_lba + idx;
                    if (!ata_write(v.drive, dirlba, 1, s)) return 0;
                    return fat_free_chain(&v, cluster);
                }
            }
        }
    }
    return 0;
}
/* read the idx-th sector of a directory (cluster 0 = root); 0 when past the end */
static int fat_dir_sector(const struct fatvol *v, u32 cluster, u32 idx, u8 *buf) {
    if (cluster == 0 && v->type != 32) {
        if (idx >= v->root_sectors) return 0;
        return ata_read(v->drive, v->root_lba + idx, 1, buf);
    }
    if (cluster == 0) cluster = v->root_cluster;
    u32 hops = idx / v->spc, c = cluster;
    while (hops--) { c = fat_next(v, c); if (!c) return 0; }
    return ata_read(v->drive, v->data_lba + (c - 2) * v->spc + (idx % v->spc), 1, buf);
}
static int fat_readdir(const struct fatvol *v, u32 cluster, struct dent *out, int max) {
    static const u8 lpos[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 };
    u8 s[512]; int n = 0, lfn_ok = 0, lfn_count = 0; u8 lfn_chk = 0; char lfn[64];
    for (u32 idx = 0; idx < 100000; idx++) {
        if (!fat_dir_sector(v, cluster, idx, s)) break;
        u32 dir_lba;
        if (!fat_dir_lba(v, cluster, idx, &dir_lba)) break;
        for (int o = 0; o < 512; o += 32) {
            const u8 *e = s + o;
            if (e[0] == 0) return n;
            if (e[0] == 0xE5) { lfn_ok = 0; lfn_count = 0; continue; }
            u8 attr = e[11];
            if (attr == 0x0F) {                   /* long-name fragment */
                u8 seq = e[0]; int ord = seq & 0x1F;
                if (seq & 0x40) { memset(lfn, 0, sizeof lfn); lfn_ok = 1; lfn_count = 0; lfn_chk = e[13]; }
                if (!lfn_ok || ord < 1) continue;
                lfn_count++;
                for (int k = 0; k < 13; k++) {
                    u32 cp = rd16(e + lpos[k]);
                    int at = (ord - 1) * 13 + k;
                    if (at < (int)sizeof lfn - 1) lfn[at] = (cp == 0 || cp == 0xFFFF) ? 0 : cp < 128 ? (char)cp : '?';
                }
                continue;
            }
            if (attr & 0x08) { lfn_ok = 0; lfn_count = 0; continue; }    /* volume label */
            char nm[16]; int p = 0;
            for (int i = 0; i < 8 && e[i] != ' '; i++) {
                char c = e[i]; if (i == 0 && (u8)c == 0x05) c = '?';
                nm[p++] = (e[12] & 0x08) ? klower(c) : c;
            }
            if (e[8] != ' ') {
                nm[p++] = '.';
                for (int i = 8; i < 11 && e[i] != ' '; i++) nm[p++] = (e[12] & 0x10) ? klower(e[i]) : e[i];
            }
            nm[p] = 0;
            u8 sum = 0;
            for (int i = 0; i < 11; i++) sum = (u8)(((sum & 1) << 7) + (sum >> 1) + e[i]);
            int use_lfn = lfn_ok && sum == lfn_chk && lfn[0];
            lfn_ok = 0;
            if (!kstrcmp(nm, ".") || !kstrcmp(nm, "..")) continue;
            if (n >= max) return n;
            struct dent *d = &out[n++];
            memset(d, 0, sizeof *d);
            kstrcpy(d->name, use_lfn ? lfn : nm, sizeof d->name);
            d->size = rd32(e + 28);
            d->cluster = ((u32)rd16(e + 20) << 16) | rd16(e + 26);
            if (v->type != 32) d->cluster &= 0xFFFF;
            d->isdir = (attr & 0x10) ? 1 : 0;
            d->lba = dir_lba; d->off = (u16)o;
            d->lfn_count = use_lfn ? (u8)lfn_count : 0;
            lfn_count = 0;
        }
    }
    return n;
}
static u32 fat_read_file(const struct fatvol *v, u32 cluster, u32 size, u8 *buf, u32 maxlen) {
    static u8 cbuf[65536];
    u32 csz = v->spc * 512, got = 0, guard = v->clusters + 2;
    if (size > maxlen) size = maxlen;
    if (csz > sizeof cbuf) return 0;
    while (got < size && cluster >= 2 && guard--) {
        if (!ata_read(v->drive, v->data_lba + (cluster - 2) * v->spc, v->spc, cbuf)) break;
        u32 n = size - got < csz ? size - got : csz;
        memcpy(buf + got, cbuf, n); got += n;
        cluster = fat_next(v, cluster);
    }
    return got;
}
static int fat_dir_lba(const struct fatvol *v, u32 cluster, u32 idx, u32 *lba) {
    if (!cluster && v->type != 32) {
        if (idx >= v->root_sectors) return 0;
        *lba = v->root_lba + idx;
        return 1;
    }
    if (!cluster) cluster = v->root_cluster;
    u32 c = cluster, hops = idx / v->spc;
    while (hops--) { c = fat_next(v, c); if (!c) return 0; }
    *lba = v->data_lba + (c - 2) * v->spc + idx % v->spc;
    return 1;
}
static int fat_zero_cluster(const struct fatvol *v, u32 c) {
    u8 zero[512]; memset(zero, 0, sizeof zero);
    u32 lba = v->data_lba + (c - 2) * v->spc;
    for (u32 i = 0; i < v->spc; i++) if (!ata_write(v->drive, lba + i, 1, zero)) return 0;
    return 1;
}
static int fat_dir_lba_grow(const struct fatvol *v, u32 cluster, u32 idx, int grow, u32 *lba) {
    if (!cluster && v->type != 32) return fat_dir_lba(v, cluster, idx, lba);
    if (!cluster) cluster = v->root_cluster;
    u32 c = cluster, hops = idx / v->spc;
    while (hops--) {
        u32 next = fat_next(v, c);
        if (!next && grow) {
            next = fat_alloc_chain(v, 1);
            if (!next || !fat_set_entry(v, c, next) || !fat_zero_cluster(v, next)) return 0;
        }
        if (!next) return 0;
        c = next;
    }
    *lba = v->data_lba + (c - 2) * v->spc + idx % v->spc;
    return 1;
}
static int fat_dir_slot(const struct fatvol *v, u32 dir, u32 slot, int grow, u32 *lba, u32 *off) {
    if (!fat_dir_lba_grow(v, dir, slot / 16, grow, lba)) return 0;
    *off = (slot % 16) * 32;
    return 1;
}
static int fat_read_slot(const struct fatvol *v, u32 dir, u32 slot, u8 out[32]) {
    u32 lba, off; u8 s[512];
    if (!fat_dir_slot(v, dir, slot, 0, &lba, &off) || !ata_read(v->drive, lba, 1, s)) return 0;
    memcpy(out, s + off, 32);
    return 1;
}
static int fat_write_slot(const struct fatvol *v, u32 dir, u32 slot, const u8 in[32], int grow) {
    u32 lba, off; u8 s[512];
    if (!fat_dir_slot(v, dir, slot, grow, &lba, &off) || !ata_read(v->drive, lba, 1, s)) return 0;
    memcpy(s + off, in, 32);
    return ata_write(v->drive, lba, 1, s);
}
static int fat_ieq(const char *a, const char *b) {
    while (*a && *b && klower(*a) == klower(*b)) { a++; b++; }
    return !*a && !*b;
}
static int fat_find_entry(const struct fatvol *v, u32 dir, const char *name, struct dent *out) {
    struct dent ents[MAX_DENT];
    int n = fat_readdir(v, dir, ents, MAX_DENT);
    for (int i = 0; i < n; i++) if (fat_ieq(ents[i].name, name)) {
        if (out) *out = ents[i];
        return 1;
    }
    return 0;
}
static int fat_path_parent(const struct fatvol *v, const char *path, u32 *parent, char name[44], struct dent *found) {
    u32 dir = 0;
    const char *p = path;
    int components = 0;
    if (!p || !*p || *p == '/' || *p == '\\') return 0;
    for (;;) {
        char comp[44]; int n = 0;
        while (*p && *p != '/' && *p != '\\') {
            if (n >= (int)sizeof(comp) - 1 || *p == ':') return 0;
            comp[n++] = *p++;
        }
        comp[n] = 0;
        if (!n || !kstrcmp(comp, ".") || !kstrcmp(comp, "..")) return 0;
        components++;
        if (!*p) {
            kstrcpy(name, comp, 44);
            *parent = dir;
            return fat_find_entry(v, dir, comp, found);
        }
        p++;
        struct dent d;
        if (!fat_find_entry(v, dir, comp, &d) || !d.isdir) return 0;
        dir = d.cluster;
        if (components > 16) return 0;
    }
}
static int fat_alias_used(const struct fatvol *v, u32 dir, const char alias[11]) {
    u8 s[512];
    for (u32 idx = 0; idx < 100000; idx++) {
        u32 lba;
        if (!fat_dir_lba(v, dir, idx, &lba) || !ata_read(v->drive, lba, 1, s)) return 0;
        for (u32 off = 0; off < 512; off += 32) {
            u8 *e = s + off;
            if (!e[0]) return 0;
            if (e[0] != 0xE5 && e[11] != 0x0F && !memcmp(e, alias, 11)) return 1;
        }
    }
    return 0;
}
static int fat_make_alias(const struct fatvol *v, u32 dir, const char *name, char alias[11]) {
    char base[7], ext[4]; int bn = 0, en = 0, dot = -1, len = slen(name);
    for (int i = 0; i < len; i++) if (name[i] == '.') dot = i;
    memset(alias, ' ', 11);
    for (int i = 0; i < len && (dot < 0 || i < dot); i++) {
        char c = kupper(name[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) { if (bn < 6) base[bn++] = c; }
    }
    if (dot >= 0) for (int i = dot + 1; i < len; i++) {
        char c = kupper(name[i]);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) { if (en < 3) ext[en++] = c; }
    }
    if (!bn) base[bn++] = 'F', base[bn++] = 'I', base[bn++] = 'L', base[bn++] = 'E';
    for (int i = 0; i < en; i++) alias[8 + i] = ext[i];
    for (int seq = 1; seq <= 999; seq++) {
        char digits[4]; int dn = 0, x = seq;
        do { digits[dn++] = (char)('0' + x % 10); x /= 10; } while (x);
        int stem = 7 - dn;
        memset(alias, ' ', 8);
        for (int i = 0; i < bn && i < stem; i++) alias[i] = base[i];
        alias[stem] = '~';
        for (int i = 0; i < dn; i++) alias[stem + 1 + i] = digits[dn - i - 1];
        for (int i = 0; i < en; i++) alias[8 + i] = ext[i];
        if (!fat_alias_used(v, dir, alias)) return 1;
    }
    return 0;
}
static int fat_find_free_run(const struct fatvol *v, u32 dir, u32 need, u32 *first) {
    u32 run = 0, start = 0; int end = 0;
    u8 s[512];
    for (u32 idx = 0; idx < 100000; idx++) {
        u32 lba;
        if (!fat_dir_lba_grow(v, dir, idx, 1, &lba)) return 0;
        if (!ata_read(v->drive, lba, 1, s)) return 0;
        for (u32 off = 0; off < 512; off += 32) {
            u32 slot = idx * 16 + off / 32;
            u8 first_byte = s[off];
            if (end || first_byte == 0 || first_byte == 0xE5) {
                if (!run) start = slot;
                if (++run == need) { *first = start; return 1; }
                if (!first_byte) end = 1;
            } else run = 0;
        }
    }
    return 0;
}
static u8 fat_alias_checksum(const char alias[11]) {
    u8 sum = 0;
    for (int i = 0; i < 11; i++) sum = (u8)(((sum & 1) << 7) + (sum >> 1) + (u8)alias[i]);
    return sum;
}
static int fat_add_entry(const struct fatvol *v, u32 dir, const char *name, u32 first, u32 size, int isdir, struct dent *out) {
    static const u8 pos[13] = { 1,3,5,7,9,14,16,18,20,22,24,28,30 };
    int len = slen(name);
    if (!len || len > 42) return 0;
    int lfns = (len + 1 + 12) / 13;
    u32 slot;
    char alias[11];
    if (!fat_make_alias(v, dir, name, alias) || !fat_find_free_run(v, dir, (u32)lfns + 1, &slot)) return 0;
    u8 sum = fat_alias_checksum(alias);
    for (int ord = lfns; ord >= 1; ord--) {
        u8 e[32]; memset(e, 0xFF, sizeof e);
        e[0] = (u8)(ord | (ord == lfns ? 0x40 : 0));
        e[11] = 0x0F; e[12] = 0; e[13] = sum; e[26] = e[27] = 0;
        for (int k = 0; k < 13; k++) {
            int at = (ord - 1) * 13 + k;
            u16 ch = at < len ? (u8)name[at] : at == len ? 0 : 0xFFFF;
            e[pos[k]] = (u8)ch; e[pos[k] + 1] = (u8)(ch >> 8);
        }
        if (!fat_write_slot(v, dir, slot++, e, 1)) return 0;
    }
    u8 e[32]; memset(e, 0, sizeof e);
    memcpy(e, alias, 11); e[11] = isdir ? 0x10 : 0x20;
    e[26] = (u8)first; e[27] = (u8)(first >> 8);
    e[20] = (u8)(first >> 16); e[21] = (u8)(first >> 24);
    e[28] = (u8)size; e[29] = (u8)(size >> 8); e[30] = (u8)(size >> 16); e[31] = (u8)(size >> 24);
    if (!fat_write_slot(v, dir, slot, e, 1)) return 0;
    if (out) {
        memset(out, 0, sizeof *out);
        kstrcpy(out->name, name, sizeof out->name);
        out->cluster = first; out->size = size; out->isdir = (u8)isdir;
        u32 lba, off;
        if (fat_dir_slot(v, dir, slot, 0, &lba, &off)) { out->lba = lba; out->off = (u16)off; out->lfn_count = (u8)lfns; }
    }
    return 1;
}
static int fat_store_file(const struct fatvol *v, u32 dir, const char *name, const void *data, u32 len) {
    struct dent old; int exists = fat_find_entry(v, dir, name, &old);
    if (exists && old.isdir) return 0;
    u32 csz = v->spc * 512, count = (len + csz - 1) / csz;
    u32 first = count ? fat_alloc_chain(v, count) : 0;
    if (count && !first) return 0;
    const u8 *src = data; u32 c = first, at = 0, guard = count + 1;
    while (at < len && c >= 2 && guard--) {
        u32 base = v->data_lba + (c - 2) * v->spc;
        for (u32 sec = 0; sec < v->spc && at < len; sec++) {
            u8 buf[512]; u32 n = len - at < 512 ? len - at : 512;
            memcpy(buf, src + at, n); if (n < 512) memset(buf + n, 0, 512 - n);
            if (!ata_write(v->drive, base + sec, 1, buf)) { if (first) fat_free_chain(v, first); return 0; }
            at += n;
        }
        c = fat_next(v, c);
    }
    if (at != len) { if (first) fat_free_chain(v, first); return 0; }
    if (exists) {
        u8 s[512], *e;
        if (!ata_read(v->drive, old.lba, 1, s)) { if (first) fat_free_chain(v, first); return 0; }
        e = s + old.off;
        e[26] = (u8)first; e[27] = (u8)(first >> 8); e[20] = (u8)(first >> 16); e[21] = (u8)(first >> 24);
        e[28] = (u8)len; e[29] = (u8)(len >> 8); e[30] = (u8)(len >> 16); e[31] = (u8)(len >> 24);
        if (!ata_write(v->drive, old.lba, 1, s)) { if (first) fat_free_chain(v, first); return 0; }
        if (old.cluster) fat_free_chain(v, old.cluster);
        return 1;
    }
    if (!fat_add_entry(v, dir, name, first, len, 0, NULL)) { if (first) fat_free_chain(v, first); return 0; }
    return 1;
}
static int fat_copy_file(const struct fatvol *srcv, const struct dent *src, const struct fatvol *dstv, u32 dir, const char *name) {
    struct dent old; int exists = fat_find_entry(dstv, dir, name, &old);
    if (exists && old.isdir) return 0;
    u32 dcsz = dstv->spc * 512, count = (src->size + dcsz - 1) / dcsz;
    u32 first = count ? fat_alloc_chain(dstv, count) : 0;
    if (count && !first) return 0;
    u32 sc = src->cluster, dc = first, at = 0, ssec = 0, guard = count + 1;
    u8 buf[512];
    while (at < src->size && dc >= 2 && guard--) {
        u32 base = dstv->data_lba + (dc - 2) * dstv->spc;
        for (u32 sec = 0; sec < dstv->spc && at < src->size; sec++) {
            u32 n = src->size - at < 512 ? src->size - at : 512;
            if (sc < 2 || !ata_read(srcv->drive, srcv->data_lba + (sc - 2) * srcv->spc + ssec, 1, buf)) {
                if (first) fat_free_chain(dstv, first);
                return 0;
            }
            if (n < 512) memset(buf + n, 0, 512 - n);
            if (!ata_write(dstv->drive, base + sec, 1, buf)) {
                if (first) fat_free_chain(dstv, first);
                return 0;
            }
            at += n;
            if (++ssec == srcv->spc) { ssec = 0; sc = fat_next(srcv, sc); }
        }
        dc = fat_next(dstv, dc);
    }
    if (at != src->size) { if (first) fat_free_chain(dstv, first); return 0; }
    if (exists) {
        u8 s[512];
        if (!ata_read(dstv->drive, old.lba, 1, s)) { if (first) fat_free_chain(dstv, first); return 0; }
        u8 *e = s + old.off;
        e[26] = (u8)first; e[27] = (u8)(first >> 8); e[20] = (u8)(first >> 16); e[21] = (u8)(first >> 24);
        e[28] = (u8)src->size; e[29] = (u8)(src->size >> 8); e[30] = (u8)(src->size >> 16); e[31] = (u8)(src->size >> 24);
        if (!ata_write(dstv->drive, old.lba, 1, s)) { if (first) fat_free_chain(dstv, first); return 0; }
        if (old.cluster) fat_free_chain(dstv, old.cluster);
        return 1;
    }
    if (!fat_add_entry(dstv, dir, name, first, src->size, 0, NULL)) { if (first) fat_free_chain(dstv, first); return 0; }
    return 1;
}
static int fat_make_dir(const struct fatvol *v, u32 parent, const char *name, struct dent *out) {
    struct dent exists;
    if (fat_find_entry(v, parent, name, &exists)) return exists.isdir;
    u32 first = fat_alloc_chain(v, 1);
    if (!first || !fat_zero_cluster(v, first)) return 0;
    u8 sector[512]; memset(sector, 0, sizeof sector);
    u8 *dot = sector;
    memcpy(dot, ".          ", 11); dot[11] = 0x10; dot[26] = (u8)first; dot[27] = (u8)(first >> 8);
    dot[20] = (u8)(first >> 16); dot[21] = (u8)(first >> 24);
    dot += 32; memset(dot, 0, 32); memcpy(dot, "..         ", 11); dot[11] = 0x10;
    u32 up = parent ? parent : (v->type == 32 ? 0 : 0);
    dot[26] = (u8)up; dot[27] = (u8)(up >> 8); dot[20] = (u8)(up >> 16); dot[21] = (u8)(up >> 24);
    if (!ata_write(v->drive, v->data_lba + (first - 2) * v->spc, 1, sector)) { fat_free_chain(v, first); return 0; }
    if (!fat_add_entry(v, parent, name, first, 0, 1, out)) { fat_free_chain(v, first); return 0; }
    return 1;
}
static int fat_remove_entry_depth(const struct fatvol *v, u32 parent, const struct dent *d, int depth) {
    if (depth > 32) return 0;
    if (d->isdir) {
        struct dent child;
        while (fat_readdir(v, d->cluster, &child, 1) > 0)
            if (!fat_remove_entry_depth(v, d->cluster, &child, depth + 1)) return 0;
    }
    u32 idx = 0, lba = 0, end;
    while (fat_dir_lba(v, parent, idx, &lba) && lba != d->lba) idx++;
    if (lba != d->lba) return 0;
    end = idx * 16 + d->off / 32;
    for (u32 i = 0; i <= d->lfn_count; i++) {
        u8 e[32];
        if (!fat_read_slot(v, parent, end - i, e)) return 0;
        e[0] = 0xE5;
        if (!fat_write_slot(v, parent, end - i, e, 0)) return 0;
    }
    return d->cluster ? fat_free_chain(v, d->cluster) : 1;
}
static int fat_remove_entry(const struct fatvol *v, u32 parent, const struct dent *d) {
    return fat_remove_entry_depth(v, parent, d, 0);
}
static int fat_storage_volume(struct fatvol *v) {
    for (int d = 0; d < N_DRIVES; d++)
        if (drv[d].present && drv[d].type == DT_FAT && fat_mount(d, v)) return 1;
    return 0;
}
/* The Alpine VM files may live on another (bigger) FAT drive than the rest of the app storage: paths under ALPINE/ go to the first FAT drive that holds ALPINE/KERNEL.IMG */
static int fat_alpine_volume(struct fatvol *v) {
    for (int d = 0; d < N_DRIVES; d++) {
        struct dent e; u32 p; char n[44];
        if (drv[d].present && drv[d].type == DT_FAT && fat_mount(d, v) && fat_path_parent(v, "ALPINE/KERNEL.IMG", &p, n, &e) && !e.isdir) return 1;
    }
    return 0;
}
static int fat_storage_vol_for(const char *path, struct fatvol *v) {
    const char *a = "ALPINE"; int i = 0;
    while (a[i] && path && klower(path[i]) == klower(a[i])) i++;
    if (!a[i] && path && (path[i] == 0 || path[i] == '/' || path[i] == '\\') && fat_alpine_volume(v)) return 1;
    return fat_storage_volume(v);
}
static int fat_storage_find(const char *path, struct fatvol *v, u32 *parent, char name[44], struct dent *found) {
    if (!fat_storage_vol_for(path, v)) return 0;
    return fat_path_parent(v, path, parent, name, found);
}
static int fat_storage_info(const char *path, u32 *size, int *isdir) {
    struct fatvol v; struct dent d; u32 p; char n[44];
    if (!fat_storage_find(path, &v, &p, n, &d)) return -1;
    if (size) *size = d.size;
    if (isdir) *isdir = d.isdir;
    return 0;
}
static int fat_storage_read(const char *path, u32 off, void *buf, u32 len) {
    struct fatvol v; struct dent d; u32 p; char n[44];
    if (!buf || !fat_storage_find(path, &v, &p, n, &d) || d.isdir || off >= d.size) return 0;
    if (len > d.size - off) len = d.size - off;
    u32 csz = v.spc * 512, skip = off / csz, within = off % csz, got = 0, c = d.cluster;
    u8 sector[512]; u32 guard = v.clusters + 2;
    while (skip-- && c >= 2 && guard--) c = fat_next(&v, c);
    while (got < len && c >= 2 && guard--) {
        u32 clbase = v.data_lba + (c - 2) * v.spc;
        u32 avail = csz - within; if (avail > len - got) avail = len - got;
        while (avail) {
            u32 sec = within / 512, in = within % 512;
            if (!ata_read(v.drive, clbase + sec, 1, sector)) return (int)got;
            u32 n = 512 - in; if (n > avail) n = avail;
            memcpy((u8 *)buf + got, sector + in, n);
            got += n; avail -= n; within += n;
        }
        within = 0; c = fat_next(&v, c);
    }
    return (int)got;
}
static int fat_storage_write(const char *path, const void *buf, u32 len) {
    struct fatvol v; struct dent d; u32 p; char n[44] = {0};
    if ((!buf && len) || !fat_storage_vol_for(path, &v)) return -1;
    memset(&d, 0, sizeof d);
    int exists = fat_path_parent(&v, path, &p, n, &d);
    if (!n[0] || (exists && d.isdir)) return -1;
    if (!fat_store_file(&v, p, n, buf, len)) return -1;
    return 0;
}
static int fat_storage_mkdir(const char *path) {
    struct fatvol v; struct dent d; u32 p; char n[44] = {0};
    if (!path || !*path || !fat_storage_vol_for(path, &v)) return -1;
    memset(&d, 0, sizeof d);
    if (fat_path_parent(&v, path, &p, n, &d)) return d.isdir ? 0 : -1;
    if (!n[0]) return -1;
    return fat_make_dir(&v, p, n, NULL) ? 0 : -1;
}
static int fat_storage_delete(const char *path) {
    struct fatvol v; struct dent d; u32 p; char n[44];
    if (!fat_storage_find(path, &v, &p, n, &d)) return -1;
    return fat_remove_entry(&v, p, &d) ? 0 : -1;
}
static int fat_storage_list(const char *path, u32 index, char *out, u32 max, int *isdir) {
    struct fatvol v; u32 dir = 0;
    if (!((path && *path) ? fat_storage_vol_for(path, &v) : fat_storage_volume(&v))) return -1;
    if (path && *path) {
        const char *p = path;
        while (*p) {
            char comp[44]; int n = 0;
            while (*p && *p != '/' && *p != '\\') { if (n >= 43) return -1; comp[n++] = *p++; }
            comp[n] = 0; if (*p) p++;
            struct dent d;
            if (!n || !fat_find_entry(&v, dir, comp, &d) || !d.isdir) return -1;
            dir = d.cluster;
        }
    }
    struct dent entries[MAX_DENT];
    int count = fat_readdir(&v, dir, entries, MAX_DENT);
    if (index >= (u32)count) return 0;
    kstrcpy(out, entries[index].name, (int)max);
    if (isdir) *isdir = entries[index].isdir;
    return 1;
}

/* ------------------------------------------------------------------ */
/* LeactedFS (lives on one drive: fs_drive)                            */
/*  v2 layout (new disks, up to 64 files of 128 KB)                    */
/*   sector 0      MBR with one partition (type 0xDA, non-FS data)     */
/*   sector 1      superblock "LEACTEDFS" 0x02, total sectors at +0x10 */
/*   sectors 3-7   directory "LDIR" + 64 x { name[24], size, used }    */
/*   sectors 16+   2048 sectors reserved for a boot loader + kernel    */
/*   sector 2064+  file slots of 256 sectors (128 KB) each             */
/*  v1 layout (older disks, still readable): 15 files of 4 KB,         */
/*   directory in sector 2, file slots from sector 8.                  */
/* ------------------------------------------------------------------ */
#define FS_MAX 64
#define FS_SLOT 131072u
#define FS_NAME 24
#define FS2_DIR_LBA 3
#define FS2_DIR_SECS 5
#define FS2_BOOT_LBA 16
#define FS2_BOOT_SECS 2048
#define FS2_DATA_LBA 2064
#define FS2_SLOT_SECS 256
#define FS2_MIN_SECTORS (FS2_DATA_LBA + FS_MAX * FS2_SLOT_SECS)
#define FS1_MAX 15
#define FS1_SLOT 4096u
#define FS1_DATA_LBA 8
struct fent { char name[FS_NAME]; u32 size; u32 used; };
/* `used` holds flags: 1 in use, 2 system file, 4 folder, 0x10 = KERNEL.SYS (boot area), 0x20 = LOADER.SYS (stage 2),
 * bits 8..15 = parent folder (slot + 1, 0 = top level). Older kernels only test it for zero, so the layout is unchanged. */
#define FSU_USED 1
#define FSU_SYS 2
#define FSU_DIR 4
#define FSU_KERNEL 0x10
#define FSU_LOADER 0x20
#define FSU_PHYS (FSU_KERNEL | FSU_LOADER)
#define SYS_LBA FS2_BOOT_LBA
#define S2_LBA 8
static struct fent fsdir[FS_MAX];
static u8 fsdata[FS_MAX][FS_SLOT];
static int fs_on_disk;                           /* LeactedFS volume present */
static int fs_drive = -1;                        /* which drive holds it */
static int fs_ver = 2;                           /* 1 = old small layout, 2 = current */
static int fs_max_files = FS_MAX;                /* limits of the mounted volume */
static u32 fs_slot_limit = FS_SLOT;

static void fs_norm(char *d, const char *s) {
    int i = 0;
    for (; s[i] && i < FS_NAME - 1; i++) d[i] = kupper(s[i]);
    d[i] = 0;
}
static int fs_par(int i) { return (int)((fsdir[i].used >> 8) & 0xFF); }
static int fs_isdir(int i) { return (fsdir[i].used & FSU_DIR) != 0; }
static int fs_issys(int i) { return (fsdir[i].used & FSU_SYS) != 0; }
static int fs_find_in(int parent, const char *name) {
    char n[FS_NAME]; fs_norm(n, name);
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used && fs_par(i) == parent && !kstrcmp(fsdir[i].name, n)) return i;
    return -1;
}
static int fs_find(const char *name) { return fs_find_in(0, name); }       /* top level */
static int fs_has_children(int i) { for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_par(k) == i + 1) return 1; return 0; }
static int fs_count(void) { int c = 0; for (int i = 0; i < FS_MAX; i++) c += fsdir[i].used ? 1 : 0; return c; }

static u32 fs_data_lba(int i) { if (fsdir[i].used & FSU_KERNEL) return SYS_LBA; if (fsdir[i].used & FSU_LOADER) return S2_LBA; return fs_ver == 1 ? (u32)(FS1_DATA_LBA + i * 8) : (u32)(FS2_DATA_LBA + i * FS2_SLOT_SECS); }
/* read/write many sectors on the LeactedFS drive (ata_* handle at most 255 per call) */
static int fs_io(int wr, u32 lba, u32 secs, void *buf) {
    u8 *p = buf;
    while (secs) {
        int n = secs > 128 ? 128 : (int)secs;
        if (!(wr ? ata_write(fs_drive, lba, n, p) : ata_read(fs_drive, lba, n, p))) return 0;
        lba += n; secs -= n; p += n * 512;
    }
    return 1;
}
static u8 fs_dirbuf[FS2_DIR_SECS * 512];
static int fs_flush_dir(void) {
    if (!fs_on_disk) return 1;
    memset(fs_dirbuf, 0, sizeof fs_dirbuf);
    memcpy(fs_dirbuf, "LDIR", 4);
    if (fs_ver == 1) {
        memcpy(fs_dirbuf + 4, fsdir, FS1_MAX * sizeof(struct fent));
        return ata_write(fs_drive, 2, 1, fs_dirbuf);
    }
    memcpy(fs_dirbuf + 16, fsdir, sizeof fsdir);
    return fs_io(1, FS2_DIR_LBA, FS2_DIR_SECS, fs_dirbuf);
}
static int fs_flush_file(int i) {
    if (!fs_on_disk) return 1;
    u32 secs = (fsdir[i].size + 511) / 512;
    if (secs && !fs_io(1, fs_data_lba(i), secs, fsdata[i])) return 0;
    return fs_flush_dir();
}
/* returns slot or -1 (full) */
static int fs_create_in(int parent, const char *name) {
    int i = fs_find_in(parent, name);
    if (i >= 0) return fs_isdir(i) ? -1 : i;
    for (i = 0; i < fs_max_files; i++) if (!fsdir[i].used) {
        memset(&fsdir[i], 0, sizeof fsdir[i]);
        fs_norm(fsdir[i].name, name);
        fsdir[i].used = FSU_USED | ((u32)parent << 8);
        memset(fsdata[i], 0, FS_SLOT);
        return i;
    }
    return -1;
}
static int fs_create(const char *name) { return fs_create_in(0, name); }
/* a new folder: slot, -1 full, -2 exists */
static int fs_mkdir(int parent, const char *name) {
    if (fs_find_in(parent, name) >= 0) return -2;
    int i = fs_create_in(parent, name);
    if (i < 0) return -1;
    fsdir[i].used |= FSU_DIR; fsdir[i].size = 0;
    return i;
}
/* 0 = ok in RAM+disk, 1 = ok RAM only (no disk), -1 = error */
static int fs_store(int i, const void *data, u32 len) {
    if (len > fs_slot_limit) len = fs_slot_limit;
    if (fsdir[i].size > len) memset(fsdata[i] + len, 0, fsdir[i].size - len);
    memcpy(fsdata[i], data, len);
    fsdir[i].size = len;
    if (!fs_on_disk) return 1;
    return fs_flush_file(i) ? 0 : -1;
}
static u8 fs_zero[4096];
static int fs_delete(int i) {
    if ((fsdir[i].used & FSU_PHYS) && fs_on_disk)            /* deleting the kernel or the loader really removes it from the disk */
        if (!fs_io(1, (fsdir[i].used & FSU_KERNEL) ? SYS_LBA : S2_LBA, 8, fs_zero)) return -1;
    memset(&fsdir[i], 0, sizeof fsdir[i]);
    if (!fs_on_disk) return 1;
    return fs_flush_dir() ? 0 : -1;
}
static int fs_delete_tree(int i) {                          /* a folder with everything inside it */
    int worst = 0;
    for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_par(k) == i + 1) { int r = fs_delete_tree(k); if (r < 0) worst = r; }
    int r = fs_delete(i);
    return r < 0 ? r : worst;
}
/* move/rename into another folder; 0 ok, 1 RAM only, -1 error, -2 would put a folder inside itself */
static int fs_move(int i, int parent, const char *name) {
    for (int p = parent; p; p = fs_par(p - 1)) if (p - 1 == i) return -2;
    fs_norm(fsdir[i].name, name);
    fsdir[i].used = (fsdir[i].used & 0xFF) | ((u32)parent << 8);
    if (!fs_on_disk) return 1;
    return fs_flush_dir() ? 0 : -1;
}
/* 0 = ok, 1 = ok RAM only, -1 = error */
static void fs_defaults(void) {
    static const char readme[] =
        "Welcome to LeactedOS " OS_VERSION " \"" OS_CODENAME "\"!\n"
        "Open Terminal and type help.\n"
        "Files live in RAM until you install\n"
        "a disk with the Installer.\n";
    int i = fs_create("README.TXT");
    if (i >= 0) { memcpy(fsdata[i], readme, sizeof readme - 1); fsdir[i].size = sizeof readme - 1; }
}
/* classify one drive: LeactedFS, FAT or unformatted */
static void drive_probe(int d) {
    struct drive *v = &drv[d];
    v->type = DT_NONE; v->fatbits = 0;
    if (!v->present) return;
    v->type = DT_EMPTY;
    u8 sec[512];
    if (ata_read(d, 1, 1, sec) && !memcmp(sec, "LEAC", 4)) { v->type = DT_LEACTED; return; }
    struct fatvol fv;
    if (fat_mount(d, &fv)) { v->type = DT_FAT; v->fatbits = fv.type; }
}
static int fs_check(void) {
    fs_on_disk = 0; fs_drive = -1;
    for (int d = 0; d < N_DRIVES; d++)
        if (drv[d].present && drv[d].type == DT_LEACTED) { fs_on_disk = 1; fs_drive = d; return 1; }
    return 0;
}
static void fs_load(void) {
    memset(fsdir, 0, sizeof fsdir);
    fs_ver = 2; fs_max_files = FS_MAX; fs_slot_limit = FS_SLOT;
    if (fs_on_disk) {
        u8 sb[512];
        int ver = ata_read(fs_drive, 1, 1, sb) ? sb[9] : 0;
        if (ver != 1 && ver != 2) { fs_on_disk = 0; fs_drive = -1; fs_defaults(); return; }   /* unknown (newer?) layout: do not touch it */
        int ok = 0;
        if (ver == 1) {
            fs_ver = 1; fs_max_files = FS1_MAX; fs_slot_limit = FS1_SLOT;
            ok = ata_read(fs_drive, 2, 1, fs_dirbuf) && !memcmp(fs_dirbuf, "LDIR", 4);
            if (ok) memcpy(fsdir, fs_dirbuf + 4, FS1_MAX * sizeof(struct fent));
        } else {
            ok = fs_io(0, FS2_DIR_LBA, FS2_DIR_SECS, fs_dirbuf) && !memcmp(fs_dirbuf, "LDIR", 4);
            if (ok) memcpy(fsdir, fs_dirbuf + 16, sizeof fsdir);
        }
        if (ok) {
            for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used) {
                if (i >= fs_max_files) { memset(&fsdir[i], 0, sizeof fsdir[i]); continue; }
                if (fsdir[i].size > fs_slot_limit) fsdir[i].size = fs_slot_limit;
                fsdir[i].name[FS_NAME - 1] = 0;
                { int p = fs_par(i); if (p && (p > FS_MAX || !fsdir[p - 1].used || !fs_isdir(p - 1) || p - 1 == i)) fsdir[i].used &= 0xFF; }   /* orphan -> top level */
                if (fs_isdir(i)) { fsdir[i].size = 0; continue; }
                u32 secs = (fsdir[i].size + 511) / 512;
                if (secs) fs_io(0, fs_data_lba(i), secs, fsdata[i]);
            }
            return;
        }
        fs_defaults();
        fs_flush_file(0);
        return;
    }
    fs_defaults();
}
static int fs_write_super(int d, u32 sectors) {
    u8 sec[512];
    memset(sec, 0, 512);
    memcpy(sec, "LEACTEDFS\x02", 10);
    u32 v[5] = { sectors, FS_MAX, FS2_SLOT_SECS, FS2_BOOT_LBA, FS2_BOOT_SECS };
    memcpy(sec + 0x10, v, sizeof v);
    return ata_write(d, 1, 1, sec);
}
#include "boot_bin.h"
/* The running system copies its own image at start-up (before any variable changes), so the Installer can write a
 * bootable disk: boot sector + stage 2 + this kernel. Layout of an installed disk (see boot/stage2.asm):
 *   LBA 0 boot sector + partition table, 1 LeactedFS super block, 3..7 directory, 8..15 stage 2, 16.. kernel image. */
static u8 sys_img[FS2_BOOT_SECS * 512];
static u32 sys_n, sys_entry, sys_bssend; static int sys_ok, boot_from_disk, boot_from_cd;
#ifndef HOST
extern char __image_start[], __image_end[], __bss_end[];
extern void _start(void);
#endif
static void sys_capture(void) {
#ifdef HOST
    sys_n = 654321; for (u32 i = 0; i < sys_n; i++) sys_img[i] = (u8)(i * 31 + (i >> 8)); memcpy(sys_img, "\x02\xB0\xAD\x1B", 4);
    sys_entry = 0x100010; sys_bssend = 0x1146880; sys_ok = 1;
#else
    u32 n = (u32)(__image_end - __image_start);
    if (n > sizeof sys_img) return;
    memcpy(sys_img, __image_start, n);
    sys_n = n; sys_entry = (u32)(unsigned long)_start; sys_bssend = (u32)(unsigned long)__bss_end; sys_ok = 1;
#endif
}
static void sys_boot_sector(u8 *sec, u32 disk_sectors) {          /* boot code + one partition (LeactedFS) + 55AA */
    memset(sec, 0, 512);
    memcpy(sec, boot_stage1, sizeof boot_stage1);
    u32 start = FS2_BOOT_LBA, len = disk_sectors - FS2_BOOT_LBA;
    sec[0x1BE] = 0x80; sec[0x1BE + 4] = 0xDA;
    memcpy(sec + 0x1BE + 8, &start, 4); memcpy(sec + 0x1BE + 12, &len, 4);
    sec[510] = 0x55; sec[511] = 0xAA;
}
static void sys_stage2(u8 *out) {                                  /* stage 2 with the image's size and entry patched in */
    memcpy(out, boot_stage2, 4096);
    u32 secs = (sys_n + 511) / 512, v[5] = { SYS_LBA, secs, sys_entry, sys_bssend, 0x100000u + secs * 512u };
    memcpy(out + 8, v, sizeof v);
}
/* ---- system files: SYSTEM\ holds KERNEL.SYS and LOADER.SYS (the real boot code on the disk), BOOT.CFG (read by
 * Leact-Loader), STARTUP.CMD (run at every start), SETTINGS.CFG and USER.CFG. They are normal files that you can edit or delete. */
static char sys_user[FS_NAME], sys_comp[FS_NAME];
static u32 sys_pass;                          /* FNV-1a hash of the login password, 0 = none */
static int safe_mode;
static int fs_find_dir(int parent, const char *name) { int i = fs_find_in(parent, name); return i >= 0 && fs_isdir(i) ? i : -1; }
static int sys_dir(void) { int i = fs_find_dir(0, "SYSTEM"); return i >= 0 ? i + 1 : 0; }
static int sys_put(int par, const char *name, u32 flags, const void *d, u32 n) {
    int i = fs_create_in(par, name);
    if (i < 0) return -1;
    fsdir[i].used |= flags; fsdir[i].size = n;
    if (n) memcpy(fsdata[i], d, n);
    return i;
}
static const char boot_cfg_txt[] = "# Leact-Loader settings. Edit and save, it is read at every boot.\n# timeout=SECONDS (0-99) or timeout=off, default=1 (desktop), 2 (LeactedCmd) or 3 (Recovery)\ntimeout=5\ndefault=1\n";
static const char startup_txt[] = "# SYSTEM\\STARTUP.CMD runs every time LeactedOS starts (not in safe mode).\n# One terminal command per line. Try:  echo Hello from STARTUP.CMD\n";
/* phys: also KERNEL.SYS / LOADER.SYS / BOOT.CFG. from_mem: the boot area is not written yet, take the data from this running image. */
static void sys_make(int phys, int from_mem) {
    int sd = fs_find_dir(0, "SYSTEM");
    if (sd < 0) sd = fs_mkdir(0, "SYSTEM");
    if (sd < 0) return;
    fsdir[sd].used |= FSU_SYS;
    int par = sd + 1;
    int st = fs_find("SETTINGS.CFG");
    if (st >= 0 && !fs_isdir(st) && fs_find_in(par, "SETTINGS.CFG") < 0) fsdir[st].used = (fsdir[st].used & 0xFF) | ((u32)par << 8) | FSU_SYS;
    if (fs_find_in(par, "STARTUP.CMD") < 0) sys_put(par, "STARTUP.CMD", FSU_SYS, startup_txt, sizeof startup_txt - 1);
    if (!phys) return;
    if (fs_find_in(par, "BOOT.CFG") < 0) sys_put(par, "BOOT.CFG", FSU_SYS, boot_cfg_txt, sizeof boot_cfg_txt - 1);
    if (fs_find_in(par, "LOADER.SYS") < 0) {
        int i = sys_put(par, "LOADER.SYS", FSU_SYS | FSU_LOADER, 0, 0);
        if (i >= 0) {
            fsdir[i].size = 4096;
            if (from_mem) sys_stage2(fsdata[i]); else fs_io(0, S2_LBA, 8, fsdata[i]);
        }
    }
    if (fs_find_in(par, "KERNEL.SYS") < 0) {
        u32 n = from_mem ? sys_n : 0;
        if (!from_mem) { u8 s2[512]; if (ata_read(fs_drive, S2_LBA, 1, s2)) memcpy(&n, s2 + 12, 4), n *= 512; }
        if (n > fs_slot_limit) n = fs_slot_limit;
        int i = sys_put(par, "KERNEL.SYS", FSU_SYS | FSU_KERNEL, 0, 0);
        if (i >= 0) {
            fsdir[i].size = n;
            if (from_mem) memcpy(fsdata[i], sys_img, n); else if (n) fs_io(0, SYS_LBA, (n + 511) / 512, fsdata[i]);
        }
    }
}
static void fs_set_sysflag(int d) { u8 sb[512]; if (ata_read(d, 1, 1, sb)) { sb[0x30] = 1; ata_write(d, 1, 1, sb); } }
/* first start with this kernel: a disk made by an older kernel gets its system files once; after that deleting them sticks */
static void sys_boot_files(void) {
    if (!fs_on_disk) { sys_make(0, 0); return; }
    if (fs_ver != 2) return;
    u8 sb[512];
    if (!ata_read(fs_drive, 1, 1, sb) || sb[0x30]) return;
    u8 s2[512]; int phys = 0; u32 ks = 0;
    if (ata_read(fs_drive, S2_LBA, 1, s2)) { memcpy(&ks, s2 + 12, 4); phys = !memcmp(s2 + 4, "LST2", 4) && ks; }
    sys_make(phys, 0);
    if (fs_flush_dir()) fs_set_sysflag(fs_drive);
}
/* Move a mounted v1 volume to the v2 layout. Files are written first, the
 * superblock last, so a power cut leaves the old volume intact.
 * Returns 1 = upgraded, 0 = failed / too small, -1 = nothing to do. */
static int fs_upgrade(void) {
    if (!fs_on_disk || fs_ver != 1) return -1;
    if (drv[fs_drive].sectors < FS2_MIN_SECTORS) return 0;
    fs_ver = 2; fs_max_files = FS_MAX; fs_slot_limit = FS_SLOT;
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used) {
        u32 secs = (fsdir[i].size + 511) / 512;
        if (secs && !fs_io(1, fs_data_lba(i), secs, fsdata[i])) goto fail;
    }
    if (!fs_flush_dir()) goto fail;
    if (!fs_write_super(fs_drive, drv[fs_drive].sectors)) goto fail;
    return 1;
fail:
    fs_ver = 1; fs_max_files = FS1_MAX; fs_slot_limit = FS1_SLOT;
    return 0;
}

/* ------------------------------------------------------------------ */
/* File references (what the File Manager hands to viewers)            */
/* ------------------------------------------------------------------ */
struct fref { int kind; int drive; u32 cluster, size; char name[48]; };   /* kind: 0 none, 1 LeactedFS slot, 2 FAT */
static u32 fref_load(const struct fref *f, u8 *buf, u32 maxlen) {
    if (f->kind == 1) {
        int i = (int)f->cluster;
        if (i < 0 || i >= FS_MAX || !fsdir[i].used) return 0;
        u32 n = fsdir[i].size < maxlen ? fsdir[i].size : maxlen;
        memcpy(buf, fsdata[i], n);
        return n;
    }
    if (f->kind == 2) {
        struct fatvol v;
        if (!fat_mount(f->drive, &v)) return 0;
        return fat_read_file(&v, f->cluster, f->size, buf, maxlen);
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Power                                                               */
/* ------------------------------------------------------------------ */
static void reboot_now(void) {
#ifndef HOST
    for (int i = 0; i < 100000 && (inb(0x64) & 2); i++) ;
    outb(0x64, 0xFE);
    struct idt_ptr z = { 0, 0 };
    __asm__ volatile("lidt %0; int3" ::"m"(z));
    for (;;) __asm__ volatile("hlt");
#endif
}

/* Blue screen: a sad face and the stop code. Used for CPU exceptions and by the 'crash' command. */
static void bsod_show(const char *stop, u32 code, u32 eip) {
    u32 bg = RGB(0, 90, 190), fg = RGB(255, 255, 255);
    clip_reset();
    rect(0, 0, W, H, bg);
    rect(60, 50, 16, 16, fg); rect(60, 98, 16, 16, fg);                 /* ':' */
    for (int y = -42; y <= 42; y += 4) rect(104 + (y * y) / 70, 80 + y, 10, 10, fg);   /* '(' */
    draw_str(60, 170, "Your Leacted PC ran into an error and needs to be", fg);
    draw_str(60, 184, "repaired or reinstalled.", fg);
    drawf(60, 224, fg, "Stop code: %s", stop);
    drawf(60, 240, fg, "Error 0x%08x at address 0x%08x", code, eip);
    draw_str(60, 280, "To repair this PC, boot the LeactedOS install CD", fg);
    draw_str(60, 294, "and reinstall.", fg);
    draw_str(60, 330, "Press any key to restart.", fg);
    flip();
}
static const char *const exc_names[20] = { "DIVIDE_ERROR", "DEBUG_EXCEPTION", "NMI", "BREAKPOINT", "OVERFLOW", "BOUND_RANGE_EXCEEDED", "INVALID_OPCODE", "DEVICE_NOT_AVAILABLE",
    "DOUBLE_FAULT", "COPROCESSOR_OVERRUN", "INVALID_TSS", "SEGMENT_NOT_PRESENT", "STACK_FAULT", "GENERAL_PROTECTION_FAULT", "PAGE_FAULT", "RESERVED", "FPU_ERROR", "ALIGNMENT_CHECK", "MACHINE_CHECK", "SIMD_FPU_ERROR" };
static void bsod_halt(const char *stop, u32 code, u32 eip) {      /* show it, wait for a key, restart (the PC build only) */
    bsod_show(stop, code, eip);
#ifndef HOST
    while (kq_pop()) {}
    for (;;) { input_poll(); if (kq_pop()) reboot_now(); }
#endif
}
void kernel_exception(u32 *fr) {                    /* fr: vector, error code, EIP (pushed by boot.S and the CPU) */
    u32 n = fr[0];
    bsod_halt(n < 20 ? exc_names[n] : "UNKNOWN_EXCEPTION", fr[1], fr[2]);
}
static void power_off(void) {
#ifndef HOST
    outw(0x604, 0x2000); outw(0xB004, 0x2000); outw(0x4004, 0x3400);
    rect(0, 0, W, H, 0);
    draw_str_c(W / 2, H / 2 - 4, "It is now safe to turn off your computer.", RGB(255, 140, 0));
    flip();
    for (;;) __asm__ volatile("cli; hlt");
#endif
}

/* ------------------------------------------------------------------ */
/* Window manager                                                      */
/* ------------------------------------------------------------------ */
enum { A_TERM, A_NOTE, A_PAINT, A_FILES, A_CLOCK, A_ABOUT, A_INSTALL, A_SETTINGS, A_TASK, A_CALC, A_BROWSER, A_OPENWITH, A_HEX, A_IMG, A_SOUND, A_STORE, A_ALPINST, A_EXT0, A_EXT1, A_EXT2, A_EXT3, N_APPS };
#define N_EXT 4                  /* loaded apps (.lapp) that can run at once */
#define N_PIN A_OPENWITH         /* apps shown in menus, launcher and on the desktop */
static void theme_apply(int id);
static void settings_save(void);
static void sound_draw(int x, int y, int w, int h);
static void sound_click(int rx, int ry);
static void sound_key(int k);
static void store_draw(int x, int y, int w, int h);
static void store_click(int rx, int ry);
static void store_key(int k);
static void store_open(void);
static void store_close(void);
static void sound_set_vol(int v);
struct fref;
static void sound_play_fref(const struct fref *f);

struct win { int open, min, x, y, w, h; const char *title; };
static struct win wins[N_APPS] = {
    [A_TERM]    = { 0, 0, 90, 24, 468, 340, "Terminal" },
    [A_NOTE]    = { 0, 0, 150, 50, 420, 300, "Notepad" },
    [A_PAINT]   = { 0, 0, 60, 20, 464, 372, "Paint" },
    [A_FILES]   = { 0, 0, 40, 30, 560, 360, "File Manager" },
    [A_CLOCK]   = { 0, 0, 330, 40, 260, 310, "Clock" },
    [A_ABOUT]   = { 0, 0, 200, 60, 340, 288, "About LeactedOS" },
    [A_INSTALL] = { 0, 0, 140, 70, 380, 250, "LeactedOS Installer" },
    [A_SETTINGS] = { 0, 0, 120, 30, 380, 392, "Settings" },
    [A_TASK]    = { 0, 0, 100, 30, 380, 336, "Task Manager" },
    [A_CALC]    = { 0, 0, 260, 40, 232, 300, "Calculator" },
    [A_BROWSER] = { 0, 0, 20, 8, 600, 412, "Browser" },
    [A_OPENWITH] = { 0, 0, 170, 40, 300, 342, "Open With" },
    [A_HEX]     = { 0, 0, 120, 50, 380, 330, "Hex Viewer" },
    [A_IMG]     = { 0, 0, 90, 40, 440, 360, "Image Viewer" },
    [A_SOUND]   = { 0, 0, 130, 60, 360, 258, "Sound" },
    [A_STORE]   = { 0, 0, 60, 30, 520, 392, "App Store" },
    [A_ALPINST] = { 0, 0, 130, 50, 420, 330, "Install LeactedOS Alpine" },
};
static const char *app_names[N_APPS] = { "Terminal", "Notepad", "Paint", "File Manager", "Clock", "About", "Installer", "Settings", "Task Manager", "Calculator", "Browser", "Open With", "Hex Viewer", "Image Viewer", "Sound", "App Store", "Alpine Installer" };
static int zo[N_APPS], nz;

#define TITLE_H 22
#define CX(a) (wins[a].x + 3)
#define CY(a) (wins[a].y + 3 + TITLE_H)
#define CW(a) (wins[a].w - 6)
#define CH(a) (wins[a].h - 6 - TITLE_H)

static int top_app(void) {
    for (int i = nz - 1; i >= 0; i--) if (!wins[zo[i]].min) return zo[i];
    return -1;
}
static int desk_focus;
/* true while an app has captured the mouse: it is the top window, nothing else owns the keyboard and the user has not pressed Ctrl+Alt */
static int mouse_captured(void) {
    if (mcap_want < A_EXT0 || mcap_off) return 0;
    if (!wins[mcap_want].open || wins[mcap_want].min) return 0;
    return top_app() == mcap_want && !desk_focus;
}
static void z_remove(int a) {
    int j = 0;
    for (int i = 0; i < nz; i++) if (zo[i] != a) zo[j++] = zo[i];
    nz = j;
}
static void raise_app(int a) { z_remove(a); zo[nz++] = a; wins[a].min = 0; }

static void app_init(int a);
static void alpinst_closed(void);
static int cmd_mode;                    /* LeactedCmd: full-screen command line, no desktop */
static void tputs(const char *s);
static void open_app(int a) {
    if (cmd_mode && a != A_TERM) { tputs("That needs the desktop. Type: desktop\n"); return; }
    if (!wins[a].open) { wins[a].open = 1; app_init(a); }
    raise_app(a);
}
static void xapp_on_close(int a);
static int br_wait;
static void http_cancel(void);
static void close_app(int a) {
    if (a == A_STORE && wins[a].open) store_close();
    if (a == A_ALPINST && wins[a].open) alpinst_closed();
    if (a == A_BROWSER && br_wait) { http_cancel(); br_wait = 0; }
    if (a >= A_EXT0 && wins[a].open) xapp_on_close(a);
    if (a == mcap_want) { mcap_want = -1; mcap_off = 0; mrel_x = mrel_y = mrel_w = 0; }   /* the mouse goes back to the desktop */
    wins[a].open = 0; wins[a].min = 0; z_remove(a);
}

/* ------------------------------------------------------------------ */
/* Loadable apps (.lapp): slots, kernel API, event dispatch            */
/* ------------------------------------------------------------------ */
#define APP_FILE_MAX LAPP_BIG_FILE            /* biggest .lapp file we load (small apps are far below it) */
typedef int (*lapp_entry_fn)(const struct leact_api *, const struct leact_event *);
struct xapp { int used, want_close, big; u32 entry; u8 *mem; char title[25]; lapp_entry_fn native; };
static struct xapp xapp[N_EXT];
static u8 app_mem[N_EXT][LAPP_MAX_MEM] __attribute__((aligned(16)));
static u8 app_big[LAPP_BIG_MEM] __attribute__((aligned(4096)));      /* memory of the one big app (API 2) that may run */
static u8 app_tmp[APP_FILE_MAX];
static int xdraw, xox, xoy, xcur = -1;        /* drawing allowed / origin / running slot */
static const char *lapp_run_fref(const struct fref *f);
static void tputc(char c);

static u32 xrng = 2463534242u; static int xrng_seeded;
static u32 x_rand(void) {
    if (!xrng_seeded) { xrng ^= ticks * 2654435761u; if (!xrng) xrng = 1; xrng_seeded = 1; }
    xrng ^= xrng << 13; xrng ^= xrng >> 17; xrng ^= xrng << 5;
    return xrng;
}
#define XC(v) ((v) < -100000 ? -100000 : (v) > 100000 ? 100000 : (v))      /* app coordinates and sizes are clamped: no integer overflow */
static void x_rect(int x, int y, int w, int h, u32 c) { if (xdraw) rect(xox + XC(x), xoy + XC(y), XC(w), XC(h), c); }
static void x_frame(int x, int y, int w, int h, u32 c) { if (xdraw) frame(xox + XC(x), xoy + XC(y), XC(w), XC(h), c); }
static void x_line(int x0, int y0, int x1, int y1, u32 c) {
    if (xdraw && x0 > -4000 && x0 < 4000 && y0 > -4000 && y0 < 4000 && x1 > -4000 && x1 < 4000 && y1 > -4000 && y1 < 4000)
        line(xox + x0, xoy + y0, xox + x1, xoy + y1, c);
}
static void x_circle(int cx, int cy, int r, u32 c) { if (xdraw && r >= 0 && r <= 300) fill_circle(xox + XC(cx), xoy + XC(cy), r, c); }
static void x_circle_aa(int cx, int cy, int r, u32 c) { if (xdraw && r >= 0 && r <= 300) fill_circle_aa(xox + XC(cx), xoy + XC(cy), r, c); }
static void x_ring_aa(int cx, int cy, int r, int t, u32 c) { if (xdraw && r >= 0 && r <= 300) ring_circle_aa(xox + XC(cx), xoy + XC(cy), r, t, c); }
static void x_rrect(int x, int y, int w, int h, int r, int t, u32 c) { if (xdraw && w <= 4000 && h <= 4000) rrect_aa(xox + XC(x), xoy + XC(y), w, h, r, t, c); }
static void x_line_aa(int x0, int y0, int x1, int y1, u32 c) {
    if (xdraw && x0 > -4000 && x0 < 4000 && y0 > -4000 && y0 < 4000 && x1 > -4000 && x1 < 4000 && y1 > -4000 && y1 < 4000)
        line_aa(xox + x0, xoy + y0, xox + x1, xoy + y1, c);
}
static void x_pixel(int x, int y, u32 c) { if (xdraw) pset(xox + XC(x), xoy + XC(y), c); }
static int x_text(int x, int y, const char *s, u32 c) { if (!xdraw || !s) return x; return draw_str_s(xox + XC(x), xoy + XC(y), s, c, 1) - xox; }
static int x_text_scaled(int x, int y, const char *s, u32 c, int sc) {
    if (!xdraw || !s) return x;
    if (sc < 1) sc = 1;
    if (sc > 8) sc = 8;
    return draw_str_s(xox + XC(x), xoy + XC(y), s, c, sc) - xox;
}
static void x_button(int x, int y, int w, int h, const char *l, int pr) { if (xdraw && l) button(xox + XC(x), xoy + XC(y), XC(w), XC(h), l, pr ? 1 : 0); }
static void x_blit(int x, int y, int w, int h, const u32 *src) {
    if (xdraw && src && w > 0 && h > 0 && w <= MAXW && h <= MAXH) blit_argb(xox + XC(x), xoy + XC(y), w, h, src);
}
static u32 x_ticks(void) { return ticks; }
static void x_beep(u32 hz, u32 ms) { beep(hz, ms > 1000 ? 1000 : ms); }
static void x_set_title(const char *t) { if (xcur >= 0 && t) kstrcpy(xapp[xcur].title, t, sizeof xapp[xcur].title); }
static void x_close(void) { if (xcur >= 0) xapp[xcur].want_close = 1; }
static void x_log(const char *t) { if (t) for (int i = 0; t[i] && i < 200; i++) tputc(t[i]); }
static int x_file_read(const char *name, void *buf, u32 max) {
    int i = name ? fs_find(name) : -1;
    if (i < 0 || !buf) return -1;
    u32 n = fsdir[i].size < max ? fsdir[i].size : max;
    memcpy(buf, fsdata[i], n);
    return (int)n;
}
static int x_file_write(const char *name, const void *buf, u32 len) {
    if (!name || !*name || (len && !buf) || len > fs_slot_limit) return -1;
    int i = fs_create(name);
    if (i < 0 || (fsdir[i].used & FSU_SYS)) return -1;
    return fs_store(i, buf, len) < 0 ? -1 : 0;
}
static int x_file_delete(const char *name) {
    int i = name ? fs_find(name) : -1;
    if (i < 0 || fs_isdir(i) || (fsdir[i].used & FSU_SYS)) return -1;
    return fs_delete(i) < 0 ? -1 : 0;
}
static int x_file_name(int idx, char *out, u32 max) {
    int k = 0;
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used && !fs_par(i) && !fs_isdir(i) && !(fsdir[i].used & FSU_SYS)) {
        if (k++ != idx) continue;
        if (out && max) kstrcpy(out, fsdir[i].name, (int)max);
        return (int)fsdir[i].size;
    }
    return -1;
}

/* ---- big files for API 2 apps: LeactedFS root, then FAT drives (root and first-level folders) ---- */
struct bigf { int used, owner, kind, drive; u32 first, size, cidx, ccl; struct fatvol v; };
static struct bigf bigf[4];
static u8 bf_cbuf[65536]; static int bf_cdrive = -1; static u32 bf_ccl;
static int bf_eq(const char *a, const char *b) { for (; *a && *b; a++, b++) if (klower(*a) != klower(*b)) return 0; return *a == *b; }
static int x_bigfile_open(const char *name) {
    if (!name || !*name) return -1;
    int h = 0; while (h < 4 && bigf[h].used) h++;
    if (h == 4) return -1;
    struct bigf *b = &bigf[h]; memset(b, 0, sizeof *b);
    int i = fs_find(name);
    if (i >= 0 && !fs_isdir(i)) { b->kind = 1; b->first = (u32)i; b->size = fsdir[i].size; b->used = 1; b->owner = xcur; return h; }
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present) continue;
        struct fatvol v; if (!fat_mount(d, &v)) continue;
        struct dent ent[96]; struct dent sub[96];
        int n = fat_readdir(&v, v.root_cluster, ent, 96);
        for (int k = 0; k < n; k++) if (!ent[k].isdir && bf_eq(ent[k].name, name)) { b->kind = 2; b->drive = d; b->first = ent[k].cluster; b->size = ent[k].size; b->v = v; b->used = 1; b->owner = xcur; return h; }
        for (int k = 0; k < n; k++) if (ent[k].isdir && ent[k].cluster >= 2) {
            int m = fat_readdir(&v, ent[k].cluster, sub, 96);
            for (int q = 0; q < m; q++) if (!sub[q].isdir && bf_eq(sub[q].name, name)) { b->kind = 2; b->drive = d; b->first = sub[q].cluster; b->size = sub[q].size; b->v = v; b->used = 1; b->owner = xcur; return h; }
        }
    }
    return -1;
}
static u32 x_bigfile_size(int h) { return h >= 0 && h < 4 && bigf[h].used ? bigf[h].size : 0; }
static void x_bigfile_close(int h) { if (h >= 0 && h < 4) bigf[h].used = 0; }
static int x_bigfile_read(int h, u32 off, void *buf, u32 len) {
    if (h < 0 || h >= 4 || !bigf[h].used || !buf) return 0;
    struct bigf *b = &bigf[h];
    if (off >= b->size) return 0;
    if (len > b->size - off) len = b->size - off;
    if (b->kind == 1) { memcpy(buf, fsdata[b->first] + off, len); return (int)len; }
    const struct fatvol *v = &b->v; u32 csz = v->spc * 512, got = 0; u8 *o = buf;
    if (csz > sizeof bf_cbuf || !b->first) return 0;
    u32 idx = off / csz;
    if (!b->ccl || idx < b->cidx) { b->cidx = 0; b->ccl = b->first; }
    while (b->cidx < idx && b->ccl >= 2) { b->ccl = fat_next(v, b->ccl); b->cidx++; }
    while (got < len && b->ccl >= 2) {
        u32 in = (off + got) % csz, n = csz - in < len - got ? csz - in : len - got;
        if (in == 0 && n == csz) { if (!ata_read(v->drive, v->data_lba + (b->ccl - 2) * v->spc, (int)v->spc, o + got)) break; }
        else {
            if (bf_cdrive != v->drive || bf_ccl != b->ccl) {
                if (!ata_read(v->drive, v->data_lba + (b->ccl - 2) * v->spc, (int)v->spc, bf_cbuf)) { bf_cdrive = -1; break; }
                bf_cdrive = v->drive; bf_ccl = b->ccl;
            }
            memcpy(o + got, bf_cbuf + in, n);
        }
        got += n;
        if ((off + got) % csz == 0) { b->ccl = fat_next(v, b->ccl); b->cidx++; }
    }
    return (int)got;
}
static int area_x0, area_y0, area_y1;
static void clamp_win(struct win *w);
static void x_screen(int *w, int *h) { if (w) *w = W; if (h) *h = H; }
static void x_set_size(int w, int h) {                  /* resize this app's window contents (API 2) */
    if (xcur < 0) return;
    if (w < 64) w = 64;
    if (h < 48) h = 48;
    if (w > W - 6) w = W - 6;
    if (h > area_y1 - area_y0 - 6 - TITLE_H) h = area_y1 - area_y0 - 6 - TITLE_H;
    struct win *wn_ = &wins[A_EXT0 + xcur];
    wn_->w = w + 6; wn_->h = h + 6 + TITLE_H;
    clamp_win(wn_);
    if (wn_->x + wn_->w > W) wn_->x = W - wn_->w;
    if (wn_->y + wn_->h > area_y1) wn_->y = area_y1 - wn_->h;
    if (wn_->x < area_x0) wn_->x = area_x0;
    if (wn_->y < area_y0) wn_->y = area_y0;
}
static int x_key_held(int code) { return code >= 0 && code < 256 && kheld[code]; }
/* API 3: mouse capture. While captured the arrow is hidden and frozen, clicks no longer reach the desktop and the app
 * reads relative motion itself. The user can always take the mouse back with Ctrl+Alt (clicking the window gives it again). */
static void x_mouse_capture(int on) {
    if (xcur < 0) return;
    if (on) { if (mcap_want != A_EXT0 + xcur) { mrel_x = mrel_y = mrel_w = 0; } mcap_want = A_EXT0 + xcur; }
    else if (mcap_want == A_EXT0 + xcur) { mcap_want = -1; mcap_off = 0; }
}
static void x_mouse_rel(int *dx, int *dy) {
    if (dx) *dx = mrel_x;
    if (dy) *dy = mrel_y;
    mrel_x = mrel_y = 0;
}
static int x_mouse_buttons(void) { return mbtn & 7; }
static int x_mouse_wheel(void) { int w = mrel_w; mrel_w = 0; return w; }
static void x_blit_scaled(int x, int y, int dw, int dh, const u32 *src, int sw, int sh) { if (xdraw && src) blit_scaled(xox + XC(x), xoy + XC(y), dw, dh, src, sw, sh); }
static int x_storage_path_ok(const char *path, int allow_empty) {
    if (!path) return 0;
    if (!*path) return allow_empty;
    if (*path == '/' || *path == '\\') return 0;
    int total = 0, component = 0;
    char comp[44];
    while (*path) {
        char c = *path++;
        if (++total > 127 || c < 32 || c == ':') return 0;
        if (c == '/' || c == '\\') {
            comp[component] = 0;
            if (!component || !kstrcmp(comp, ".") || !kstrcmp(comp, "..")) return 0;
            component = 0;
        } else {
            if (component >= 42) return 0;
            comp[component++] = c;
        }
    }
    comp[component] = 0;
    return component && kstrcmp(comp, ".") && kstrcmp(comp, "..");
}
static int x_storage_info(const char *path, u32 *size, int *isdir) {
    if (!x_storage_path_ok(path, 0) || !size || !isdir) return -1;
    return fat_storage_info(path, size, isdir);
}
static int x_storage_read(const char *path, u32 off, void *buf, u32 len) {
    if (!x_storage_path_ok(path, 0) || (len && !buf) || len > LAPP_BIG_FILE) return -1;
    return fat_storage_read(path, off, buf, len);
}
static int x_storage_write(const char *path, const void *buf, u32 len) {
    if (!x_storage_path_ok(path, 0) || (len && !buf) || len > LAPP_BIG_FILE) return -1;
    return fat_storage_write(path, buf, len);
}
static int x_storage_delete(const char *path) {
    if (!x_storage_path_ok(path, 0)) return -1;
    return fat_storage_delete(path);
}
static int x_storage_mkdir(const char *path) {
    if (!x_storage_path_ok(path, 0)) return -1;
    return fat_storage_mkdir(path);
}
static int x_storage_list(const char *path, u32 index, char *name, u32 max, int *isdir) {
    if (!x_storage_path_ok(path, 1) || !name || !max || max > 255 || !isdir) return -1;
    return fat_storage_list(path, index, name, max, isdir);
}
/* API v5: one big block of free RAM (above the kernel, below the top of memory) for apps that need lots of it, e.g. the Alpine VM.
 * Only one big app runs at a time, so it is simply shared. Returns 0 (size 0) when the memory size is unknown or too small. */
/* API v6: network for apps (thin wrappers around net.h; every handle belongs to the app that opened it) */
static int xtcp_owner[NT] = {-1, -1, -1, -1}, xtcp_closing[NT];
static int xdns_owner = -1; static char xdns_name[64];
static int x_net_up(void) { return net_ip != 0; }
static int x_tcp_ok(int h) { return xcur >= 0 && h >= 0 && h < NT && xtcp_owner[h] == xcur && tcps[h].used; }
static int x_dns_lookup(const char *name, u32 *ip) {
    if (xcur < 0 || !name || !ip || !net_ip) return -1;
    if (xdns_owner != xcur || kstrcmp(xdns_name, name)) {
        if (dns_state == 1 && xdns_owner >= 0) return 0;              /* another lookup is running: wait for it */
        kstrcpy(xdns_name, name, sizeof xdns_name); xdns_owner = xcur;
        int r = dns_start(name);
        if (r == 2) { *ip = dns_ip; xdns_owner = -1; return 1; }
        if (r == 3) { xdns_owner = -1; return -1; }
        return 0;
    }
    if (dns_state == 1) return 0;
    xdns_owner = -1;
    if (dns_state == 2) { *ip = dns_ip; return 1; }
    return -1;
}
static int x_tcp_connect(u32 ip, u16 port) {
    if (xcur < 0 || !net_ip) return -1;
    int h = tcp_open(ip, port);
    if (h >= 0) { xtcp_owner[h] = xcur; xtcp_closing[h] = 0; }
    return h;
}
static int x_tcp_state(int h) {
    if (!x_tcp_ok(h)) return 2;
    if (tcps[h].st == T_SYN_SENT) return 0;
    return tcp_connected(h) ? 1 : 2;
}
static int x_tcp_send(int h, const void *buf, int n) {
    if (!x_tcp_ok(h) || n < 0 || (n && !buf)) return -1;
    if (tcps[h].st == T_SYN_SENT) return 0;
    return tcp_write(h, (const u8 *)buf, n);
}
static int x_tcp_recv(int h, void *buf, int max) { return x_tcp_ok(h) && buf && max > 0 ? tcp_read(h, (u8 *)buf, max) : 0; }
static int x_tcp_eof(int h) { return !x_tcp_ok(h) || tcp_eof(h); }
static void x_tcp_close(int h) { if (x_tcp_ok(h)) { if (tcps[h].st == T_SYN_SENT) { tcp_free(h); xtcp_owner[h] = -1; } else { tcp_close(h); xtcp_closing[h] = 1; } } }
static void xtcp_sweep(void) {                 /* once per frame: free handles that finished closing, and handles of apps that are gone */
    for (int h = 0; h < NT; h++) {
        if (xtcp_owner[h] < 0) continue;
        int gone = !xapp[xtcp_owner[h]].used;
        if (!tcps[h].used) { xtcp_owner[h] = -1; continue; }
        if (gone) { tcp_free(h); xtcp_owner[h] = -1; continue; }
        if (xtcp_closing[h] && (tcps[h].st == T_CLOSED || (tcps[h].fin_sent && tcps[h].fin_rcvd))) { tcp_free(h); xtcp_owner[h] = -1; }
    }
}
static void *x_huge_mem(u32 *size) {
#ifdef HOST
    static u8 *host_huge;
    if (!host_huge) host_huge = calloc(1, 96u << 20);
    if (size) *size = host_huge ? (96u << 20) : 0;
    return host_huge;
#else
    u32 kb = mem_kb > 1048576u ? 1048576u : mem_kb;                  /* use at most 1 GB */
    u32 base = ((u32)(uintptr_t)__bss_end + 0xFFFFFu) & ~0xFFFFFu;
    u32 top = kb * 1024u;
    if (!kb || top < base + (8u << 20)) { if (size) *size = 0; return 0; }
    top -= 1u << 20;                                                  /* keep 1 MB spare at the very top */
    if (size) *size = top - base;
    return (void *)(uintptr_t)base;
#endif
}
static struct leact_api xapi = {
    .size = sizeof(struct leact_api), .version = LAPP_API_VERSION,
    .rect = x_rect, .frame = x_frame, .line = x_line, .circle = x_circle, .pixel = x_pixel,
    .text = x_text, .text_scaled = x_text_scaled, .button = x_button, .blit = x_blit,
    .ticks = x_ticks, .rand = x_rand, .beep = x_beep, .set_title = x_set_title, .close = x_close, .log = x_log,
    .file_read = x_file_read, .file_write = x_file_write, .file_delete = x_file_delete, .file_name = x_file_name,
    .key_held = x_key_held, .blit_scaled = x_blit_scaled, .screen_size = x_screen, .set_size = x_set_size,
    .mouse_capture = x_mouse_capture, .mouse_rel = x_mouse_rel, .mouse_buttons = x_mouse_buttons, .mouse_wheel = x_mouse_wheel,
    .bigfile_open = x_bigfile_open, .bigfile_size = x_bigfile_size, .bigfile_read = x_bigfile_read, .bigfile_close = x_bigfile_close,
    .storage_info = x_storage_info, .storage_read = x_storage_read, .storage_write = x_storage_write,
    .storage_delete = x_storage_delete, .storage_mkdir = x_storage_mkdir, .storage_list = x_storage_list,
    .huge_mem = x_huge_mem,
    .circle_aa = x_circle_aa, .ring_aa = x_ring_aa, .rrect = x_rrect, .line_aa = x_line_aa,
    .net_up = x_net_up, .dns_lookup = x_dns_lookup, .tcp_connect = x_tcp_connect, .tcp_state = x_tcp_state,
    .tcp_send = x_tcp_send, .tcp_recv = x_tcp_recv, .tcp_eof = x_tcp_eof, .tcp_close = x_tcp_close,
};

/* deliver one event to the app living in window slot a */
static int xcall(int a, int type, int x, int y, int key, int btn) {
    int s = a - A_EXT0;
    if (s < 0 || s >= N_EXT || !xapp[s].used) return 0;
    struct xapp *p = &xapp[s];
    struct leact_event ev = { type, x, y, key, btn, CW(a), CH(a) };
    xapi.c_face = C_FACE; xapi.c_text = C_TEXT; xapi.c_light = C_LIGHT; xapi.c_dark = C_DARK;
    int prev = xcur, r = 0;
    xcur = s;
    if (p->native) r = p->native(&xapi, &ev);
#ifndef HOST
    else r = ((lapp_entry_fn)(uintptr_t)(p->mem + p->entry))(&xapi, &ev);
#endif
    xcur = prev;
    return r;
}
static void xapp_on_close(int a) {
    int s = a - A_EXT0;
    if (s < 0 || s >= N_EXT || !xapp[s].used) return;
    xcall(a, EV_CLOSE, 0, 0, 0, 0);
    for (int h = 0; h < 4; h++) if (bigf[h].used && bigf[h].owner == s) bigf[h].used = 0;
    xapp[s].used = 0; xapp[s].want_close = 0; xapp[s].native = 0;
}
static void xapp_reap(void) {
    for (int s = 0; s < N_EXT; s++) if (xapp[s].used && xapp[s].want_close) close_app(A_EXT0 + s);
}
static void xapp_tick(void) {
    xtcp_sweep();
    for (int s = 0; s < N_EXT; s++) if (xapp[s].used && wins[A_EXT0 + s].open) xcall(A_EXT0 + s, EV_TICK, 0, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Terminal                                                            */
/* ------------------------------------------------------------------ */
#define TCMAX 158                /* widest console: LeactedCmd, full screen at 1280 wide */
static int tc_n = 56, tr_n = 29;   /* columns / visible rows (desktop Terminal 56x29, LeactedCmd 78x46) */
#define TC tc_n
#define TR tr_n
#define TB 300                   /* rows kept (scrollback) */
#define ILMAX 96
#define NHIST 32
static char tg[TB][TCMAX + 1];
static int tcol, trow, tscroll;
static char iline[ILMAX + 1]; static int ilen;
static char hist[NHIST][ILMAX + 1]; static int nhist, hpos;
static int is_root;

static void tclear(void) { memset(tg, 0, sizeof tg); tcol = 0; trow = 0; tscroll = 0; }
static void tnl(void) {
    tcol = 0; trow++; tscroll = 0;
    if (trow >= TB) { memmove(tg[0], tg[1], (TB - 1) * (TCMAX + 1)); memset(tg[TB - 1], 0, TCMAX + 1); trow = TB - 1; }
}
static void tputc(char c) {
    if (c == '\n') { tnl(); return; }
    if (c == '\r') return;
    if (c == '\t') c = ' ';
    if ((u8)c < 32 || (u8)c > 126) c = '.';
    if (tcol >= TC) tnl();
    tg[trow][tcol++] = c; tg[trow][tcol] = 0;
}
static void tputs(const char *s) { while (*s) tputc(*s++); }
static void tprintf(const char *f, ...) {
    char b[160]; va_list ap; va_start(ap, f); kvsnprintf(b, sizeof b, f, ap); va_end(ap); tputs(b);
}

/* ------------------------------------------------------------------ */
/* CPU virtualization capability probe                                 */
/* ------------------------------------------------------------------ */
static int cpu_has_cpuid(void) {
#ifdef HOST
    return 1;
#else
    u32 before, after, toggled;
    __asm__ volatile("pushfl; popl %0" : "=r"(before));
    toggled = before ^ (1u << 21);
    __asm__ volatile("pushl %0; popfl" : : "r"(toggled) : "cc");
    __asm__ volatile("pushfl; popl %0" : "=r"(after));
    __asm__ volatile("pushl %0; popfl" : : "r"(before) : "cc");
    return ((before ^ after) & (1u << 21)) != 0;
#endif
}

static void cpu_cpuid(u32 leaf, u32 subleaf, u32 *a, u32 *b, u32 *c, u32 *d) {
    __asm__ volatile("cpuid"
        : "=a"(*a), "=b"(*b), "=c"(*c), "=d"(*d)
        : "a"(leaf), "c"(subleaf));
}

static void cmd_vmprobe(void) {
    if (!cpu_has_cpuid()) {
        tputs("CPUID is unavailable; cannot probe virtualization features.\n");
        return;
    }

    u32 a, b, c, d;
    cpu_cpuid(0, 0, &a, &b, &c, &d);
    char vendor[13];
    memcpy(vendor, &b, 4); memcpy(vendor + 4, &d, 4); memcpy(vendor + 8, &c, 4);
    vendor[12] = 0;
    u32 max_basic = a;
    int vmx = 0, svm = 0, hypervisor = 0;
    if (max_basic >= 1) {
        cpu_cpuid(1, 0, &a, &b, &c, &d);
        vmx = (c & (1u << 5)) != 0;
        hypervisor = (c & (1u << 31)) != 0;
    }
    cpu_cpuid(0x80000000u, 0, &a, &b, &c, &d);
    if (a >= 0x80000001u) {
        cpu_cpuid(0x80000001u, 0, &a, &b, &c, &d);
        svm = (c & (1u << 2)) != 0;
    }

    tputs("CPU virtualization capability probe (not a VM launch test)\n");
    tprintf("CPU: %s\nVMX: %s  SVM: %s  Hypervisor: %s\n",
        vendor, vmx ? "exposed" : "not exposed",
        svm ? "exposed" : "not exposed", hypervisor ? "detected" : "not detected");
    tputs("VMX/SVM exposure does not confirm nested virtualization is enabled.\n");
}

/* ------------------------------------------------------------------ */
/* Paths for the terminal: drives C:-F:, folders on FAT, LeactedFS     */
/*  drive -1 = the mounted LeactedFS volume (or the RAM disk, R:)      */
/* ------------------------------------------------------------------ */
#define FM_RAM 4                        /* pseudo drive R: (files held in RAM) */
#define TP_DEPTH 12
struct tpath { int drive, depth; u32 stack[TP_DEPTH + 1]; char rel[64]; };
static struct tpath tcwd = { -1, 0, { 0 }, "" };
static struct dent tp_ents[MAX_DENT];
static u8 tbuf[FS_SLOT + 1];

static char tp_letter(int drive) { return drive < 0 ? (fs_on_disk ? (char)('C' + fs_drive) : 'R') : (char)('C' + drive); }
static void tp_root(struct tpath *p, int drive) { p->drive = drive; p->depth = 0; p->stack[0] = 0; p->rel[0] = 0; }
static void tp_show(const struct tpath *p, char *out, int max) { ksnprintf(out, max, "%c:\\%s", tp_letter(p->drive), p->rel); }
static int tp_push(struct tpath *p, const char *name, u32 cluster) {
    int rl = slen(p->rel), nl = slen(name);
    if (p->depth >= TP_DEPTH || rl + nl + 2 >= (int)sizeof p->rel) return 0;
    p->stack[++p->depth] = cluster;
    memcpy(p->rel + rl, name, nl); p->rel[rl + nl] = '\\'; p->rel[rl + nl + 1] = 0;
    return 1;
}
static void tp_pop(struct tpath *p) {
    if (!p->depth) return;
    p->depth--;
    int rl = slen(p->rel) - 1;                    /* drop the trailing backslash, then the last name */
    while (rl > 0 && p->rel[rl - 1] != '\\') rl--;
    p->rel[rl > 0 ? rl : 0] = 0;
}
static int tp_ieq(const char *a, const char *b) {
    for (; *a && kupper(*a) == kupper(*b); a++, b++) ;
    return *a == *b;
}
static int tp_less(const struct dent *a, const struct dent *b) {      /* folders first, then by name */
    if (a->isdir != b->isdir) return a->isdir;
    for (int i = 0;; i++) {
        char x = kupper(a->name[i]), y = kupper(b->name[i]);
        if (x != y) return x < y;
        if (!x) return 0;
    }
}
static void tp_sort(struct dent *e, int n) {
    for (int i = 1; i < n; i++) {
        struct dent t = e[i]; int j = i - 1;
        while (j >= 0 && tp_less(&t, &e[j])) { e[j + 1] = e[j]; j--; }
        e[j + 1] = t;
    }
}
/* entries of a folder; -1 if the drive cannot be read */
static int tp_list(const struct tpath *p, struct dent *out, int max) {
    int n = 0;
    if (p->drive < 0) {
        int par = (int)p->stack[p->depth];                    /* LeactedFS: stack holds folder ids (slot + 1) */
        for (int i = 0; i < FS_MAX && n < max; i++) if (fsdir[i].used && fs_par(i) == par) {
            kstrcpy(out[n].name, fsdir[i].name, sizeof out[n].name);
            out[n].size = fsdir[i].size; out[n].isdir = fs_isdir(i) ? 1 : 0; out[n].cluster = (u32)(out[n].isdir ? i + 1 : i); n++;
        }
        return n;
    }
    if (p->drive >= N_DRIVES || !drv[p->drive].present || drv[p->drive].type != DT_FAT) return -1;
    struct fatvol v;
    if (!fat_mount(p->drive, &v)) return -1;
    return fat_readdir(&v, p->stack[p->depth], out, max);
}
/* 0 = folder (in *out), 1 = file (its folder in *out, entry in *fe),
 * -1 not found, -2 drive not usable, -3 not a folder, -4 path too deep */
static int tp_resolve(const char *arg, struct tpath *out, struct dent *fe) {
    struct tpath p = tcwd;
    const char *s = arg;
    if (s[0] && s[1] == ':') {
        char L = kupper(s[0]);
        if (L == 'R' && !fs_on_disk) tp_root(&p, -1);
        else if (L >= 'C' && L < 'C' + N_DRIVES && drv[L - 'C'].present) {
            int d = L - 'C';
            if (fs_on_disk && d == fs_drive) tp_root(&p, -1);
            else if (drv[d].type == DT_FAT) tp_root(&p, d);
            else return -2;
        } else return -2;
        s += 2;
    } else if (*s == '/' || *s == '\\') tp_root(&p, p.drive);
    int is_file = 0;
    while (*s) {
        while (*s == '/' || *s == '\\') s++;
        if (!*s) break;
        char comp[48]; int n = 0;
        while (*s && *s != '/' && *s != '\\') { if (n < 47) comp[n++] = *s; s++; }
        comp[n] = 0;
        if (is_file) return -3;
        if (!kstrcmp(comp, ".")) continue;
        if (!kstrcmp(comp, "..")) { tp_pop(&p); continue; }
        int cnt = tp_list(&p, tp_ents, MAX_DENT);
        if (cnt < 0) return -2;
        int k = 0;
        while (k < cnt && !tp_ieq(tp_ents[k].name, comp)) k++;
        if (k == cnt) return -1;
        if (tp_ents[k].isdir) { if (!tp_push(&p, tp_ents[k].name, tp_ents[k].cluster)) return -4; }
        else { *fe = tp_ents[k]; is_file = 1; }
    }
    *out = p;
    return is_file;
}
static void tp_err(int r, const char *arg) {
    if (r == -1) tprintf("Not found: %s\n", arg);
    else if (r == -2) tprintf("Cannot use that drive: %s\n(drives: C: to F:, FAT or LeactedFS; see disk)\n", arg);
    else if (r == -3) tprintf("Not a folder: %s\n", arg);
    else tprintf("Path too deep: %s\n", arg);
}
static void tp_fref(const struct tpath *dir, const struct dent *e, struct fref *f) {
    memset(f, 0, sizeof *f);
    if (dir->drive < 0) { f->kind = 1; f->drive = fs_on_disk ? fs_drive : -1; }
    else { f->kind = 2; f->drive = dir->drive; }
    f->cluster = e->cluster; f->size = e->size;
    kstrcpy(f->name, e->name, sizeof f->name);
}
/* find a file (also tries NAME.lapp when asked); prints the error and returns 0 if it fails */
static int tp_find_file(const char *arg, struct fref *f, int try_lapp) {
    struct tpath dir; struct dent e;
    int r = tp_resolve(arg, &dir, &e);
    if (r == -1 && try_lapp && slen(arg) < 40) {
        char nm[48]; ksnprintf(nm, sizeof nm, "%s.lapp", arg);
        r = tp_resolve(nm, &dir, &e);
    }
    if (r == 0) { tprintf("That is a folder: %s\n", arg); return 0; }
    if (r < 0) { tp_err(r, arg); return 0; }
    tp_fref(&dir, &e, f);
    return 1;
}
/* load a whole file into tbuf (cut at the LeactedFS slot size) */
static int tp_read(const char *arg, u32 *len, int *cut, struct fref *fo) {
    struct fref f;
    if (!tp_find_file(arg, &f, 0)) return 0;
    u32 want = f.size < FS_SLOT ? f.size : FS_SLOT;
    u32 n = want ? fref_load(&f, tbuf, FS_SLOT) : 0;
    if (n != want) { tputs("Disk read error.\n"); return 0; }
    tbuf[n] = 0;
    *len = n; *cut = f.size > FS_SLOT;
    if (fo) *fo = f;
    return 1;
}
static const char *prompt(void) {
    static char pb[48];
    if ((tcwd.drive < 0 && !tcwd.depth)) return is_root ? "leacted# " : "leacted> ";
    char sh[64]; tp_show(&tcwd, sh, sizeof sh);
    int l = slen(sh);
    if (l > 30) ksnprintf(pb, sizeof pb, "...%s%s ", sh + l - 27, is_root ? "#" : ">");
    else ksnprintf(pb, sizeof pb, "%s%s ", sh, is_root ? "#" : ">");
    return pb;
}

/* Notepad state is needed by the terminal (edit command) */
#define NOTE_MAX 16000
static char nbuf[NOTE_MAX + 1]; static int nlen;
static char nname[FS_NAME] = "UNTITLED.TXT";
static int note_parent;                 /* LeactedFS folder (slot + 1, 0 = top) of the file in Notepad */
static char nmsg[40];
static int ndirty;
static const char *fs_walk(const char *path, int *parent, char *last);
static void note_open_in(int par, const char *name) {
    open_app(A_NOTE);
    char n[FS_NAME]; fs_norm(n, name);
    kstrcpy(nname, n, FS_NAME); note_parent = par;
    nlen = 0; nbuf[0] = 0; ndirty = 0; nmsg[0] = 0;
    int i = fs_find_in(par, n);
    if (i >= 0 && !fs_isdir(i)) { nlen = fsdir[i].size < NOTE_MAX ? fsdir[i].size : NOTE_MAX; memcpy(nbuf, fsdata[i], nlen); nbuf[nlen] = 0; }
}
static void note_open_file(const char *name) {         /* from the terminal: relative to the current folder */
    char n[FS_NAME]; int par; const char *err = fs_walk(name, &par, n);
    if (err || !n[0]) { open_app(A_NOTE); kstrcpy(nmsg, err ? "Folder not found." : "No file name.", sizeof nmsg); return; }
    note_open_in(par, n);
}
static void note_open_slot(int slot) { note_open_in(fs_par(slot), fsdir[slot].name); }

static void note_open_data(const char *name, const u8 *data, u32 len, int ro, int cut) {
    open_app(A_NOTE); note_parent = 0;
    kstrcpy(nname, name, FS_NAME);
    nlen = 0;
    for (u32 i = 0; i < len && nlen < NOTE_MAX; i++) {
        u8 c = data[i];
        if (c == '\r') continue;
        nbuf[nlen++] = (c == '\n') ? '\n' : (c == '\t') ? ' ' : (c >= 32 && c < 127) ? (char)c : '.';
    }
    nbuf[nlen] = 0; ndirty = 0;
    kstrcpy(nmsg, ro ? (cut ? "Read-only copy (cut to 4 KB)" : "Read-only copy; Save keeps a copy") : "", sizeof nmsg);
}
static int split_args(char *s, char **argv, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ') s++;
        if (!*s) break;
        if (*s == '"') {                          /* "quoted text" is one argument */
            argv[n++] = ++s;
            while (*s && *s != '"') s++;
        } else {
            argv[n++] = s;
            while (*s && *s != ' ') s++;
        }
        if (*s) *s++ = 0;
    }
    return n;
}
static int katoi(const char *s);
static int parse_int(const char *s, i32 *out) {
    int neg = 0; i32 v = 0;
    if (*s == '-') { neg = 1; s++; }
    if (!*s) return 0;
    for (; *s; s++) { if (*s < '0' || *s > '9') return 0; v = v * 10 + (*s - '0'); }
    *out = neg ? -v : v;
    return 1;
}
static int katoi(const char *s) { i32 v; return parse_int(s, &v) ? (int)v : -1; }
static void print_store_result(int r) {
    if (r == 0) tputs("Saved to disk.\n");
    else if (r == 1) tputs("Saved (RAM only - run the Installer to keep files).\n");
    else tputs("Disk write failed!\n");
}
static void fmt_size(char *o, int max, u32 n) {
    if (n >= 1048576) ksnprintf(o, max, "%u MB", n / 1048576);
    else if (n >= 1024) ksnprintf(o, max, "%u KB", n / 1024);
    else ksnprintf(o, max, "%u B", n);
}
static void cmd_ls(const char *arg) {
    struct tpath dir; struct dent fe;
    int r = arg ? tp_resolve(arg, &dir, &fe) : (dir = tcwd, 0);
    if (r == 1) { char z[16]; fmt_size(z, sizeof z, fe.size); tprintf(" %s  %s\n", fe.name, z); return; }
    if (r < 0) { tp_err(r, arg); return; }
    int n = tp_list(&dir, tp_ents, MAX_DENT);
    if (n < 0) { tputs("Cannot read that drive (not FAT or LeactedFS).\n"); return; }
    tp_sort(tp_ents, n);
    int dirs = 0;
    for (int i = 0; i < n; i++) {
        char z[16];
        if (tp_ents[i].isdir) { dirs++; kstrcpy(z, "<DIR>", sizeof z); } else fmt_size(z, sizeof z, tp_ents[i].size);
        int sl = dir.drive < 0 ? (int)(tp_ents[i].cluster) - (tp_ents[i].isdir ? 1 : 0) : -1;
        tprintf(" %-34s %s%s\n", tp_ents[i].name, z, sl >= 0 && fs_issys(sl) ? "  [system]" : "");
    }
    tprintf("%d file(s), %d folder(s)", n - dirs, dirs);
    if (dir.drive < 0) tprintf(", %s", fs_on_disk ? "stored on disk" : "RAM only");
    tputc('\n');
}
static void cmd_cd(const char *arg) {
    if (!arg) { tp_root(&tcwd, -1); return; }
    struct tpath dir; struct dent fe;
    int r = tp_resolve(arg, &dir, &fe);
    if (r == 1) { tprintf("Not a folder: %s\n", arg); return; }
    if (r < 0) { tp_err(r, arg); return; }
    tcwd = dir;
}
/* tree: every level has its own small buffer so the kernel stack stays small */
static int tree_lines, tree_files, tree_dirs;
static struct dent tree_ents[4][48];
static void tree_walk(const struct tpath *p, int level) {
    int n = tp_list(p, tree_ents[level], 48);
    if (n < 0) return;
    tp_sort(tree_ents[level], n);
    for (int i = 0; i < n; i++) {
        struct dent *e = &tree_ents[level][i];
        if (tree_lines >= 250) return;
        tree_lines++;
        if (e->isdir) tree_dirs++; else tree_files++;
        tprintf("%*s%s%s\n", level * 2 + 1, "", e->name, e->isdir ? "\\" : "");
        if (e->isdir && level < 3) { struct tpath q = *p; if (tp_push(&q, e->name, e->cluster)) tree_walk(&q, level + 1); }
    }
}
static void cmd_tree(const char *arg) {
    struct tpath dir; struct dent fe;
    int r = arg ? tp_resolve(arg, &dir, &fe) : (dir = tcwd, 0);
    if (r == 1) { tprintf("Not a folder: %s\n", arg); return; }
    if (r < 0) { tp_err(r, arg); return; }
    char sh[64]; tp_show(&dir, sh, sizeof sh); tprintf("%s\n", sh);
    tree_lines = tree_files = tree_dirs = 0;
    tree_walk(&dir, 0);
    tprintf("%d file(s), %d folder(s)%s\n", tree_files, tree_dirs, tree_lines >= 250 ? " (list cut)" : "");
}
static void cmd_cat(const char *arg) {
    u32 len; int cut;
    if (!tp_read(arg, &len, &cut, 0)) return;
    u32 show = len < 16384 ? len : 16384;
    for (u32 k = 0; k < show; k++) tputc((char)tbuf[k]);
    if (show && tbuf[show - 1] != '\n') tputc('\n');
    if (show < len || cut) tputs("(cut: use head, tail or hexdump for the rest)\n");
}
static int arg_count(char **av, int ac, int *n) {         /* parses -n N (returns args used) */
    *n = 10;
    if (ac >= 3 && !kstrcmp(av[1], "-n")) { i32 v; if (!parse_int(av[2], &v) || v < 1) v = 10; *n = v; return 2; }
    return 0;
}
static void cmd_head(char **av, int ac) {
    int n, used = arg_count(av, ac, &n);
    if (ac < 2 + used) { tputs("Usage: head [-n N] FILE\n"); return; }
    u32 len; int cut;
    if (!tp_read(av[1 + used], &len, &cut, 0)) return;
    u32 k = 0; int lines = 0;
    while (k < len && lines < n) { if (tbuf[k] == '\n') lines++; tputc((char)tbuf[k]); k++; }
    if (k && tbuf[k - 1] != '\n') tputc('\n');
}
static void cmd_tail(char **av, int ac) {
    int n, used = arg_count(av, ac, &n);
    if (ac < 2 + used) { tputs("Usage: tail [-n N] FILE\n"); return; }
    u32 len; int cut;
    if (!tp_read(av[1 + used], &len, &cut, 0)) return;
    u32 end = len; if (end && tbuf[end - 1] == '\n') end--;
    u32 k = end; int lines = 0;
    while (k > 0) { if (tbuf[k - 1] == '\n' && ++lines == n) break; k--; }
    for (; k < len; k++) tputc((char)tbuf[k]);
    if (len && tbuf[len - 1] != '\n') tputc('\n');
    if (cut) tputs("(file is longer than 128 KB: this is the end of the first 128 KB)\n");
}
static void cmd_wc(const char *arg) {
    u32 len; int cut;
    if (!tp_read(arg, &len, &cut, 0)) return;
    u32 lines = 0, words = 0; int in = 0;
    for (u32 k = 0; k < len; k++) {
        u8 c = tbuf[k];
        if (c == '\n') lines++;
        int sp = c == ' ' || c == '\n' || c == '\t' || c == '\r';
        if (!sp && !in) words++;
        in = !sp;
    }
    tprintf("%u lines  %u words  %u bytes%s\n", lines, words, len, cut ? "+ (first 128 KB)" : "");
}
static int has_sub(const u8 *line, u32 n, const char *pat, int icase) {
    int pl = slen(pat);
    for (u32 i = 0; i + pl <= n; i++) {
        int k = 0;
        while (k < pl && (icase ? kupper((char)line[i + k]) == kupper(pat[k]) : (char)line[i + k] == pat[k])) k++;
        if (k == pl) return 1;
    }
    return 0;
}
static int grep_buf(const char *pat, int icase, int num, int count_only, const char *label, u32 len) {
    u32 k = 0, ln = 0; int hits = 0;
    while (k < len) {
        u32 e = k; while (e < len && tbuf[e] != '\n') e++;
        ln++;
        u32 n = e - k; if (n && tbuf[e - 1] == '\r') n--;
        if (has_sub(tbuf + k, n, pat, icase)) {
            hits++;
            if (!count_only) {
                if (label) tprintf("%s:", label);
                if (num) tprintf("%u:", ln);
                for (u32 i = 0; i < n; i++) tputc((char)tbuf[k + i]);
                tputc('\n');
            }
        }
        k = e + 1;
    }
    return hits;
}
static void cmd_grep(char **av, int ac) {
    int icase = 0, num = 0, cnt = 0, a = 1;
    while (a < ac && av[a][0] == '-' && av[a][1]) {
        for (const char *f = av[a] + 1; *f; f++) { if (*f == 'i') icase = 1; else if (*f == 'n') num = 1; else if (*f == 'c') cnt = 1; }
        a++;
    }
    if (a >= ac) { tputs("Usage: grep [-i] [-n] [-c] TEXT [FILE]\n(without FILE: search every file in this folder)\n"); return; }
    const char *pat = av[a++];
    if (a < ac) {
        u32 len; int cut;
        if (!tp_read(av[a], &len, &cut, 0)) return;
        int h = grep_buf(pat, icase, num, cnt, 0, len);
        if (cnt) tprintf("%d\n", h); else if (!h) tputs("(no match)\n");
        return;
    }
    int n = tp_list(&tcwd, tp_ents, MAX_DENT), total = 0;
    if (n < 0) { tputs("Cannot read this drive.\n"); return; }
    static struct dent list[64]; if (n > 64) n = 64;
    memcpy(list, tp_ents, n * sizeof(struct dent));
    for (int i = 0; i < n; i++) if (!list[i].isdir) {
        struct fref f; tp_fref(&tcwd, &list[i], &f);
        u32 want = f.size < FS_SLOT ? f.size : FS_SLOT;
        u32 got = want ? fref_load(&f, tbuf, FS_SLOT) : 0;
        if (got != want) continue;
        tbuf[got] = 0;
        int h = grep_buf(pat, icase, num, cnt, list[i].name, got);
        if (cnt && h) tprintf("%s:%d\n", list[i].name, h);
        total += h;
    }
    if (!total) tputs("(no match)\n");
}
static void cmd_hexdump(const char *arg, const char *off) {
    u32 len; int cut; i32 start = 0;
    if (off && !parse_int(off, &start)) start = 0;
    if (start < 0) start = 0;
    if (!tp_read(arg, &len, &cut, 0)) return;
    start &= ~7;
    if ((u32)start >= len && len) { tputs("Offset is past the end.\n"); return; }
    u32 pos = (u32)start;
    for (int row = 0; row < 16 && pos < len; row++, pos += 8) {
        char line[64]; int p = ksnprintf(line, sizeof line, "%05x ", pos);
        for (int i = 0; i < 8; i++) p += pos + i < len ? ksnprintf(line + p, sizeof line - p, " %02x", tbuf[pos + i]) : ksnprintf(line + p, sizeof line - p, "   ");
        line[p++] = ' '; line[p++] = ' ';
        for (int i = 0; i < 8 && pos + i < len; i++) { u8 c = tbuf[pos + i]; line[p++] = (c >= 32 && c < 127) ? (char)c : '.'; }
        line[p] = 0;
        tprintf("%s\n", line);
    }
    if (pos < len) tprintf("(more: hexdump %s %u)\n", arg, pos);
}
/* LeactedFS folder of a path, for creating things: *parent = folder id (0 = top), last = final name ("" if the path ends in a folder) */
static const char *fs_walk(const char *path, int *parent, char *last) {
    const char *d = path; int par = tcwd.drive < 0 ? (int)tcwd.stack[tcwd.depth] : 0;
    if (d[0] && d[1] == ':') {
        char L = kupper(d[0]);
        int ok = fs_on_disk ? (L == 'C' + fs_drive) : L == 'R';
        if (!ok) return "Files can only be copied into LeactedFS (FAT drives are read-only).";
        d += 2; par = 0;
    }
    if (*d == '/' || *d == '\\') par = 0;
    char comp[FS_NAME + 8];
    for (;;) {
        while (*d == '/' || *d == '\\') d++;
        int n = 0;
        while (*d && *d != '/' && *d != '\\') { if (n < FS_NAME + 6) comp[n++] = *d; d++; }
        comp[n] = 0;
        int more = 0; for (const char *q = d; *q; q++) if (*q != '/' && *q != '\\') more = 1;
        if (!more) {
            if (!kstrcmp(comp, ".")) comp[0] = 0;
            else if (!kstrcmp(comp, "..")) { par = par ? fs_par(par - 1) : 0; comp[0] = 0; }
            if (slen(comp) >= FS_NAME) return "That name is too long (23 characters at most).";
            kstrcpy(last, comp, FS_NAME); *parent = par; return 0;
        }
        if (!kstrcmp(comp, ".")) continue;
        if (!kstrcmp(comp, "..")) { par = par ? fs_par(par - 1) : 0; continue; }
        int k = fs_find_in(par, comp);
        if (k < 0 || !fs_isdir(k)) return "Folder not found.";
        par = k + 1;
    }
}
/* where a copy/move/new file lands: folder id and a normalised name. 0 = ok */
static const char *dest_resolve(const char *dst, const char *srcname, int *parent, char *out) {
    char last[FS_NAME]; int par;
    const char *err = fs_walk(dst, &par, last);
    if (err) return err;
    const char *use = last;
    if (!last[0]) use = srcname;
    else { int k = fs_find_in(par, last); if (k >= 0 && fs_isdir(k)) { par = k + 1; use = srcname; } }
    if (!use[0]) return "Missing file name.";
    char nm[FS_NAME]; int n = 0;
    for (; use[n] && n < FS_NAME - 1; n++) nm[n] = use[n];
    nm[n] = 0;
    fs_norm(out, nm);
    *parent = par;
    return 0;
}
static void cmd_shortcut(char **av, int ac);
static void cmd_cp(const char *src, const char *dst) {
    struct fref f;
    if (!tp_find_file(src, &f, 0)) return;
    char nm[FS_NAME]; int par; const char *err = dest_resolve(dst, f.name, &par, nm);
    if (err) { tprintf("%s\n", err); return; }
    int ex = fs_find_in(par, nm);
    if (f.kind == 1 && ex == (int)f.cluster) { tputs("Source and target are the same file.\n"); return; }
    if (ex >= 0 && fs_isdir(ex)) { tprintf("%s is a folder.\n", nm); return; }
    if (ex >= 0 && !is_root) { tprintf("%s exists. Use 'super' to overwrite.\n", nm); return; }
    if (ex >= 0 && fs_issys(ex) && !(fsdir[ex].used & FSU_PHYS) == 0) { tputs("That system file cannot be overwritten by copying.\n"); return; }
    u32 want = f.size < fs_slot_limit ? f.size : fs_slot_limit;
    u32 n = want ? fref_load(&f, tbuf, fs_slot_limit) : 0;
    if (n != want) { tputs("Disk read error.\n"); return; }
    int i = fs_create_in(par, nm);
    if (i < 0) { tprintf("LeactedFS is full (%d files).\n", fs_max_files); return; }
    int r = fs_store(i, tbuf, n);
    if (f.size > fs_slot_limit) tprintf("Copied the first %u KB of %u bytes.\n", fs_slot_limit / 1024, f.size);
    print_store_result(r);
}
/* a LeactedFS file or folder named by a terminal path: slot, or -1 (message printed) */
static int tp_leacted_item(const char *arg) {
    struct tpath sd; struct dent fe;
    int r = tp_resolve(arg, &sd, &fe);
    if (r < 0) { tp_err(r, arg); return -1; }
    if (sd.drive >= 0) { tputs("That is not on LeactedFS (FAT drives are read-only).\n"); return -1; }
    if (r == 1) return (int)fe.cluster;
    if (!sd.depth) { tputs("That is the top of the drive.\n"); return -1; }
    return (int)sd.stack[sd.depth] - 1;
}
static void cmd_mv(const char *from, const char *to) {
    int i = tp_leacted_item(from);
    if (i < 0) return;
    char nm[FS_NAME]; int par; const char *err = dest_resolve(to, fsdir[i].name, &par, nm);
    if (err) { tprintf("%s\n", err); return; }
    int ex = fs_find_in(par, nm);
    if (ex == i) { tputs("Same name.\n"); return; }
    if (ex >= 0) { tprintf("%s already exists there.\n", nm); return; }
    int r = fs_move(i, par, nm);
    if (r == -2) tputs("A folder cannot be moved into itself.\n");
    else tputs(r < 0 ? "Disk write failed!\n" : "Moved.\n");
}
static void cmd_touch(const char *name) {
    char nm[FS_NAME]; int par; const char *err = dest_resolve(name, "", &par, nm);
    if (err) { tprintf("%s\n", err); return; }
    if (fs_find_in(par, nm) >= 0) { tputs("Already exists.\n"); return; }
    int i = fs_create_in(par, nm);
    if (i < 0) { tprintf("LeactedFS is full (%d files).\n", fs_max_files); return; }
    print_store_result(fs_store(i, "", 0));
}
static void cmd_mkdir(const char *name) {
    char nm[FS_NAME]; int par; const char *err = fs_walk(name, &par, nm);
    if (err) { tprintf("%s\n", err); return; }
    if (!nm[0]) { tputs("Missing folder name.\n"); return; }
    fs_norm(nm, nm);
    int i = fs_mkdir(par, nm);
    if (i == -2) { tputs("Already exists.\n"); return; }
    if (i < 0) { tprintf("LeactedFS is full (%d entries).\n", fs_max_files); return; }
    int r = fs_on_disk ? (fs_flush_dir() ? 0 : -1) : 1;
    tputs(r < 0 ? "Disk write failed!\n" : "Folder created.\n");
}
static void cmd_history(void) {
    for (int i = 0; i < nhist; i++) tprintf("%3d  %s\n", i + 1, hist[i]);
    if (!nhist) tputs("(empty)\n");
}
static void cmd_echo_redirect(char *line) {
    /* echo TEXT > FILE   or   echo TEXT >> FILE */
    char *gt = line; while (*gt && *gt != '>') gt++;
    if (!*gt) { tputs(line); tputc('\n'); return; }
    int append = gt[1] == '>';
    char *name = gt + (append ? 2 : 1);
    *gt = 0;
    while (*name == ' ') name++;
    char *e = name; while (*e && *e != ' ') e++; *e = 0;
    if (!*name) { tputs("Usage: echo text > file\n"); return; }
    int tl = slen(line); while (tl > 0 && line[tl - 1] == ' ') line[--tl] = 0;
    char nmn[FS_NAME]; int par; const char *derr = dest_resolve(name, "", &par, nmn);
    if (derr) { tprintf("%s\n", derr); return; }
    int i = fs_create_in(par, nmn);
    if (i < 0) { tprintf("Disk full (%d files max) or that is a folder.\n", fs_max_files); return; }
    static char buf[FS_SLOT + 2]; u32 len = 0;
    if (append) { len = fsdir[i].size; memcpy(buf, fsdata[i], len); }
    for (int k = 0; line[k] && len < fs_slot_limit - 1; k++) buf[len++] = line[k];
    buf[len++] = '\n';
    print_store_result(fs_store(i, buf, len));
}
static void run_cmd(char *line);
static void setup_start(void);
static void rec_repair(void);
static void rec_start(void);
static int recovery_mode;
static char rec_log[18][76]; static int rec_n, rec_fixed;
static void login_start(int boot);
static u32 pw_hash(const char *p);
static void user_save(void);
static void startup_run(void);
enum { TJ_NONE, TJ_PING, TJ_LOOKUP, TJ_WGET, TJ_DHCP, TJ_LGET, TJ_STORE };
static int tjob;
static int net_job_ok(void);
static void tjob_cancel(void);
static int net_command(const char *c, char **av, int ac);
static int ext_is(const char *name, const char *ext);
static void fm_refresh(void);
static void cmd_apps(void) {
    int n = 0;
    tputs("Apps on LeactedFS:\n");
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used && ext_is(fsdir[i].name, "lapp")) { tprintf(" %s  %u bytes\n", fsdir[i].name, fsdir[i].size); n++; }
    if (!n) tputs(" (none - copy .lapp files in with the File Manager)\n");
    n = 0;
    for (int k = 0; k < N_EXT; k++) if (xapp[k].used) { if (!n++) tputs("Running:\n"); tprintf(" %s\n", xapp[k].title); }
}
static void cmd_appinfo(const char *arg) {
    struct fref f;
    if (!tp_find_file(arg, &f, 1)) return;
    if (f.size > FS_SLOT) { tputs("Not a LeactedOS app (file too big).\n"); return; }
    u32 n = f.size ? fref_load(&f, tbuf, FS_SLOT) : 0;
    struct lapp_header h; const char *err = lapp_check(tbuf, n, &h);
    if (err) { tprintf("%s\n", err); return; }
    tprintf("%s\n window %dx%d, memory %u bytes\n needs API %u, %u relocations\n", h.name, h.win_w, h.win_h, h.image_size + h.bss_size, h.api_min, h.nreloc);
}
static void cmd_run(const char *arg) {
    struct fref f;
    if (!tp_find_file(arg, &f, 1)) return;
    const char *err = lapp_run_fref(&f);
    if (err) tprintf("Cannot run: %s\n", err);
}

/* ------------------------------------------------------------------ */
/* Leact-get: install apps from a repository on a drive                */
/*  A repository is a folder holding leact-repo.txt and the .lapp      */
/*  files it lists:                                                    */
/*      LEACT-REPO 1                                                   */
/*      name|path/to/file.lapp|version|one line description            */
/* ------------------------------------------------------------------ */
#define LG_MAX 48
struct lg_app { char name[24]; char file[64]; char ver[12]; char desc[64]; };
static struct lg_app lg_apps[LG_MAX];
static int lg_n;
static struct tpath lg_repo;                    /* chosen with: leact-get repo PATH */
static int lg_repo_set;
static const char LG_INDEX[] = "leact-repo.txt";

static int lg_has_index(const struct tpath *dir) {
    int n = tp_list(dir, tp_ents, MAX_DENT);
    for (int i = 0; i < n; i++) if (!tp_ents[i].isdir && tp_ieq(tp_ents[i].name, LG_INDEX)) return 1;
    return 0;
}
/* the folder to use: the chosen one, else the first FAT drive with an index, else LeactedFS */
static int lg_find_repo(struct tpath *out) {
    if (lg_repo_set && lg_has_index(&lg_repo)) { *out = lg_repo; return 1; }
    struct tpath p;
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present || drv[d].type != DT_FAT) continue;
        tp_root(&p, d);
        if (lg_has_index(&p)) { *out = p; return 1; }
    }
    tp_root(&p, -1);
    if (lg_has_index(&p)) { *out = p; return 1; }
    return 0;
}
/* look a path up relative to a folder (no drive prefix) */
static int lg_resolve(const struct tpath *base, const char *rel, struct fref *f) {
    struct tpath keep = tcwd, dir; struct dent e;
    tcwd = *base;
    int r = tp_resolve(rel, &dir, &e);
    tcwd = keep;
    if (r != 1) return 0;
    tp_fref(&dir, &e, f);
    return 1;
}
static void lg_field(char *dst, int max, const char *s, int n) {
    while (n > 0 && *s == ' ') { s++; n--; }
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\r')) n--;
    if (n > max - 1) n = max - 1;
    memcpy(dst, s, n); dst[n] = 0;
}
static int lg_name_ok(const char *n) {
    int l = slen(n);
    if (l < 1 || l > 17) return 0;
    for (int i = 0; i < l; i++) { char c = n[i]; if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_')) return 0; }
    return 1;
}
/* parse index text into lg_apps; returns the number of apps or -1 (message printed) */
static int lg_parse(const u8 *buf, u32 len) {
    lg_n = 0; int seen_head = 0, bad = 0;
    for (u32 k = 0; k < len;) {
        u32 e = k; while (e < len && buf[e] != '\n') e++;
        const char *ln = (const char *)buf + k; int n = (int)(e - k);
        k = e + 1;
        while (n > 0 && (*ln == ' ' || *ln == '\t')) { ln++; n--; }
        if (n > 0 && ln[n - 1] == '\r') n--;
        if (!n || *ln == '#') continue;
        if (!seen_head) {
            if (n < 10 || memcmp(ln, "LEACT-REPO", 10)) { tputs("Not a Leact-get repository (missing LEACT-REPO line).\n"); return -1; }
            seen_head = 1; continue;
        }
        const char *fld[4]; int fl[4], nf = 0, st = 0;
        for (int i = 0; i <= n && nf < 4; i++) if (i == n || ln[i] == '|') { fld[nf] = ln + st; fl[nf] = i - st; nf++; st = i + 1; }
        if (nf < 2 || lg_n >= LG_MAX) { bad++; continue; }
        struct lg_app *a = &lg_apps[lg_n];
        memset(a, 0, sizeof *a);
        lg_field(a->name, sizeof a->name, fld[0], fl[0]);
        lg_field(a->file, sizeof a->file, fld[1], fl[1]);
        if (nf > 2) lg_field(a->ver, sizeof a->ver, fld[2], fl[2]);
        if (nf > 3) lg_field(a->desc, sizeof a->desc, fld[3], fl[3]);
        if (!lg_name_ok(a->name) || !a->file[0]) { bad++; continue; }
        lg_n++;
    }
    if (!seen_head) { tputs("Not a Leact-get repository (empty index).\n"); return -1; }
    if (bad) tprintf("(skipped %d bad line(s) in the index)\n", bad);
    return lg_n;
}
/* read the index of a repository on a drive */
static int lg_load(struct tpath *repo) {
    if (!lg_find_repo(repo)) {
        tputs("No repository found. Attach a disk that holds\nleact-repo.txt (see README), or: leact-get repo PATH\n");
        return -1;
    }
    struct fref f;
    if (!lg_resolve(repo, LG_INDEX, &f)) { tputs("Cannot read the repository index.\n"); return -1; }
    u32 want = f.size < FS_SLOT ? f.size : FS_SLOT;
    u32 len = want ? fref_load(&f, tbuf, FS_SLOT) : 0;
    if (len != want) { tputs("Cannot read the repository index.\n"); return -1; }
    return lg_parse(tbuf, len);
}
static int lg_find(const char *name) {
    for (int i = 0; i < lg_n; i++) if (tp_ieq(lg_apps[i].name, name)) return i;
    return -1;
}
static int lg_installed(const char *name) {
    char nm[FS_NAME]; ksnprintf(nm, sizeof nm, "%s.lapp", name);
    return fs_find(nm);
}
static int lg_find_fat(const char *name, struct fatvol *v, u32 *cluster, u32 *size) {
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present || drv[d].type != DT_FAT) continue;
        if (fat_mount(d, v) && fat_find_root_file(v, name, cluster, size)) return d;
    }
    return -1;
}
static int lg_installed_any(const char *name) {
    if (lg_installed(name) >= 0) return 1;
    struct fatvol v; u32 c = 0, s = 0;
    return lg_find_fat(name, &v, &c, &s) >= 0;
}
static int lg_open_installed(const char *name, struct fref *fr) {
    int f = lg_installed(name);
    if (f >= 0) {
        fr->kind = 1; fr->cluster = (u32)f; fr->size = fsdir[f].size;
        kstrcpy(fr->name, fsdir[f].name, sizeof fr->name);
        return 1;
    }
    struct fatvol v; u32 c, s;
    int d = lg_find_fat(name, &v, &c, &s);
    if (d < 0) return 0;
    fr->kind = 2; fr->drive = d; fr->cluster = c; fr->size = s;
    ksnprintf(fr->name, sizeof fr->name, "%s.lapp", name);
    return 1;
}
/* header checksum of the repository copy (reads only the first 64 bytes); 0 if unreadable */
static u32 lg_remote_crc(const struct tpath *repo, const struct lg_app *a) {
    struct fref f; u8 h[LAPP_HDR_SIZE];
    if (!lg_resolve(repo, a->file, &f) || f.size < LAPP_HDR_SIZE) return 0;
    if (fref_load(&f, h, LAPP_HDR_SIZE) < LAPP_HDR_SIZE) return 0;
    return lapp_rd32(h + 28);
}
/* check a package and save it as NAME.LAPP; NULL and *state: 0 new, 1 updated, 2 already current */
static const char *lg_store(const struct lg_app *a, const u8 *data, u32 n, int *state) {
    if (n > APP_FILE_MAX) return "Package is too big.";
    struct lapp_header h; const char *err = lapp_check(data, n, &h);
    if (err) return err;
    char nm[FS_NAME]; ksnprintf(nm, sizeof nm, "%s.lapp", a->name);
    if (n > fs_slot_limit) {
        struct fatvol v; u32 c = 0, s = 0;
        int d = lg_find_fat(a->name, &v, &c, &s);
        if (d >= 0) {
            u8 oldh[LAPP_HDR_SIZE];
            if (s >= LAPP_HDR_SIZE && fat_read_file(&v, c, LAPP_HDR_SIZE, oldh, sizeof oldh) == LAPP_HDR_SIZE &&
                lapp_rd32(oldh + 28) == h.crc32) { *state = 2; return 0; }
        }
        d = -1;
        for (int drive = 0; drive < N_DRIVES; drive++) {
            if (!drv[drive].present || drv[drive].type != DT_FAT) continue;
            if (fat_mount(drive, &v) && fat_write_root_file(&v, a->name, data, n)) { d = drive; break; }
        }
        if (d < 0) return "No writable FAT drive found.";
        *state = s ? 1 : 0;
        return 0;
    }
    int ex = fs_find(nm);
    if (ex >= 0 && fsdir[ex].size >= LAPP_HDR_SIZE && lapp_rd32(fsdata[ex] + 28) == h.crc32) { *state = 2; return 0; }
    int i = fs_create(nm);
    if (i < 0) return "LeactedFS is full.";
    *state = ex >= 0 ? 1 : 0;
    int r = fs_store(i, data, n);
    if (r < 0) return "Disk write failed!";
    return 0;
}
/* install or update from a repository on a drive */
static const char *lg_install(const struct tpath *repo, const struct lg_app *a, int *state) {
    struct fref f;
    if (!lg_resolve(repo, a->file, &f)) return "Package file not found in the repository.";
    if (f.size > APP_FILE_MAX) return "Package is too big.";
    u32 n = fref_load(&f, app_tmp, APP_FILE_MAX);
    if (n != f.size) return "Disk read error.";
    return lg_store(a, app_tmp, n, state);
}

/* ---- online repositories: the index and packages come over http(s) as a background job ---- */
#define LG_DEFAULT_REPO "https://raw.githubusercontent.com/avarabb990/LeactedOS-Project/main/repo/"
enum { LGO_LIST, LGO_INFO, LGO_INSTALL, LGO_UPDATE };
static char lg_url[200] = LG_DEFAULT_REPO;
static int lg_url_set;                                     /* the user chose online (a URL, or "default") */
static int lg_op, lg_stage, lg_ui, lg_cur, lg_changed;
static char lg_arg[24];
static int lg_use_remote(void) {
    struct tpath r;
    if (lg_url_set) return 1;
    if (lg_repo_set) return 0;
    if (lg_find_repo(&r)) return 0;
    return net_have_nic;                                   /* nothing attached: go online */
}
static void lg_remote_start(int op, const char *arg) {
    if (!net_job_ok()) return;
    lg_op = op; lg_stage = 0; lg_changed = 0; lg_ui = 0; lg_cur = -1;
    kstrcpy(lg_arg, arg ? arg : "", sizeof lg_arg);
    char u[320]; url_join(lg_url, LG_INDEX, u, sizeof u);
    http_start(u);
    tjob = TJ_LGET;
    tputs("Contacting the repository...\n");
}
static int lg_next_update(void) {                          /* start downloading the next installed app; 0 when done */
    while (lg_ui < lg_n) {
        int i = lg_ui++;
        if (lg_arg[0] && !tp_ieq(lg_apps[i].name, lg_arg)) continue;
        if (!lg_installed_any(lg_apps[i].name)) continue;
        char u[320]; url_join(lg_url, lg_apps[i].file, u, sizeof u);
        lg_cur = i; http_start(u);
        return 1;
    }
    return 0;
}
static void lg_job_tick(void) {
    if (http_active()) return;
    if (lg_stage == 0) {                                   /* the index arrived (or failed) */
        if (http_st == H_ERR) { tprintf("Cannot reach the repository: %s\n", http_msg); tjob = TJ_NONE; return; }
        if (http_code != 200) { tprintf("The repository answered %d.\nCheck the address with: leact-get repo\n", http_code); tjob = TJ_NONE; return; }
        int n = lg_parse(http_body, http_len);
        if (n < 0) { tjob = TJ_NONE; return; }
        if (lg_op == LGO_LIST) {
            tprintf("Online repository: %d app(s)   * = installed\n", n);
            for (int i = 0; i < n; i++)
                tprintf("%s %-14s %-5s %s\n", lg_installed_any(lg_apps[i].name) ? "*" : " ", lg_apps[i].name, lg_apps[i].ver, lg_apps[i].desc);
            tputs("Update installed apps with: leact-get update\n");
            tjob = TJ_NONE; return;
        }
        if (lg_op == LGO_INFO) {
            int i = lg_find(lg_arg);
            if (i < 0) tprintf("No app called %s in the repository.\n", lg_arg);
            else tprintf("%s  version %s\n%s\nfile: %s\nInstalled: %s\n", lg_apps[i].name, lg_apps[i].ver[0] ? lg_apps[i].ver : "?", lg_apps[i].desc, lg_apps[i].file, lg_installed_any(lg_apps[i].name) ? "yes" : "no");
            tjob = TJ_NONE; return;
        }
        if (lg_op == LGO_INSTALL) {
            int i = lg_find(lg_arg);
            if (i < 0) { tprintf("No app called %s in the repository. Try: leact-get list\n", lg_arg); tjob = TJ_NONE; return; }
            char u[320]; url_join(lg_url, lg_apps[i].file, u, sizeof u);
            lg_cur = i; http_start(u); lg_stage = 1;
            tprintf("Downloading %s...\n", lg_apps[i].name);
            return;
        }
        if (!lg_next_update()) { tputs(lg_arg[0] ? "That app is not installed.\n" : "No installed apps to update.\n"); tjob = TJ_NONE; return; }
        lg_stage = 1;
        return;
    }
    /* stage 1: a package arrived (or failed) */
    const struct lg_app *a = &lg_apps[lg_cur];
    int st = 0; const char *err = 0;
    if (http_st == H_ERR) err = http_msg;
    else if (http_code != 200) { static char m[40]; ksnprintf(m, sizeof m, "the server answered %d", http_code); err = m; }
    else if (http_trunc) err = "Package is too big.";
    else err = lg_store(a, http_body, http_len, &st);
    if (lg_op == LGO_INSTALL) {
        if (err) tprintf("Could not install %s: %s\n", a->name, err);
        else if (st == 2) tprintf("%s is already installed and up to date.\n", a->name);
        else tprintf("%s %s. Start it with: run %s\n", st ? "Updated" : "Installed", a->name, a->name);
        tjob = TJ_NONE; return;
    }
    if (err) tprintf("%s: %s\n", a->name, err);
    else if (st == 1) { tprintf("Updated %s\n", a->name); lg_changed++; }
    if (lg_next_update()) return;
    if (!lg_changed) tputs("Everything is up to date.\n");
    tjob = TJ_NONE;
}

/* ---- App Store window: the same repository as leact-get (online index + packages, or a repository disk) ---- */
static int st_state;                 /* 0 not loaded, 1 loading the list, 2 ready, 3 failed */
static int st_stage, st_dl = -1, st_sel, st_scroll;
static char st_msg[96];
static void store_job_tick(void);
static void st_fail(const char *m) { st_state = 3; kstrcpy(st_msg, m, sizeof st_msg); }
static int st_busy(void) {
    if (tjob || http_active() || br_wait) { kstrcpy(st_msg, "The network is busy - try again in a moment.", sizeof st_msg); return 1; }
    return 0;
}
static void st_refresh(void) {
    struct tpath repo; lg_n = 0; st_sel = st_scroll = 0;
    if (!lg_use_remote()) {                               /* a repository folder on an attached drive */
        int n = lg_load(&repo);
        if (n < 0) st_fail("Cannot read the repository on the disk."); else { st_state = 2; ksnprintf(st_msg, sizeof st_msg, "%d app(s) on the repository disk", n); }
        return;
    }
    if (!net_have_nic) { st_fail("No network card. Start QEMU with -nic user,model=rtl8139"); return; }
    if (st_busy()) { st_state = 3; return; }
    char u[320]; url_join(lg_url, LG_INDEX, u, sizeof u);
    http_start(u); tjob = TJ_STORE; st_stage = 0; st_state = 1;
    kstrcpy(st_msg, "Contacting the repository...", sizeof st_msg);
}
static void st_install(int i) {
    struct tpath repo; int state = 0; const struct lg_app *a = &lg_apps[i];
    if (!lg_use_remote()) {
        if (!lg_find_repo(&repo)) { kstrcpy(st_msg, "Repository disk not found.", sizeof st_msg); return; }
        const char *err = lg_install(&repo, a, &state);
        if (err) ksnprintf(st_msg, sizeof st_msg, "%s: %s", a->name, err);
        else ksnprintf(st_msg, sizeof st_msg, "%s %s.", state == 2 ? "Already up to date:" : state ? "Updated" : "Installed", a->name);
        return;
    }
    if (st_busy()) return;
    char u[320]; url_join(lg_url, a->file, u, sizeof u);
    http_start(u); tjob = TJ_STORE; st_stage = 1; st_dl = i;
    ksnprintf(st_msg, sizeof st_msg, "Downloading %s...", a->name);
}
static void store_job_tick(void) {
    if (http_active()) return;
    if (st_stage == 0) {
        tjob = TJ_NONE;
        if (http_st == H_ERR) { ksnprintf(st_msg, sizeof st_msg, "Cannot reach the repository: %s", http_msg); st_state = 3; return; }
        if (http_code != 200) { ksnprintf(st_msg, sizeof st_msg, "The repository answered %d.", http_code); st_state = 3; return; }
        int n = lg_parse(http_body, http_len);
        if (n < 0) { st_fail("The repository index is not valid."); return; }
        st_state = 2; ksnprintf(st_msg, sizeof st_msg, "%d app(s) available", n);
        return;
    }
    tjob = TJ_NONE;
    const struct lg_app *a = &lg_apps[st_dl]; int st = 0; const char *err = 0;
    if (http_st == H_ERR) err = http_msg;
    else if (http_code != 200) { static char m[40]; ksnprintf(m, sizeof m, "the server answered %d", http_code); err = m; }
    else if (http_trunc) err = "Package is too big.";
    else err = lg_store(a, http_body, http_len, &st);
    if (err) ksnprintf(st_msg, sizeof st_msg, "Could not install %s: %s", a->name, err);
    else ksnprintf(st_msg, sizeof st_msg, "%s %s.", st == 2 ? "Already up to date:" : st ? "Updated" : "Installed", a->name);
    st_dl = -1;
}
static void store_open(void) { st_msg[0] = 0; if (st_state != 2 && st_state != 1) st_refresh(); }
static void store_close(void) { if (tjob == TJ_STORE) { http_cancel(); tjob = TJ_NONE; } st_dl = -1; if (st_state == 1) st_state = 0; }
static void cmd_leactget(char **av, int ac) {
    const char *sub = ac > 1 ? av[1] : "help";
    struct tpath repo;
    if (!kstrcmp(sub, "help") || !kstrcmp(sub, "?")) {
        tputs("leact-get list            apps in the repository\n");
        tputs("leact-get info NAME       details\n");
        tputs("leact-get install NAME    install (or: leact-get NAME)\n");
        tputs("leact-get update [NAME]   get newer versions\n");
        tputs("leact-get remove NAME     uninstall\n");
        tputs("leact-get repo [URL|PATH|default|auto]\n");
        tputs("                         show / choose the repository\n");
        tputs("Apps are saved in LeactedFS. Start one with: run NAME\n");
        return;
    }
    if (!kstrcmp(sub, "repo")) {
        if (ac > 2 && (n_starts(av[2], "http://") || n_starts(av[2], "https://"))) {
            kstrcpy(lg_url, av[2], sizeof lg_url);
            int l = slen(lg_url); if (l && l < (int)sizeof lg_url - 1 && lg_url[l - 1] != '/') { lg_url[l] = '/'; lg_url[l + 1] = 0; }
            lg_url_set = 1; lg_repo_set = 0;
        } else if (ac > 2 && !kstrcmp(av[2], "default")) { kstrcpy(lg_url, LG_DEFAULT_REPO, sizeof lg_url); lg_url_set = 1; lg_repo_set = 0; }
        else if (ac > 2 && !kstrcmp(av[2], "auto")) { lg_url_set = 0; lg_repo_set = 0; }
        else if (ac > 2) {
            struct tpath dir; struct dent e; int r = tp_resolve(av[2], &dir, &e);
            if (r != 0) { if (r == 1) tprintf("Not a folder: %s\n", av[2]); else tp_err(r, av[2]); return; }
            if (!lg_has_index(&dir)) { tprintf("No %s in that folder.\n", LG_INDEX); return; }
            lg_repo = dir; lg_repo_set = 1;
        }
        if (ac > 2 && lg_url_set == 0 && (n_starts(av[2], "http") || !kstrcmp(av[2], "default"))) lg_url_set = 1;
        if (lg_use_remote()) tprintf("Online repository:\n%s\n", lg_url);
        else if (lg_find_repo(&repo)) { char sh[64]; tp_show(&repo, sh, sizeof sh); tprintf("Repository: %s\n", sh); }
        else tputs("No repository found.\n");
        return;
    }
    if (!kstrcmp(sub, "list") || !kstrcmp(sub, "ls")) {
        if (lg_use_remote()) { lg_remote_start(LGO_LIST, 0); return; }
        int n = lg_load(&repo);
        if (n < 0) return;
        char sh[64]; tp_show(&repo, sh, sizeof sh);
        tprintf("Repository %s: %d app(s)   * = installed\n", sh, n);
        for (int i = 0; i < n; i++) {
            int ins = lg_installed(lg_apps[i].name);
            const char *mark = " ";
            if (ins >= 0) { u32 rc = lg_remote_crc(&repo, &lg_apps[i]); mark = (rc && rc != lapp_rd32(fsdata[ins] + 28)) ? "!" : "*"; }
            else if (lg_installed_any(lg_apps[i].name)) mark = "*";
            tprintf("%s %-14s %-5s %s\n", mark, lg_apps[i].name, lg_apps[i].ver, lg_apps[i].desc);
        }
        tputs("! = newer version available (leact-get update)\n");
        return;
    }
    if (!kstrcmp(sub, "info")) {
        if (ac < 3) { tputs("Usage: leact-get info NAME\n"); return; }
        if (lg_use_remote()) { lg_remote_start(LGO_INFO, av[2]); return; }
        if (lg_load(&repo) < 0) return;
        int i = lg_find(av[2]);
        if (i < 0) { tprintf("No app called %s in the repository.\n", av[2]); return; }
        tprintf("%s  version %s\n%s\nfile: %s\n", lg_apps[i].name, lg_apps[i].ver[0] ? lg_apps[i].ver : "?", lg_apps[i].desc, lg_apps[i].file);
        tprintf("Installed: %s\n", lg_installed_any(lg_apps[i].name) ? "yes" : "no");
        return;
    }
    if (!kstrcmp(sub, "remove") || !kstrcmp(sub, "uninstall")) {
        if (ac < 3) { tputs("Usage: leact-get remove NAME\n"); return; }
        int ins = lg_installed(av[2]);
        if (ins >= 0) {
            char nm[FS_NAME]; kstrcpy(nm, fsdir[ins].name, sizeof nm);
            int r = fs_delete(ins);
            if (r < 0) tputs("Disk write failed!\n"); else tprintf("Removed %s.\n", nm);
            return;
        }
        if (!fat_delete_root_file(av[2])) { tprintf("%s is not installed.\n", av[2]); return; }
        tprintf("Removed %s.\n", av[2]);
        return;
    }
    if (!kstrcmp(sub, "update") || !kstrcmp(sub, "upgrade")) {
        if (lg_use_remote()) { lg_remote_start(LGO_UPDATE, ac > 2 ? av[2] : 0); return; }
        if (lg_load(&repo) < 0) return;
        int done = 0, checked = 0;
        for (int i = 0; i < lg_n; i++) {
            if (ac > 2 && !tp_ieq(lg_apps[i].name, av[2])) continue;
            if (!lg_installed_any(lg_apps[i].name)) continue;
            checked++;
            int st = 0; const char *err = lg_install(&repo, &lg_apps[i], &st);
            if (err) tprintf("%s: %s\n", lg_apps[i].name, err);
            else if (st == 1) { tprintf("Updated %s\n", lg_apps[i].name); done++; }
        }
        if (!checked) tputs(ac > 2 ? "That app is not installed.\n" : "No installed apps to update.\n");
        else if (!done) tputs("Everything is up to date.\n");
        return;
    }
    /* install: "leact-get install NAME" or just "leact-get NAME" */
    const char *name = (!kstrcmp(sub, "install") || !kstrcmp(sub, "get")) ? (ac > 2 ? av[2] : 0) : sub;
    if (!name) { tputs("Usage: leact-get install NAME\n"); return; }
    if (lg_use_remote()) { lg_remote_start(LGO_INSTALL, name); return; }
    if (lg_load(&repo) < 0) return;
    int i = lg_find(name);
    if (i < 0) { tprintf("No app called %s in the repository. Try: leact-get list\n", name); return; }
    int st = 0; const char *err = lg_install(&repo, &lg_apps[i], &st);
    if (err) { tprintf("Could not install %s: %s\n", lg_apps[i].name, err); return; }
    if (st == 2) tprintf("%s is already installed and up to date.\n", lg_apps[i].name);
    else tprintf("%s %s. Start it with: run %s\n", st ? "Updated" : "Installed", lg_apps[i].name, lg_apps[i].name);
}
static void tclear(void);
static int start_open;
static int cmd_cols(void) { int c = W / 8 - 2; return c > TCMAX ? TCMAX : c; }
static int cmd_rows(void) { return (H - 20) / 10; }
static void set_cmd_mode(int on) {
    cmd_mode = on; tc_n = on ? cmd_cols() : 56; tr_n = on ? cmd_rows() : 29;
    tclear(); ilen = 0; iline[0] = 0;
    if (on) { for (int a = 0; a < N_APPS; a++) if (a != A_TERM && wins[a].open) close_app(a); start_open = 0; }
    if (!on) open_app(A_TERM);
    if (on) { tputs("LeactedCmd 1.2 - command line\nType help for commands, desktop to start the desktop.\n"); wins[A_TERM].open = 1; }
}
static void cmd_help(void) {
    tputs("Files (paths like D:\\docs\\a.txt, quotes for spaces)\n");
    tputs(" ls [P] cd [P] pwd tree [P]   look around\n");
    tputs(" cat head tail wc hexdump P   read a file\n");
    tputs(" grep [-i -n -c] TEXT [P]     search\n");
    tputs(" cp SRC NAME   copy into LeactedFS (from any drive)\n");
    tputs(" mv OLD NEW    move/rename  touch NAME   new file\n");
    tputs(" shortcut X [NAME]  desktop shortcut to a file, folder or app:NAME\n");
    tputs(" mkdir NAME    new folder   setup        run Setup\n");
    tputs(" crash         show the blue screen (restarts)\n");
    tputs(" lock  passwd [NEW]   login screen / set or clear password\n");
    tputs(" repair        check and repair the installation\n");
    tputs(" beep [HZ MS]  play a tone      play FILE.WAV|demo|stop\n");
    tputs(" volume [0-100] mute unmute sound(app)\n");
    tputs(" echo T > F    write (>> appends)\n");
    tputs(" rm [-r] [-y] F   delete (-r folders, -y system files)\n");
    tputs(" edit F        open in Notepad\n");
    tputs("Modes\n");
    tputs(" desktop   start the desktop (from LeactedCmd)\n");
    tputs(" cmdmode   full-screen command line (LeactedCmd)\n");
    tputs("Apps\n");
    tputs(" run P  apps  appinfo P  open APP  calc A op B\n");
    tputs(" leact-get list | install NAME | remove NAME\n");
    tputs("Network (QEMU: -nic user,model=rtl8139)\n");
    tputs(" ifconfig  dhcp  ping H  nslookup H\n");
    tputs(" wget URL [NAME]   browse [URL]\n");
    tputs(" tls [verify on|off]   proxy [on|off|HOST:PORT]  (old https gateway)\n");
    tputs("System\n");
    tputs(" disk fsupgrade date uptime mem about history\n");
    tputs(" vmprobe  report CPU VMX/SVM features (does not launch a VM)\n");
    tputs(" theme xp|unity|kde|lmodern  screen 640|800|1024|1280  beep [hz]  super  clear\n");
    tputs(" reboot  shutdown  exit\n");
    tputs("PgUp / PgDn scroll the output.\n");
}
static void run_cmd(char *line) {
    char work[ILMAX + 2]; kstrcpy(work, line, sizeof work);
    char copy[ILMAX + 2]; kstrcpy(copy, line, sizeof copy);
    char *av[8]; int ac = split_args(work, av, 8);
    if (!ac) return;
    for (char *p = av[0]; *p; p++) *p = klower(*p);
    const char *c = av[0];

    if (!kstrcmp(c, "help") || !kstrcmp(c, "?")) cmd_help();
    else if (!kstrcmp(c, "clear") || !kstrcmp(c, "cls")) tclear();
    else if (!kstrcmp(c, "about") || !kstrcmp(c, "ver")) {
        tprintf("LeactedOS %s \"%s\" (%dx%d)\nFrom-scratch hobby OS, rebuilt & upgraded.\n", OS_VERSION, OS_CODENAME, W, H);
    }
    else if (!kstrcmp(c, "echo")) {
        char *t = copy + 4; while (*t == ' ') t++;
        cmd_echo_redirect(t);
    }
    else if (!kstrcmp(c, "ls") || !kstrcmp(c, "dir")) cmd_ls(ac > 1 ? av[1] : 0);
    else if (!kstrcmp(c, "cd")) cmd_cd(ac > 1 ? av[1] : 0);
    else if (!kstrcmp(c, "pwd")) { char sh[64]; tp_show(&tcwd, sh, sizeof sh); tprintf("%s\n", sh); }
    else if (!kstrcmp(c, "tree")) cmd_tree(ac > 1 ? av[1] : 0);
    else if (!kstrcmp(c, "cat") || !kstrcmp(c, "type")) {
        if (ac < 2) { tputs("Usage: cat FILE\n"); return; }
        cmd_cat(av[1]);
    }
    else if (!kstrcmp(c, "head")) cmd_head(av, ac);
    else if (!kstrcmp(c, "tail")) cmd_tail(av, ac);
    else if (!kstrcmp(c, "wc")) { if (ac < 2) tputs("Usage: wc FILE\n"); else cmd_wc(av[1]); }
    else if (!kstrcmp(c, "grep")) cmd_grep(av, ac);
    else if (!kstrcmp(c, "hexdump") || !kstrcmp(c, "hd")) {
        if (ac < 2) { tputs("Usage: hexdump FILE [OFFSET]\n"); return; }
        cmd_hexdump(av[1], ac > 2 ? av[2] : 0);
    }
    else if (!kstrcmp(c, "cp") || !kstrcmp(c, "copy")) {
        if (ac < 3) { tputs("Usage: cp SOURCE NAME   (copies into LeactedFS)\n"); return; }
        cmd_cp(av[1], av[2]);
    }
    else if (!kstrcmp(c, "mv") || !kstrcmp(c, "rename") || !kstrcmp(c, "move")) {
        if (ac < 3) { tputs("Usage: mv OLD NEW   (LeactedFS files)\n"); return; }
        cmd_mv(av[1], av[2]);
    }
    else if (!kstrcmp(c, "shortcut") || !kstrcmp(c, "link")) cmd_shortcut(av, ac);
    else if (!kstrcmp(c, "touch")) { if (ac < 2) tputs("Usage: touch NAME\n"); else cmd_touch(av[1]); }
    else if (!kstrcmp(c, "history")) cmd_history();
    else if (!kstrcmp(c, "edit") || !kstrcmp(c, "notepad")) {
        if (ac >= 2) note_open_file(av[1]); else open_app(A_NOTE);
    }
    else if (!kstrcmp(c, "crash")) { bsod_halt("MANUALLY_INITIATED_CRASH", 0xE2, 0); }
    else if (!kstrcmp(c, "sound")) open_app(A_SOUND);
    else if (!kstrcmp(c, "store") || !kstrcmp(c, "appstore")) open_app(A_STORE);
    else if (!kstrcmp(c, "beep")) {
        if (!au_ok) { tputs("No sound card. Start QEMU with: -audiodev dsound,id=s -device AC97,audiodev=s\n"); return; }
        int hz = ac >= 2 ? katoi(av[1]) : 880, ms = ac >= 3 ? katoi(av[2]) : 300;
        if (hz < 40 || hz > 20000 || ms < 10 || ms > 5000) { tputs("Usage: beep [HZ 40-20000] [MS 10-5000]\n"); return; }
        snd_beep((u32)hz, ms, 60);
    }
    else if (!kstrcmp(c, "play")) {
        if (!au_ok) { tputs("No sound card. Start QEMU with: -audiodev dsound,id=s -device AC97,audiodev=s\n"); return; }
        if (ac < 2) { tputs("Usage: play FILE.WAV | play demo | play stop | play \"C4:200 E4:200 G4:400\"\n"); return; }
        if (!kstrcmp(av[1], "stop")) { snd_stop(); return; }
        if (!kstrcmp(av[1], "demo")) { snd_stop(); snd_play_string(snd_demo_notes, 50); tputs("Playing the demo tune.\n"); return; }
        struct fref f;
        if (tp_find_file(av[1], &f, 1)) {
            snd_stop(); u32 n = fref_load(&f, au_wav, AU_WAV_MAX);
            const char *err = snd_play_wav(au_wav, n, f.name);
            if (err) tprintf("%s\n", err); else tprintf("Playing %s (%u bytes)\n", f.name, n);
        } else if (snd_play_string(av[1], 50) > 0) tputs("Playing notes.\n");
        else tputs("Not a file and not a note list (like C4:200 E4:200 R:100 G4:400).\n");
    }
    else if (!kstrcmp(c, "volume")) {
        if (ac >= 2) { sound_set_vol(katoi(av[1])); }
        tprintf("Volume %d%%%s\n", au_vol, au_mute ? " (muted)" : "");
    }
    else if (!kstrcmp(c, "mute")) { au_mute = 1; settings_save(); tputs("Muted.\n"); }
    else if (!kstrcmp(c, "unmute")) { au_mute = 0; settings_save(); tputs("Sound on.\n"); }
    else if (!kstrcmp(c, "repair")) { rec_repair(); for (int i = 0; i < rec_n; i++) tprintf("%s\n", rec_log[i]); }
    else if (!kstrcmp(c, "recovery")) { if (!recovery_mode) tputs("Not in recovery. Boot the Recovery entry of the loader menu.\n"); else { if (cmd_mode) { cmd_mode = 0; tc_n = 56; tr_n = 29; tclear(); } wins[A_TERM].open = 0; rec_start(); } }
    else if (!kstrcmp(c, "lock")) { if (cmd_mode) tputs("Lock needs the desktop.\n"); else if (!sys_pass) tputs("No password set. Use: passwd NEWPASSWORD\n"); else login_start(0); }
    else if (!kstrcmp(c, "passwd")) {
        if (!sys_user[0]) { tputs("No user yet. Run: setup\n"); return; }
        sys_pass = ac >= 2 ? pw_hash(av[1]) : 0; user_save();
        tputs(sys_pass ? "Password changed. Use 'lock' to try it.\n" : "Password removed.\n");
    }
    else if (!kstrcmp(c, "setup")) { if (cmd_mode) tputs("Setup needs the desktop. Type: desktop\n"); else setup_start(); }
    else if (!kstrcmp(c, "mkdir") || !kstrcmp(c, "md")) { if (ac < 2) tputs("Usage: mkdir NAME\n"); else cmd_mkdir(av[1]); }
    else if (!kstrcmp(c, "rm") || !kstrcmp(c, "del")) {
        if (!is_root) { tputs("Permission denied. Use 'super' first.\n"); return; }
        if (ac < 2) { tputs("Usage: rm [-r] [-y] FILE\n"); return; }
        int rec = 0, yes = 0, ai = 1;
        while (ai < ac && av[ai][0] == '-' && av[ai][1]) { for (const char *o = av[ai] + 1; *o; o++) { if (*o == 'r') rec = 1; else if (*o == 'y') yes = 1; } ai++; }
        if (ai >= ac) { tputs("Usage: rm [-r] [-y] FILE\n"); return; }
        int i = tp_leacted_item(av[ai]);
        if (i < 0) return;
        if (fs_isdir(i) && !rec && fs_has_children(i)) { tprintf("%s is a folder with files in it. Use: rm -r %s\n", fsdir[i].name, av[ai]); return; }
        if (fs_issys(i) && !yes) {
            tprintf("%s is a SYSTEM file. Deleting it can stop LeactedOS from starting.\nIf you are sure: rm -y%s %s\n", fsdir[i].name, rec ? "r" : "", av[ai]); return;
        }
        if (fs_isdir(i) && rec) { int sys = 0; for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_issys(k) && fs_par(k) == i + 1) sys = 1; if (sys && !yes) { tputs("That folder holds system files. Use rm -ry to delete it anyway.\n"); return; } }
        int r = fs_isdir(i) ? fs_delete_tree(i) : fs_delete(i);
        tputs(r < 0 ? "Disk write failed!\n" : "Deleted.\n");
    }
    else if (!kstrcmp(c, "calc")) {
        i32 a, b;
        if (ac < 4 || !parse_int(av[1], &a) || !parse_int(av[3], &b)) { tputs("Usage: calc 12 * 7\n"); return; }
        char o = av[2][0]; i32 r = 0;
        if (o == '+') r = a + b; else if (o == '-') r = a - b; else if (o == '*') r = a * b;
        else if (o == '/' || o == '%') {
            if (b == 0) { tputs("Division by zero.\n"); return; }
            r = o == '/' ? a / b : a % b;
        } else { tputs("Operators: + - * / %\n"); return; }
        tprintf("= %d\n", r);
    }
    else if (!kstrcmp(c, "date") || !kstrcmp(c, "time")) {
        struct rtc t; rtc_read(&t);
        tprintf("%04d-%02d-%02d %02d:%02d:%02d (RTC)\n", t.y, t.mo, t.d, t.h, t.m, t.s);
    }
    else if (!kstrcmp(c, "uptime")) {
        u32 s = ticks / 100;
        tprintf("up %ud %02u:%02u:%02u\n", s / 86400, (s / 3600) % 24, (s / 60) % 60, s % 60);
    }
    else if (!kstrcmp(c, "mem")) {
        if (mem_kb) tprintf("Memory: %u KB (%u MB)\n", mem_kb, mem_kb / 1024);
        else tputs("Memory size unknown (no multiboot info).\n");
        tprintf("Kernel back buffer: %u KB\n", (u32)(sizeof back / 1024));
    }
    else if (!kstrcmp(c, "vmprobe")) cmd_vmprobe();
    else if (!kstrcmp(c, "disk") || !kstrcmp(c, "drives")) {
        if (!n_drives()) { tputs("No disk detected.\nStart QEMU with: -drive file=disk.img,format=raw,if=ide\n"); return; }
        for (int d = 0; d < N_DRIVES; d++) {
            if (!drv[d].present) continue;
            char t[16]; dtype_str(d, t, sizeof t);
            tprintf(" %c: %s  %u MB  %s\n", 'C' + d, drv[d].model, drv[d].sectors / 2048, t);
        }
        tprintf("LeactedFS: %s\n", fs_on_disk ? (fs_ver == 1 ? "mounted from a drive (old v1: 15 files of 4 KB, see fsupgrade)" : "mounted from a drive (v2: 64 files of 128 KB)") : "RAM only (use the Installer)");
    }
    else if (!kstrcmp(c, "beep")) {
        i32 hz = 880; if (ac > 1) parse_int(av[1], &hz);
        beep(hz, 200);
    }
    else if (!kstrcmp(c, "open")) {
        if (ac < 2) { tputs("Usage: open term|note|paint|files|clock|about|install\n"); return; }
        const char *a = av[1];
        if (!kstrcmp(a, "term")) open_app(A_TERM);
        else if (!kstrcmp(a, "note")) open_app(A_NOTE);
        else if (!kstrcmp(a, "paint")) open_app(A_PAINT);
        else if (!kstrcmp(a, "files")) open_app(A_FILES);
        else if (!kstrcmp(a, "clock")) open_app(A_CLOCK);
        else if (!kstrcmp(a, "about")) open_app(A_ABOUT);
        else if (!kstrcmp(a, "install")) open_app(A_INSTALL);
        else if (!kstrcmp(a, "settings")) open_app(A_SETTINGS);
        else if (!kstrcmp(a, "task")) open_app(A_TASK);
        else if (!kstrcmp(a, "calc")) open_app(A_CALC);
        else tputs("Unknown app.\n");
    }
    else if (!kstrcmp(c, "run") || !kstrcmp(c, "start")) {
        if (ac < 2) { tputs("Usage: run APP   (see: apps)\n"); return; }
        cmd_run(av[1]);
    }
    else if (!kstrcmp(c, "fsupgrade")) {
        int r = fs_upgrade();
        if (r < 0) tputs(fs_on_disk ? "Nothing to do: LeactedFS is already v2.\n" : "No LeactedFS drive is mounted.\n");
        else if (r == 0) tputs("Could not upgrade (disk needs about 9 MB). Nothing changed.\n");
        else { tputs("Upgraded to LeactedFS v2: 64 files of 128 KB.\n"); if (wins[A_FILES].open) fm_refresh(); }
    }
    else if (!kstrcmp(c, "leact-get") || !kstrcmp(c, "leactget")) cmd_leactget(av, ac);
    else if (net_command(c, av, ac)) { }
    else if (!kstrcmp(c, "apps")) cmd_apps();
    else if (!kstrcmp(c, "appinfo")) {
        if (ac < 2) { tputs("Usage: appinfo APP\n"); return; }
        cmd_appinfo(av[1]);
    }
    else if (!kstrcmp(c, "install")) open_app(A_INSTALL);
    else if (!kstrcmp(c, "screen")) {
        int m = -1;
        if (ac >= 2) for (int i = 0; i < N_MODES; i++) { char t[8]; ksnprintf(t, sizeof t, "%d", scr_modes[i][0]); if (!kstrcmp(av[1], t)) m = i; }
        if (m < 0) { tprintf("Screen: %dx%d\nUsage: screen 640 | 800 | 1024 | 1280\n", W, H); return; }
        set_mode(m); settings_save();
        tprintf("Screen: %dx%d\n", W, H);
    }
    else if (!kstrcmp(c, "theme")) {
        int t = -1;
        if (ac >= 2) {
            if (!kstrcmp(av[1], "xp")) t = TH_XP;
            else if (!kstrcmp(av[1], "unity") || !kstrcmp(av[1], "ubuntu")) t = TH_UNITY;
            else if (!kstrcmp(av[1], "kde")) t = TH_KDE;
            else if (!kstrcmp(av[1], "lmodern")) t = TH_LMODERN;
        }
        if (t < 0) { tprintf("Current theme: %s\nUsage: theme xp | unity | kde | lmodern\n", themes[th_id].name); return; }
        theme_apply(t); settings_save();
        tprintf("Theme: %s\n", themes[t].name);
    }
    else if (!kstrcmp(c, "super")) { is_root = !is_root; tputs(is_root ? "Super mode ON\n" : "Super mode OFF\n"); }
    else if (!kstrcmp(c, "reboot")) { tputs("Rebooting...\n"); reboot_now(); }
    else if (!kstrcmp(c, "shutdown") || !kstrcmp(c, "halt")) power_off();
    else if (!kstrcmp(c, "desktop") || !kstrcmp(c, "startx")) {
        if (!cmd_mode) tputs("You are already on the desktop.\n"); else set_cmd_mode(0);
    }
    else if (!kstrcmp(c, "cmdmode")) {
        if (cmd_mode) tputs("You are already in LeactedCmd.\n"); else set_cmd_mode(1);
    }
    else if (!kstrcmp(c, "exit")) { if (cmd_mode) tputs("Type desktop to start the desktop, reboot or shutdown.\n"); else close_app(A_TERM); }
    else tprintf("Unknown: %s\n", av[0]);
}

static void term_commit(void) {
    tputs(prompt()); tputs(iline); tputc('\n');
    char cmd[ILMAX + 1]; kstrcpy(cmd, iline, sizeof cmd);
    if (ilen) {
        if (nhist == NHIST) { memmove(hist[0], hist[1], (NHIST - 1) * (ILMAX + 1)); nhist--; }
        kstrcpy(hist[nhist++], iline, ILMAX + 1);
    }
    hpos = nhist; ilen = 0; iline[0] = 0;
    run_cmd(cmd);
}
static void term_key(int k) {
    if (k == K_PGUP) { int mx = trow >= TR ? trow - TR + 1 : 0; tscroll += TR - 3; if (tscroll > mx) tscroll = mx; return; }
    if (k == K_PGDN) { tscroll -= TR - 3; if (tscroll < 0) tscroll = 0; return; }
    if (tjob) { if (k == 3) tjob_cancel(); return; }
    tscroll = 0;
    if (k >= 32 && k < 127) { if (ilen < ILMAX) { iline[ilen++] = k; iline[ilen] = 0; } }
    else if (k == '\b') { if (ilen) iline[--ilen] = 0; }
    else if (k == '\n') term_commit();
    else if (k == 12) tclear();
    else if (k == 3) { tputs(prompt()); tputs(iline); tputs("^C\n"); ilen = 0; iline[0] = 0; hpos = nhist; }
    else if (k == K_UP) { if (hpos > 0) { hpos--; kstrcpy(iline, hist[hpos], ILMAX + 1); ilen = slen(iline); } }
    else if (k == K_DOWN) {
        if (hpos < nhist - 1) { hpos++; kstrcpy(iline, hist[hpos], ILMAX + 1); ilen = slen(iline); }
        else { hpos = nhist; ilen = 0; iline[0] = 0; }
    }
}
static const u32 term_cols[4] = { RGB(120, 230, 120), RGB(210, 210, 210), RGB(255, 190, 60), RGB(100, 220, 240) };
static void term_draw(int x, int y, int w, int h) {
    rect(x, y, w, h, RGB(12, 12, 12));
    u32 tfg = term_cols[term_color_idx];
    int top = trow >= TR ? trow - TR + 1 : 0;
    top -= tscroll; if (top < 0) top = 0;
    for (int r = top; r < top + TR && r <= trow; r++) {
        int py = y + 6 + (r - top) * 10;
        if (r < trow || tcol) draw_str(x + 6, py, tg[r], tfg);
        if (r == trow && !tjob) {
            int px = x + 6 + tcol * 8;
            px = draw_str(px, py, prompt(), RGB(80, 255, 80));
            int avail = TC - tcol - slen(prompt()) - 1, il = slen(iline);
            px = draw_str(px, py, il > avail && avail > 0 ? iline + il - avail : iline, RGB(230, 230, 230));
            if ((ticks / 50) & 1) rect(px, py, 8, 8, RGB(230, 230, 230));
        }
    }
    if (tscroll) draw_str(x + w - 8 * 8 - 14, y + 6, "[scroll]", RGB(255, 200, 80));
}

/* ------------------------------------------------------------------ */
/* Notepad                                                             */
/* ------------------------------------------------------------------ */
static int note_layout(int tx, int ty, int cols, int rows, int skip, int draw, int *ccol, int *crow) {
    int col = 0, row = 0;
    for (int i = 0; i < nlen; i++) {
        char c = nbuf[i];
        if (c == '\n') { row++; col = 0; continue; }
        if (col >= cols) { row++; col = 0; }
        if (draw && row >= skip && row - skip < rows) draw_char(tx + col * 8, ty + (row - skip) * 10, c, C_BLACK);
        col++;
    }
    if (col >= cols) { row++; col = 0; }
    if (ccol) *ccol = col;
    if (crow) *crow = row;
    return row + 1;
}
static void note_save(void) {
    int i = fs_create_in(note_parent, nname);
    if (i < 0) { kstrcpy(nmsg, "Disk full!", sizeof nmsg); return; }
    int r = fs_store(i, nbuf, nlen);
    kstrcpy(nmsg, r == 0 ? "Saved to disk." : r == 1 ? "Saved (RAM only)." : "Disk error!", sizeof nmsg);
    if (r >= 0) ndirty = 0;
}
static void note_draw(int x, int y, int w, int h) {
    int tw = w - 12, th = h - 42;
    rect(x + 6, y + 6, tw, th, C_LIGHT);
    frame(x + 5, y + 5, tw + 2, th + 2, C_DARK);
    int cols = (tw - 8) / 8, rows = (th - 8) / 10;
    int total = note_layout(0, 0, cols, rows, 0, 0, NULL, NULL);
    int skip = total > rows ? total - rows : 0;
    int cc, cr;
    note_layout(x + 10, y + 10, cols, rows, skip, 1, &cc, &cr);
    if ((ticks / 50) & 1) rect(x + 10 + cc * 8, y + 10 + (cr - skip) * 10, 7, 9, RGB(0, 0, 120));
    button(x + 6, y + h - 28, 60, 22, "Save", 0);
    button(x + 72, y + h - 28, 60, 22, "Close", 0);
    drawf(x + 142, y + h - 24, C_TEXT, "%s%s", nname, ndirty ? "*" : "");
    if (nmsg[0]) draw_str(x + 142, y + h - 14, nmsg, RGB(0, 100, 0));
}
static void note_key(int k) {
    if (k == 19) { note_save(); return; }          /* ctrl+S */
    if (k >= 32 && k < 127) { if (nlen < NOTE_MAX) { nbuf[nlen++] = k; nbuf[nlen] = 0; ndirty = 1; nmsg[0] = 0; } }
    else if (k == '\n') { if (nlen < NOTE_MAX) { nbuf[nlen++] = '\n'; nbuf[nlen] = 0; ndirty = 1; } }
    else if (k == '\b') { if (nlen) { nbuf[--nlen] = 0; ndirty = 1; } }
}
static void note_click(int rx, int ry) {
    int h = CH(A_NOTE);
    if (inrect(rx, ry, 6, h - 28, 60, 22)) note_save();
    else if (inrect(rx, ry, 72, h - 28, 60, 22)) close_app(A_NOTE);
}

/* ------------------------------------------------------------------ */
/* Paint                                                               */
/* ------------------------------------------------------------------ */
#define PW 400
#define PH 280
static u8 canvas[PH][PW];
static const u32 pal[10] = {
    RGB(0, 0, 0), RGB(255, 255, 255), RGB(128, 128, 128), RGB(224, 32, 32), RGB(240, 128, 32),
    RGB(240, 208, 32), RGB(32, 160, 32), RGB(32, 192, 208), RGB(32, 64, 224), RGB(128, 48, 192)
};
static int pcol = 0, psize = 3, plastx = -1, plasty = -1;
static const int psizes[4] = { 1, 3, 5, 9 };

static void stamp(int cx, int cy) {
    int s = psize, o = s / 2;
    for (int j = 0; j < s; j++) for (int i = 0; i < s; i++) {
        int px = cx - o + i, py = cy - o + j;
        if (px >= 0 && px < PW && py >= 0 && py < PH) canvas[py][px] = pcol;
    }
}
static void paint_stroke(int cx, int cy) {
    if (plastx < 0) { stamp(cx, cy); }
    else {
        int x0 = plastx, y0 = plasty;
        int dx = cx > x0 ? cx - x0 : x0 - cx, dy = cy > y0 ? y0 - cy : cy - y0;
        int sx = x0 < cx ? 1 : -1, sy = y0 < cy ? 1 : -1, err = dx + dy;
        for (;;) {
            stamp(x0, y0);
            if (x0 == cx && y0 == cy) break;
            int e2 = 2 * err;
            if (e2 >= dy) { err += dy; x0 += sx; }
            if (e2 <= dx) { err += dx; y0 += sy; }
        }
    }
    plastx = cx; plasty = cy;
}
static void paint_draw(int x, int y, int w, int h) {
    (void)w; (void)h;
    frame(x + 7, y + 7, PW + 2, PH + 2, C_DARK);
    for (int j = 0; j < PH; j++) {
        u32 *row = &back[(y + 8 + j) * W + x + 8];
        if (y + 8 + j >= cly1 || y + 8 + j < cly0) continue;
        for (int i = 0; i < PW; i++) if (x + 8 + i >= clx0 && x + 8 + i < clx1) row[i] = pal[canvas[j][i]];
    }
    for (int i = 0; i < 10; i++) {
        rect(x + 8 + i * 28, y + 298, 24, 24, pal[i]);
        frame(x + 8 + i * 28, y + 298, 24, 24, i == pcol ? RGB(255, 0, 255) : C_DARK);
    }
    for (int i = 0; i < 4; i++) {
        char b[4]; ksnprintf(b, sizeof b, "%d", psizes[i]);
        button(x + 416, y + 8 + i * 24, 36, 20, b, psize == psizes[i]);
    }
    button(x + 416, y + 110, 36, 20, "Ers", 0);
    button(x + 416, y + 134, 36, 20, "Clr", 0);
    drawf(x + 300, y + 306, C_TEXT, "Color %d  Brush %d", pcol + 1, psize);
}
static void paint_click(int rx, int ry) {
    for (int i = 0; i < 10; i++) if (inrect(rx, ry, 8 + i * 28, 298, 24, 24)) { pcol = i; return; }
    for (int i = 0; i < 4; i++) if (inrect(rx, ry, 416, 8 + i * 24, 36, 20)) { psize = psizes[i]; return; }
    if (inrect(rx, ry, 416, 110, 36, 20)) { pcol = 1; psize = 9; return; }
    if (inrect(rx, ry, 416, 134, 36, 20)) { memset(canvas, 1, sizeof canvas); return; }
    plastx = -1;
}
static void paint_drag(int rx, int ry) {
    int cx = rx - 8, cy = ry - 8;
    if (cx >= 0 && cx < PW && cy >= 0 && cy < PH) paint_stroke(cx, cy); else plastx = -1;
}

/* ------------------------------------------------------------------ */
/* Clock                                                               */
/* ------------------------------------------------------------------ */
static void clock_draw(int x, int y, int w, int h) {
    (void)h;
    struct rtc t; rtc_read(&t);
    int cx = x + w / 2, cy = y + 105;
    fill_circle(cx, cy, 92, C_DARK);
    fill_circle(cx, cy, 90, C_LIGHT);
    for (int i = 0; i < 60; i++) {
        int x0 = cx + sin60[i] * 82 / 256, y0 = cy - sin60[(i + 15) % 60] * 82 / 256;
        int x1 = cx + sin60[i] * 88 / 256, y1 = cy - sin60[(i + 15) % 60] * 88 / 256;
        if (i % 5 == 0) { x0 = cx + sin60[i] * 76 / 256; y0 = cy - sin60[(i + 15) % 60] * 76 / 256; line(x0, y0, x1, y1, C_BLACK); line(x0 + 1, y0, x1 + 1, y1, C_BLACK); }
        else pset(x1, y1, C_DARK);
    }
    int hi = ((t.h % 12) * 5 + t.m / 12) % 60;
    line(cx, cy, cx + sin60[hi] * 50 / 256, cy - sin60[(hi + 15) % 60] * 50 / 256, C_BLACK);
    line(cx + 1, cy, cx + 1 + sin60[hi] * 50 / 256, cy - sin60[(hi + 15) % 60] * 50 / 256, C_BLACK);
    line(cx, cy, cx + sin60[t.m] * 72 / 256, cy - sin60[(t.m + 15) % 60] * 72 / 256, RGB(0, 0, 160));
    line(cx, cy, cx + sin60[t.s] * 80 / 256, cy - sin60[(t.s + 15) % 60] * 80 / 256, RGB(220, 0, 0));
    fill_circle(cx, cy, 3, C_BLACK);
    char b[24]; ksnprintf(b, sizeof b, "%02d:%02d:%02d", t.h, t.m, t.s);
    draw_str_s(cx - 96, y + 212, b, C_TEXT, 3);
    ksnprintf(b, sizeof b, "%04d-%02d-%02d (RTC)", t.y, t.mo, t.d);
    draw_str_c(cx, y + 244, b, C_TEXT);
    u32 s = ticks / 100;
    ksnprintf(b, sizeof b, "Uptime %02u:%02u:%02u", (s / 3600) % 100, (s / 60) % 60, s % 60);
    draw_str_c(cx, y + 260, b, C_DARK);
}

/* ------------------------------------------------------------------ */
/* Hex viewer                                                          */
/* ------------------------------------------------------------------ */
#define HEX_MAX 131072
static u8 hbuf[HEX_MAX];
static u32 hlen, htotal, hscroll;
static char hname[48];

static void hex_open(const struct fref *f) {
    open_app(A_HEX);
    kstrcpy(hname, f->name, sizeof hname);
    hlen = fref_load(f, hbuf, HEX_MAX);
    htotal = f->size ? f->size : hlen;
    hscroll = 0;
}
static int hex_rows(int h) { return (h - 66) / 10; }
static u32 hex_maxscroll(int rows) { u32 tr = (hlen + 7) / 8; return tr > (u32)rows ? tr - rows : 0; }
static void hex_draw(int x, int y, int w, int h) {
    int rows = hex_rows(h);
    char nm[42]; kstrcpy(nm, hname, sizeof nm);
    draw_str(x + 8, y + 6, nm, C_TEXT);
    drawf(x + 8, y + 18, C_DARK, "%u bytes%s", htotal, htotal > hlen ? " (first 128 KB shown)" : "");
    rect(x + 6, y + 32, w - 12, rows * 10 + 6, RGB(16, 18, 28));
    for (int r = 0; r < rows; r++) {
        u32 off = (hscroll + r) * 8;
        if (off >= hlen) break;
        char b[32], a[10]; int p = 0;
        for (int k = 0; k < 8; k++) {
            if (off + k < hlen) {
                u8 c = hbuf[off + k];
                p += ksnprintf(b + p, (int)sizeof b - p, "%02x ", c);
                a[k] = (c >= 32 && c < 127) ? (char)c : '.';
            } else { b[p++] = ' '; b[p++] = ' '; b[p++] = ' '; a[k] = ' '; }
        }
        b[p] = 0; a[8] = 0;
        int ry = y + 35 + r * 10;
        drawf(x + 12, ry, RGB(110, 190, 230), "%05x", off);
        draw_str(x + 68, ry, b, RGB(210, 210, 215));
        draw_str(x + 68 + 24 * 8 + 6, ry, a, RGB(120, 230, 120));
    }
    button(x + 6, y + h - 28, 46, 22, "Top", 0);
    button(x + 58, y + h - 28, 46, 22, "PgUp", 0);
    button(x + 110, y + h - 28, 46, 22, "PgDn", 0);
    button(x + 162, y + h - 28, 46, 22, "End", 0);
    drawf(x + 218, y + h - 20, C_DARK, "Row %u / %u", hscroll + 1, (hlen + 7) / 8);
}
static void hex_scroll(int d, int rows) {
    i32 v = (i32)hscroll + d; u32 mx_ = hex_maxscroll(rows);
    if (v < 0) v = 0;
    if ((u32)v > mx_) v = (i32)mx_;
    hscroll = (u32)v;
}
static void hex_key(int k) {
    int rows = hex_rows(CH(A_HEX));
    if (k == K_UP) hex_scroll(-1, rows); else if (k == K_DOWN) hex_scroll(1, rows);
    else if (k == K_PGUP) hex_scroll(-rows, rows); else if (k == K_PGDN) hex_scroll(rows, rows);
    else if (k == K_HOME) hscroll = 0; else if (k == K_END) hscroll = hex_maxscroll(rows);
}
static void hex_click(int rx, int ry) {
    int h = CH(A_HEX);
    if (ry < h - 28 || ry >= h - 6) return;
    if (inrect(rx, ry, 6, h - 28, 46, 22)) hex_key(K_HOME);
    else if (inrect(rx, ry, 58, h - 28, 46, 22)) hex_key(K_PGUP);
    else if (inrect(rx, ry, 110, h - 28, 46, 22)) hex_key(K_PGDN);
    else if (inrect(rx, ry, 162, h - 28, 46, 22)) hex_key(K_END);
}

/* ------------------------------------------------------------------ */
/* Image viewer (BMP: 1/4/8/24/32-bit, uncompressed)                   */
/* ------------------------------------------------------------------ */
#define IMG_MAX 524288
static u8 ibuf[IMG_MAX];
static u32 img_len, ioff, istride, ipal[256];
static char iname[48];
static const char *imsg;
static int iw, ih, ibpp, itop, iok;

static void img_parse(void) {
    iok = 0; imsg = NULL;
    if (img_len < 54 || ibuf[0] != 'B' || ibuf[1] != 'M') { imsg = "Not a BMP picture"; return; }
    u32 dib = rd32(ibuf + 14);
    if (dib < 40) { imsg = "Old BMP format not supported"; return; }
    i32 w = (i32)rd32(ibuf + 18), h = (i32)rd32(ibuf + 22);
    u32 bpp = rd16(ibuf + 28), comp = rd32(ibuf + 30);
    ioff = rd32(ibuf + 10);
    itop = h < 0; if (h < 0) h = -h;
    if (w <= 0 || h <= 0 || w > 8192 || h > 8192) { imsg = "Bad picture size"; return; }
    if (comp != 0 && !(comp == 3 && bpp == 32)) { imsg = "Compressed BMP not supported"; return; }
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) { imsg = "Unsupported color depth"; return; }
    istride = (((u32)w * bpp + 31) / 32) * 4;
    if (ioff > img_len || istride * (u32)h > img_len - ioff) { imsg = "File is truncated"; return; }
    if (bpp <= 8) {
        u32 ncol = rd32(ibuf + 46), po = 14 + dib;
        if (!ncol || ncol > (1u << bpp)) ncol = 1u << bpp;
        memset(ipal, 0, sizeof ipal);
        for (u32 i = 0; i < ncol; i++)
            if (po + i * 4 + 3 < img_len) ipal[i] = (ibuf[po + i * 4 + 2] << 16) | (ibuf[po + i * 4 + 1] << 8) | ibuf[po + i * 4];
    }
    iw = w; ih = h; ibpp = (int)bpp; iok = 1;
}
static void img_open(const struct fref *f) {
    open_app(A_IMG);
    kstrcpy(iname, f->name, sizeof iname);
    img_len = 0; iok = 0;
    if (f->size > IMG_MAX) { imsg = "Picture is larger than 512 KB"; return; }
    img_len = fref_load(f, ibuf, IMG_MAX);
    img_parse();
}
static u32 img_px(int x, int y) {
    const u8 *row = ibuf + ioff + (u32)(itop ? y : ih - 1 - y) * istride;
    switch (ibpp) {
    case 24: { const u8 *p = row + x * 3; return (p[2] << 16) | (p[1] << 8) | p[0]; }
    case 32: { const u8 *p = row + x * 4; return (p[2] << 16) | (p[1] << 8) | p[0]; }
    case 8: return ipal[row[x]];
    case 4: { u8 b = row[x >> 1]; return ipal[(x & 1) ? (b & 15) : (b >> 4)]; }
    case 1: return ipal[(row[x >> 3] >> (7 - (x & 7))) & 1];
    }
    return 0;
}
static void img_draw(int x, int y, int w, int h) {
    int ax = x + 4, ay = y + 4, aw = w - 8, ah = h - 32;
    rect(ax, ay, aw, ah, RGB(70, 72, 80));
    if (!iok) { draw_str_c(ax + aw / 2, ay + ah / 2 - 4, imsg ? imsg : "No picture", RGB(240, 240, 240)); }
    else {
        int dw = iw, dh = ih;
        if (dw > aw || dh > ah) {
            if ((u32)iw * (u32)ah > (u32)ih * (u32)aw) { dw = aw; dh = ih * aw / iw; }
            else { dh = ah; dw = iw * ah / ih; }
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
        static int xs[640];
        for (int i = 0; i < dw && i < 640; i++) xs[i] = i * iw / dw;
        int ox = ax + (aw - dw) / 2, oy = ay + (ah - dh) / 2;
        for (int j = 0; j < dh; j++) {
            int sy = j * ih / dh;
            for (int i = 0; i < dw && i < 640; i++) pset(ox + i, oy + j, img_px(xs[i], sy));
        }
    }
    char nm[32]; kstrcpy(nm, iname, sizeof nm);
    if (iok) drawf(x + 6, y + h - 20, C_TEXT, "%s  %dx%d, %d-bit", nm, iw, ih, ibpp);
    else drawf(x + 6, y + h - 20, C_TEXT, "%s", nm);
}

/* ------------------------------------------------------------------ */
/* "Open with" dialog                                                  */
/* ------------------------------------------------------------------ */
static struct fref ow_ref;
static int ow_sel, ow_rec;
#define OW_N 5
static char ow_msg[48];
static const char *ow_apps[OW_N] = { "Notepad", "Image Viewer", "Hex Viewer", "Run as app", "Sound Player" };
static const char *ow_desc[OW_N] = { "View and edit text files", "View BMP pictures", "Show raw bytes of any file", "Start a LeactedOS app", "Play WAV sound files" };

static int ext_is(const char *name, const char *ext) {
    const char *dot = NULL;
    for (const char *p = name; *p; p++) if (*p == '.') dot = p;
    if (!dot) return 0;
    dot++;
    while (*dot && *ext) { if (klower(*dot) != *ext) return 0; dot++; ext++; }
    return !*dot && !*ext;
}
static int ow_recommend(const char *name) {
    static const char *txt[] = { "txt", "cfg", "c", "h", "md", "log", "ini", "bat", "csv", "sh", "py", "json", "asm", "s", "xml", "html", "htm", "conf", "inf", NULL };
    for (int i = 0; txt[i]; i++) if (ext_is(name, txt[i])) return 0;
    if (ext_is(name, "bmp")) return 1;
    if (ext_is(name, "wav")) return 4;
    if (ext_is(name, "lapp")) return 3;
    return 2;
}
static void openwith_show(const struct fref *f) {
    ow_ref = *f; ow_msg[0] = 0;
    ow_rec = ow_recommend(f->name);
    ow_sel = ow_rec;
    open_app(A_OPENWITH);
    raise_app(A_OPENWITH);
}
static void ow_launch(void) {
    struct fref f = ow_ref;
    if (ow_sel == 3) {
        const char *err = lapp_run_fref(&f);
        if (err) { kstrcpy(ow_msg, err, sizeof ow_msg); return; }
        close_app(A_OPENWITH);
        return;
    }
    close_app(A_OPENWITH);
    if (ow_sel == 4) { sound_play_fref(&f); return; }
    if (ow_sel == 0) {
        if (f.kind == 1) note_open_slot((int)f.cluster);
        else {
            static u8 tmp[NOTE_MAX + 1];
            u32 n = fref_load(&f, tmp, NOTE_MAX);
            note_open_data(f.name, tmp, n, 1, f.size > NOTE_MAX);
        }
    } else if (ow_sel == 1) img_open(&f);
    else hex_open(&f);
}
static void ow_draw(int x, int y, int w, int h) {
    char nm[34]; kstrcpy(nm, ow_ref.name, sizeof nm);
    draw_str(x + 10, y + 10, "Open file with:", C_TEXT);
    draw_str(x + 10, y + 24, nm, RGB(0, 70, 190));
    drawf(x + 10, y + 36, C_DARK, "%u bytes", ow_ref.size);
    for (int i = 0; i < OW_N; i++) {
        int ry = y + 54 + i * 40, sel = ow_sel == i;
        rect(x + 8, ry, w - 16, 36, sel ? RGB(255, 255, 255) : C_FACE);
        frame(x + 8, ry, w - 16, 36, sel ? RGB(49, 106, 197) : C_DARK);
        rect(x + 14, ry + 6, 22, 22, i == 0 ? RGB(60, 110, 220) : i == 1 ? RGB(60, 170, 70) : i == 2 ? RGB(90, 100, 120) : i == 3 ? RGB(230, 140, 40) : RGB(150, 70, 200));
        draw_str(x + 44, ry + 8, ow_apps[i], C_TEXT);
        draw_str(x + 44, ry + 21, ow_desc[i], C_DARK);
        if (i == ow_rec) draw_str(x + w - 108, ry + 8, "recommended", RGB(0, 110, 0));
        fill_circle_aa(x + w - 24, ry + 26, 5, C_DARK); fill_circle_aa(x + w - 24, ry + 26, 4, C_LIGHT);
        if (sel) fill_circle_aa(x + w - 24, ry + 26, 2, RGB(49, 106, 197));
    }
    if (ow_msg[0]) draw_str(x + 6, y + h - 46, ow_msg, RGB(190, 20, 20));
    button(x + w - 146, y + h - 30, 62, 22, "Open", 0);
    button(x + w - 76, y + h - 30, 62, 22, "Cancel", 0);
}
static void ow_click(int rx, int ry) {
    int w = CW(A_OPENWITH), h = CH(A_OPENWITH);
    for (int i = 0; i < OW_N; i++) if (inrect(rx, ry, 8, 54 + i * 40, w - 16, 36)) { ow_sel = i; ow_msg[0] = 0; return; }
    if (inrect(rx, ry, w - 146, h - 30, 62, 22)) ow_launch();
    else if (inrect(rx, ry, w - 76, h - 30, 62, 22)) close_app(A_OPENWITH);
}
static void ow_key(int k) {
    if (k == K_UP && ow_sel > 0) ow_sel--;
    else if (k == K_DOWN && ow_sel < OW_N - 1) ow_sel++;
    else if (k == '\n') ow_launch();
    else if (k == K_ESC) close_app(A_OPENWITH);
}

/* ------------------------------------------------------------------ */
/* Sound: volume, test sounds, WAV player                              */
/* ------------------------------------------------------------------ */
static char snd_msg[64];
static void settings_save(void);
static void sound_play_fref(const struct fref *f) {
    open_app(A_SOUND); raise_app(A_SOUND);
    if (!au_ok) { kstrcpy(snd_msg, "No sound card (start QEMU with -device AC97).", sizeof snd_msg); }
    snd_stop();
    u32 n = fref_load(f, au_wav, AU_WAV_MAX);
    const char *err = snd_play_wav(au_wav, n, f->name);
    if (err) kstrcpy(snd_msg, err, sizeof snd_msg);
    else if (au_ok) snd_msg[0] = 0;
}
static void sound_set_vol(int v) { au_vol = v < 0 ? 0 : v > 100 ? 100 : v; if (au_vol) au_mute = 0; settings_save(); }
#define SN_BAR_X 98
#define SN_BAR_W 170
static void sound_draw(int x, int y, int w, int h) {
    (void)h;
    drawf(x + 10, y + 10, C_TEXT, "Sound card: %s", au_ok ? au_card : "none found");
    if (!au_ok) {
        draw_str(x + 10, y + 24, "Start QEMU with:  -audiodev dsound,id=s", RGB(170, 40, 0));
        draw_str(x + 10, y + 36, "                  -device AC97,audiodev=s", RGB(170, 40, 0));
    } else draw_str(x + 10, y + 24, "48 kHz stereo, software mixer", C_DARK);
    draw_str(x + 10, y + 56, "Volume", C_TEXT);
    button(x + 66, y + 52, 24, 20, "-", 0);
    rect(x + SN_BAR_X, y + 55, SN_BAR_W, 14, C_LIGHT); frame(x + SN_BAR_X, y + 55, SN_BAR_W, 14, C_DARK);
    rect(x + SN_BAR_X + 1, y + 56, (SN_BAR_W - 2) * (au_mute ? 0 : au_vol) / 100, 12, RGB(60, 150, 60));
    button(x + SN_BAR_X + SN_BAR_W + 6, y + 52, 24, 20, "+", 0);
    drawf(x + SN_BAR_X + SN_BAR_W + 36, y + 56, C_TEXT, au_mute ? "mute" : "%d%%", au_vol);
    rect(x + 10, y + 84, 12, 12, C_LIGHT); frame(x + 10, y + 84, 12, 12, C_DARK); if (au_mute) draw_str(x + 12, y + 86, "x", C_BLACK);
    draw_str(x + 28, y + 86, "Mute", C_TEXT);
    rect(x + 110, y + 84, 12, 12, C_LIGHT); frame(x + 110, y + 84, 12, 12, C_DARK); if (au_chime) draw_str(x + 112, y + 86, "x", C_BLACK);
    draw_str(x + 128, y + 86, "Startup sound", C_TEXT);
    button(x + 10, y + 108, 84, 24, "Test tone", 0);
    button(x + 102, y + 108, 84, 24, "Demo tune", 0);
    button(x + 194, y + 108, 84, 24, "Stop", 0);
    draw_str(x + 10, y + 146, "Now playing:", C_DARK);
    draw_str(x + 106, y + 146, au_name[0] ? au_name : snd_busy() ? "(tones)" : "(nothing)", C_TEXT);
    const struct au_voice *v = &au_v[1];
    int pct = v->on && v->n ? (int)((v->pos >> 16) * 100 / v->n) : 0;
    rect(x + 10, y + 162, w - 20, 10, C_LIGHT); frame(x + 10, y + 162, w - 20, 10, C_DARK);
    rect(x + 11, y + 163, (w - 22) * pct / 100, 8, RGB(60, 110, 220));
    if (v->on && v->rs) { u32 rate = v->rs * 375u / 512u; u32 sec = (v->pos >> 16) / (rate ? rate : 1), tot = v->n / (rate ? rate : 1); drawf(x + 10, y + 176, C_DARK, "%u:%02u / %u:%02u", sec / 60, sec % 60, tot / 60, tot % 60); }
    draw_str(x + 10, y + 196, "Level", C_DARK);
    rect(x + 56, y + 196, w - 66, 8, C_LIGHT); frame(x + 56, y + 196, w - 66, 8, C_DARK);
    int lv = (w - 68) * au_peak / 32768; rect(x + 57, y + 197, lv, 6, au_peak > 29000 ? RGB(210, 50, 40) : RGB(60, 170, 70));
    draw_str(x + 10, y + 214, snd_msg[0] ? snd_msg : "Open a .wav in the File Manager to play it here.", snd_msg[0] ? RGB(190, 20, 20) : C_DARK);
}
static void sound_click(int rx, int ry) {
    if (inrect(rx, ry, 66, 52, 24, 20)) sound_set_vol(au_vol - 5);
    else if (inrect(rx, ry, SN_BAR_X + SN_BAR_W + 6, 52, 24, 20)) sound_set_vol(au_vol + 5);
    else if (inrect(rx, ry, SN_BAR_X, 52, SN_BAR_W, 20)) sound_set_vol((rx - SN_BAR_X) * 100 / SN_BAR_W);
    else if (inrect(rx, ry, 10, 84, 80, 12)) { au_mute ^= 1; settings_save(); }
    else if (inrect(rx, ry, 110, 84, 130, 12)) { au_chime ^= 1; settings_save(); }
    else if (inrect(rx, ry, 10, 108, 84, 24)) { snd_stop(); snd_msg[0] = 0; snd_beep(440, 500, 60); if (!au_ok) kstrcpy(snd_msg, "No sound card found.", sizeof snd_msg); }
    else if (inrect(rx, ry, 102, 108, 84, 24)) { snd_stop(); snd_msg[0] = 0; snd_play_string(snd_demo_notes, 50); if (!au_ok) kstrcpy(snd_msg, "No sound card found.", sizeof snd_msg); }
    else if (inrect(rx, ry, 194, 108, 84, 24)) { snd_stop(); snd_msg[0] = 0; }
}
static void sound_key(int k) {
    if (k == K_UP) sound_set_vol(au_vol + 5);
    else if (k == K_DOWN) sound_set_vol(au_vol - 5);
    else if (k == 'm' || k == 'M') { au_mute ^= 1; settings_save(); }
    else if (k == ' ') snd_stop();
}

/* ------------------------------------------------------------------ */
/* App Store                                                           */
/* ------------------------------------------------------------------ */
#define ST_TOP 50
#define ST_ROW 46
static int st_rows(int h) { int n = (h - ST_TOP - 30) / ST_ROW; return n < 1 ? 1 : n; }
static void st_wrap(int x, int y, const char *t, int cols, u32 c) {          /* up to two lines */
    char ln[64]; int n = slen(t), a = 0;
    for (int row = 0; row < 2 && a < n; row++) {
        int e = a + cols; if (e >= n) e = n; else { int k = e; while (k > a && t[k] != ' ') k--; if (k > a) e = k; }
        int l = e - a; if (l > 62) l = 62; memcpy(ln, t + a, (size_t)l); ln[l] = 0;
        draw_str(x, y + row * 11, ln, c);
        a = e; while (t[a] == ' ') a++;
    }
}
static void store_draw(int x, int y, int w, int h) {
    rect(x, y, w, ST_TOP - 4, RGB(30, 60, 110));
    draw_str_s(x + 12, y + 8, "App Store", C_LIGHT, 2);
    button(x + w - 92, y + 10, 80, 22, "Refresh", 0);
    char u[48]; kstrcpy(u, lg_use_remote() ? lg_url : "repository disk", sizeof u);
    draw_str(x + 12, y + 32, u, RGB(180, 200, 235));
    int rows = st_rows(h), shown = 0;
    int lw = w - 18;
    rect(x, y + ST_TOP - 2, lw, rows * ST_ROW + 2, C_LIGHT);
    if (st_state == 1) draw_str(x + 14, y + ST_TOP + 14, "Loading the app list...", C_TEXT);
    else if (st_state == 3 || st_state == 0) { draw_str(x + 14, y + ST_TOP + 14, "The app list could not be loaded.", RGB(170, 40, 0)); draw_str(x + 14, y + ST_TOP + 30, "Press Refresh to try again.", C_DARK); }
    else if (!lg_n) draw_str(x + 14, y + ST_TOP + 14, "The repository is empty.", C_DARK);
    if (st_state == 2) for (int r = 0; r < rows; r++) {
        int i = st_scroll + r; if (i >= lg_n) break;
        const struct lg_app *a = &lg_apps[i];
        int ry = y + ST_TOP + r * ST_ROW, ins = lg_installed_any(a->name), dl = tjob == TJ_STORE && st_stage == 1 && st_dl == i;
        rect(x, ry, lw, ST_ROW - 2, i == st_sel ? RGB(225, 236, 252) : C_LIGHT); rect(x, ry + ST_ROW - 2, lw, 1, RGB(200, 200, 205));
        rect(x + 8, ry + 6, 28, 28, ins ? RGB(70, 160, 80) : RGB(60, 110, 220)); draw_str_s(x + 17, ry + 12, a->name[0] >= 'a' && a->name[0] <= 'z' ? (char[]){(char)(a->name[0] - 32), 0} : (char[]){a->name[0], 0}, C_LIGHT, 2);
        drawf(x + 44, ry + 5, C_BLACK, "%s", a->name); drawf(x + 44 + slen(a->name) * 8 + 8, ry + 5, C_DARK, "v%s", a->ver[0] ? a->ver : "?");
        if (ins) draw_str(x + 44 + slen(a->name) * 8 + 8 + (slen(a->ver) + 2) * 8 + 8, ry + 5, "installed", RGB(40, 130, 50));
        st_wrap(x + 44, ry + 18, a->desc, (lw - 214 - 44) / 8, C_DARK);
        button(x + lw - 206, ry + 10, 62, 22, dl ? "..." : ins ? "Update" : "Install", 0);
        if (ins) { button(x + lw - 140, ry + 10, 62, 22, "Run", 0); button(x + lw - 74, ry + 10, 62, 22, "Remove", 0); }
        shown++;
    }
    /* scroll bar */
    int sx = x + lw, sh = rows * ST_ROW;
    rect(sx, y + ST_TOP - 2, 18, sh + 2, C_FACE); frame(sx, y + ST_TOP - 2, 18, sh + 2, C_DARK);
    button(sx + 1, y + ST_TOP - 1, 16, 16, "^", 0); button(sx + 1, y + ST_TOP + sh - 16, 16, 16, "v", 0);
    if (lg_n > rows) { int th = (sh - 40) * rows / lg_n, ty = y + ST_TOP + 16 + (sh - 40 - th) * st_scroll / (lg_n - rows); rect(sx + 2, ty, 14, th < 8 ? 8 : th, C_DARK); }
    rect(x, y + h - 26, w, 26, C_FACE);
    draw_str(x + 8, y + h - 18, st_msg[0] ? st_msg : "Apps are saved in LeactedFS. Start them with Run.", st_state == 3 ? RGB(170, 40, 0) : C_TEXT);
}
static void store_click(int rx, int ry) {
    int w = CW(A_STORE), h = CH(A_STORE), rows = st_rows(h), lw = w - 18, sh = rows * ST_ROW;
    if (inrect(rx, ry, w - 92, 10, 80, 22)) { st_refresh(); return; }
    if (inrect(rx, ry, lw, ST_TOP - 2, 18, 18)) { if (st_scroll > 0) st_scroll--; return; }
    if (inrect(rx, ry, lw, ST_TOP + sh - 16, 18, 18)) { if (st_scroll < lg_n - rows) st_scroll++; return; }
    if (st_state != 2 || ry < ST_TOP || rx >= lw) return;
    int r = (ry - ST_TOP) / ST_ROW, i = st_scroll + r;
    if (r >= rows || i >= lg_n) return;
    st_sel = i;
    int ry0 = ST_TOP + r * ST_ROW, ins = lg_installed_any(lg_apps[i].name);
    if (inrect(rx, ry, lw - 206, ry0 + 10, 62, 22)) st_install(i);
    else if (ins && inrect(rx, ry, lw - 140, ry0 + 10, 62, 22)) {
        struct fref fr; memset(&fr, 0, sizeof fr);
        const char *err = lg_open_installed(lg_apps[i].name, &fr) ? lapp_run_fref(&fr) : "App is not installed";
        if (err) ksnprintf(st_msg, sizeof st_msg, "Cannot run: %s", err); else st_msg[0] = 0;
    } else if (ins && inrect(rx, ry, lw - 74, ry0 + 10, 62, 22)) {
        int f = lg_installed(lg_apps[i].name);
        int r = f >= 0 ? fs_delete(f) : fat_delete_root_file(lg_apps[i].name);
        ksnprintf(st_msg, sizeof st_msg, r < 0 ? "Disk write failed!" : "Removed %s.", lg_apps[i].name);
    }
}
static void store_key(int k) {
    int rows = st_rows(CH(A_STORE));
    if (k == K_DOWN && st_sel < lg_n - 1) st_sel++;
    else if (k == K_UP && st_sel > 0) st_sel--;
    else if (k == K_PGDN) st_sel = st_sel + rows < lg_n ? st_sel + rows : lg_n - 1;
    else if (k == K_PGUP) st_sel = st_sel > rows ? st_sel - rows : 0;
    else if (k == 'r' || k == 'R') { st_refresh(); return; }
    else if (k == '\n' && st_state == 2 && st_sel < lg_n) { st_install(st_sel); return; }
    if (st_sel < st_scroll) st_scroll = st_sel;
    if (st_sel >= st_scroll + rows) st_scroll = st_sel - rows + 1;
    if (st_scroll < 0) st_scroll = 0;
}

/* ------------------------------------------------------------------ */
/* File manager: drives, folders, files                                */
/* ------------------------------------------------------------------ */
#define FM_ROWS 22
static u8 fm_tmp[FS_SLOT];
static void fm_show_sel(void);
static void fm_show_sel(void);
static int fm_drive = -1, fm_depth, fm_n, fm_sel = -1, fm_scroll;
static u32 fm_stack[16];
static char fm_path[100];
static struct dent fm_ents[MAX_DENT];
static struct fatvol fm_v;
static char fm_msg[64];
static u32 fm_ltick; static int fm_lrow = -1;

static int fm_less(const struct dent *a, const struct dent *b) {
    if (a->isdir != b->isdir) return a->isdir;
    for (int i = 0;; i++) {
        char x = klower(a->name[i]), y = klower(b->name[i]);
        if (x != y) return x < y;
        if (!x) return 0;
    }
}
static void fm_sort(void) {
    for (int i = 1; i < fm_n; i++) {
        struct dent t = fm_ents[i]; int j = i - 1;
        while (j >= 0 && fm_less(&t, &fm_ents[j])) { fm_ents[j + 1] = fm_ents[j]; j--; }
        fm_ents[j + 1] = t;
    }
}
static u32 fm_arm = 0xFFFF;                 /* system file/folder armed for deletion (press Delete twice) */
static int fm_slot(const struct dent *e) { return (int)e->cluster - (e->isdir ? 1 : 0); }
static int fm_is_leacted(void) { return fm_drive == FM_RAM || (fm_drive >= 0 && drv[fm_drive].type == DT_LEACTED && fm_drive == fs_drive); }
static void fm_refresh(void) {
    fm_n = 0; fm_sel = -1; fm_scroll = 0;
    if (fm_drive < 0) return;
    if (fm_drive == FM_RAM || drv[fm_drive].type == DT_LEACTED) {
        if (fm_drive != FM_RAM && fm_drive != fs_drive) { kstrcpy(fm_msg, "Second LeactedFS drive is not mounted.", sizeof fm_msg); return; }
        for (int i = 0; i < FS_MAX && fm_n < MAX_DENT; i++) if (fsdir[i].used && fs_par(i) == (int)fm_stack[fm_depth]) {
            struct dent *d = &fm_ents[fm_n++];
            kstrcpy(d->name, fsdir[i].name, sizeof d->name);
            d->isdir = fs_isdir(i); d->size = fsdir[i].size; d->cluster = (u32)(d->isdir ? i + 1 : i);
        }
        fm_sort();
    } else if (drv[fm_drive].type == DT_FAT) {
        if (!fat_mount(fm_drive, &fm_v)) { kstrcpy(fm_msg, "Cannot read the FAT volume.", sizeof fm_msg); return; }
        fm_n = fat_readdir(&fm_v, fm_stack[fm_depth], fm_ents, MAX_DENT);
        fm_sort();
        if (fm_n >= MAX_DENT) kstrcpy(fm_msg, "Only the first 200 items are shown.", sizeof fm_msg);
    } else kstrcpy(fm_msg, "Unformatted drive. Use the Installer to format it.", sizeof fm_msg);
}
static void fm_pick_drive(int d) {
    fm_drive = d; fm_depth = 0; fm_stack[0] = 0; fm_msg[0] = 0;
    if (d == FM_RAM) kstrcpy(fm_path, "R:\\", sizeof fm_path);
    else ksnprintf(fm_path, sizeof fm_path, "%c:\\", 'C' + d);
    fm_refresh();
}
static void fm_enter(const struct dent *e) {
    int pl = slen(fm_path), nl = slen(e->name);
    if (fm_depth >= 15 || pl + nl + 2 >= (int)sizeof fm_path) { kstrcpy(fm_msg, "Folder is nested too deeply.", sizeof fm_msg); return; }
    fm_stack[++fm_depth] = e->cluster;
    memcpy(fm_path + pl, e->name, nl); fm_path[pl + nl] = '\\'; fm_path[pl + nl + 1] = 0;
    fm_msg[0] = 0;
    fm_refresh();
}
static void fm_up(void) {
    if (fm_depth <= 0) return;
    fm_depth--;
    int i = slen(fm_path) - 2;
    while (i >= 0 && fm_path[i] != '\\') i--;
    fm_path[i + 1] = 0;
    fm_msg[0] = 0;
    fm_refresh();
}
static void fm_open_sel(void) {
    if (fm_sel < 0 || fm_sel >= fm_n) { kstrcpy(fm_msg, "Select a file first.", sizeof fm_msg); return; }
    struct dent *e = &fm_ents[fm_sel];
    if (e->isdir) { fm_enter(e); return; }
    struct fref f;
    f.kind = fm_is_leacted() ? 1 : 2; f.drive = fm_drive; f.cluster = e->cluster; f.size = e->size;
    kstrcpy(f.name, e->name, sizeof f.name);
    fm_msg[0] = 0;
    openwith_show(&f);
}
static void fm_import(void) {
    if (fm_sel < 0 || fm_sel >= fm_n || fm_ents[fm_sel].isdir) { kstrcpy(fm_msg, "Select a file to import.", sizeof fm_msg); return; }
    if (fm_is_leacted()) { kstrcpy(fm_msg, "That file is already in LeactedFS.", sizeof fm_msg); return; }
    struct dent *e = &fm_ents[fm_sel];
    struct fref f = { 2, fm_drive, e->cluster, e->size, "" };
    u32 n = fref_load(&f, fm_tmp, fs_slot_limit);
    int i = fs_create_in(0, e->name);
    if (i < 0) { ksnprintf(fm_msg, sizeof fm_msg, "LeactedFS is full (%d files).", fs_max_files); return; }
    int r = fs_store(i, fm_tmp, n);
    char b[64]; ksnprintf(b, sizeof b, "%s%s %s", r < 0 ? "Disk error: " : "Imported ", fsdir[i].name, e->size > fs_slot_limit ? (fs_slot_limit > 4096 ? "(cut to 128 KB)" : "(cut to 4 KB)") : "");
    kstrcpy(fm_msg, b, sizeof fm_msg);
}
static void fm_delete(void) {
    if (fm_sel < 0 || fm_sel >= fm_n) { kstrcpy(fm_msg, "Select a file first.", sizeof fm_msg); return; }
    struct dent *e = &fm_ents[fm_sel];
    if (fm_drive >= 0 && drv[fm_drive].type == DT_FAT) {
        if (e->isdir) {
            struct dent child;
            int n = fat_readdir(&fm_v, e->cluster, &child, 1);
            if (n && fm_arm != e->cluster) {
                fm_arm = e->cluster;
                ksnprintf(fm_msg, sizeof fm_msg, "%s has files in it. Press Delete again.", e->name);
                return;
            }
        }
        fm_arm = 0xFFFF;
        int r = fat_remove_entry(&fm_v, fm_stack[fm_depth], e);
        kstrcpy(fm_msg, r ? "Deleted." : "Disk error while deleting.", sizeof fm_msg);
        fm_refresh();
        return;
    }
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Select a FAT or LeactedFS file.", sizeof fm_msg); return; }
    int sl = fm_slot(e), risky = fs_issys(sl) || (e->isdir && fs_has_children(sl));
    if (risky && fm_arm != (u32)sl) {
        fm_arm = (u32)sl;
        ksnprintf(fm_msg, sizeof fm_msg, fs_issys(sl) ? "%s is a SYSTEM file! Press Delete again to remove it." : "%s has files in it. Press Delete again.", e->name);
        return;
    }
    fm_arm = 0xFFFF;
    int r = e->isdir ? fs_delete_tree(sl) : fs_delete(sl);
    kstrcpy(fm_msg, r < 0 ? "Disk error while deleting." : "Deleted.", sizeof fm_msg);
    fm_refresh();
}
static void fm_new(void) {
    if (fm_drive >= 0 && drv[fm_drive].type == DT_FAT) {
        char nm[44]; int n;
        for (n = 1; n < 1000; n++) {
            ksnprintf(nm, sizeof nm, "NEW%d.TXT", n);
            if (!fat_find_entry(&fm_v, fm_stack[fm_depth], nm, NULL)) break;
        }
        if (n == 1000 || !fat_store_file(&fm_v, fm_stack[fm_depth], nm, NULL, 0)) { kstrcpy(fm_msg, "Could not create the file.", sizeof fm_msg); return; }
        fm_refresh(); ksnprintf(fm_msg, sizeof fm_msg, "Created %s.", nm); return;
    }
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Select a FAT or LeactedFS drive first.", sizeof fm_msg); return; }
    char nm[FS_NAME];
    int par = (int)fm_stack[fm_depth];
    for (int n = 1; n < 100; n++) { ksnprintf(nm, sizeof nm, "NEW%d.TXT", n); if (fs_find_in(par, nm) < 0) break; }
    int i = fs_create_in(par, nm);
    if (i < 0) { ksnprintf(fm_msg, sizeof fm_msg, "LeactedFS is full (%d files).", fs_max_files); return; }
    fs_store(i, "", 0);
    fm_refresh();
    note_open_in(par, nm);
}
static void fm_newdir(void) {
    if (fm_drive >= 0 && drv[fm_drive].type == DT_FAT) {
        char nm[44]; int n;
        for (n = 1; n < 1000; n++) {
            ksnprintf(nm, sizeof nm, n == 1 ? "New folder" : "New folder %d", n);
            if (!fat_find_entry(&fm_v, fm_stack[fm_depth], nm, NULL)) break;
        }
        if (n == 1000 || !fat_make_dir(&fm_v, fm_stack[fm_depth], nm, NULL)) { kstrcpy(fm_msg, "Could not create the folder.", sizeof fm_msg); return; }
        fm_refresh(); ksnprintf(fm_msg, sizeof fm_msg, "Created %s.", nm); return;
    }
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Select a FAT or LeactedFS drive first.", sizeof fm_msg); return; }
    char nm[FS_NAME];
    int par = (int)fm_stack[fm_depth];
    for (int n = 1; n < 100; n++) { ksnprintf(nm, sizeof nm, n == 1 ? "New folder" : "New folder %d", n); if (fs_find_in(par, nm) < 0) break; }
    int i = fs_mkdir(par, nm);
    if (i < 0) { ksnprintf(fm_msg, sizeof fm_msg, "LeactedFS is full (%d entries).", fs_max_files); return; }
    if (fs_on_disk && !fs_flush_dir()) kstrcpy(fm_msg, "Disk error.", sizeof fm_msg); else ksnprintf(fm_msg, sizeof fm_msg, "Created %s (rename with: mv).", nm);
    fm_refresh();
}
/* ------------------------------------------------------------------ */
/* Clipboard (copy / cut / paste), shortcuts and the Desktop folder    */
/* ------------------------------------------------------------------ */
/* USERS\<user>\<sub>, or a top-level folder when there is no user; -1 when it does not exist (and create is 0) */
static int user_sub(const char *sub, int create) {
    if (sys_user[0]) {
        int u = fs_find_dir(0, "USERS"); if (u >= 0) u = fs_find_dir(u + 1, sys_user);
        if (u >= 0) { int d = fs_find_dir(u + 1, sub); if (d < 0 && create) d = fs_mkdir(u + 1, sub); if (d >= 0) return d; }
    }
    int d = fs_find_dir(0, sub);
    if (d < 0 && create) d = fs_mkdir(0, sub);
    return d >= 0 ? d : -1;
}
/* a free name in a folder: NAME, then "NAME (2)", "NAME (3)" ... (extension kept); 0 ok, -1 none free */
static int fs_unique(int parent, const char *name, char *out) {
    char n[FS_NAME]; fs_norm(n, name);
    if (fs_find_in(parent, n) < 0) { kstrcpy(out, n, FS_NAME); return 0; }
    int dot = -1; for (int i = 1; n[i]; i++) if (n[i] == '.') dot = i;
    char base[FS_NAME], ext[FS_NAME];
    if (dot > 0) { memcpy(base, n, (size_t)dot); base[dot] = 0; kstrcpy(ext, n + dot, sizeof ext); } else { kstrcpy(base, n, sizeof base); ext[0] = 0; }
    for (int k = 2; k < 100; k++) {
        char suf[8]; ksnprintf(suf, sizeof suf, " (%d)", k);
        int room = FS_NAME - 1 - slen(suf) - slen(ext); if (room < 1) room = 1;
        char b2[FS_NAME]; kstrcpy(b2, base, room + 1);
        ksnprintf(out, FS_NAME, "%s%s%s", b2, suf, ext);
        if (fs_find_in(parent, out) < 0) return 0;
    }
    return -1;
}
static int fs_tree_count(int s) { int n = 1; if (fs_isdir(s)) for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_par(k) == s + 1) n += fs_tree_count(k); return n; }
static int fs_tree_has_sys(int s) {
    if (fsdir[s].used & (FSU_SYS | FSU_PHYS)) return 1;
    if (fs_isdir(s)) for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_par(k) == s + 1 && fs_tree_has_sys(k)) return 1;
    return 0;
}
static int fs_inside(int parent, int s) { for (int p = parent; p; p = fs_par(p - 1)) if (p - 1 == s) return 1; return 0; }
static int fs_copy_tree(int src, int parent, const char *name) {
    if (fs_isdir(src)) {
        int d = fs_mkdir(parent, name); if (d < 0) return -1;
        for (int k = 0; k < FS_MAX; k++) if (fsdir[k].used && fs_par(k) == src + 1) if (fs_copy_tree(k, d + 1, fsdir[k].name) < 0) return -1;
        return d;
    }
    int d = fs_create_in(parent, name); if (d < 0) return -1;
    memcpy(fsdata[d], fsdata[src], fsdir[src].size); fsdir[d].size = fsdir[src].size;
    return fs_flush_file(d) ? d : -1;
}
static struct { int kind, cut, slot; u32 parent; struct fref f; } clip; /* kind: 0 empty, 1 LeactedFS item, 2 file on a FAT drive */
static char clip_msg[72];
/* paste the clipboard into a LeactedFS folder (slot+1, 0 = top level); returns a message and the new slot (or -1) */
static const char *clip_paste(int parent, int *out) {
    *out = -1;
    char nm[FS_NAME];
    if (clip.kind == 0) return "Nothing to paste. Copy or cut something first.";
    if (clip.kind == 2) {
        if (clip.cut && clip.f.size > fs_slot_limit) return "Cannot cut a FAT file larger than LeactedFS can store.";
        u32 n = fref_load(&clip.f, fm_tmp, fs_slot_limit);
        if (fs_unique(parent, clip.f.name, nm) < 0) return "Too many copies of that name.";
        int i = fs_create_in(parent, nm);
        if (i < 0) { ksnprintf(clip_msg, sizeof clip_msg, "LeactedFS is full (%d files).", fs_max_files); return clip_msg; }
        int r = fs_store(i, fm_tmp, n); *out = i;
        if (r >= 0 && clip.cut) {
            struct fatvol v; struct dent src;
            if (!fat_mount(clip.f.drive, &v) || !fat_find_entry(&v, clip.parent, clip.f.name, &src) ||
                !fat_remove_entry(&v, clip.parent, &src)) return "Copied, but could not delete the original.";
            clip.kind = 0;
        }
        ksnprintf(clip_msg, sizeof clip_msg, "%s %s%s", r < 0 ? "Disk error:" : "Pasted", fsdir[i].name, clip.f.size > fs_slot_limit ? " (cut to 128 KB)" : "");
        return clip_msg;
    }
    int s = clip.slot;
    if (s < 0 || s >= FS_MAX || !fsdir[s].used) { clip.kind = 0; return "The copied item no longer exists."; }
    if (fs_tree_has_sys(s)) return "System files cannot be copied or moved.";
    if (fs_isdir(s) && fs_inside(parent, s)) return "A folder cannot go inside itself.";
    if (clip.cut) {
        if (fs_par(s) == parent) { clip.kind = 0; return "It is already in this folder."; }
        if (fs_unique(parent, fsdir[s].name, nm) < 0) return "Too many copies of that name.";
        int r = fs_move(s, parent, nm);
        if (r == -2) return "A folder cannot go inside itself.";
        if (r < 0) return "Disk error.";
        clip.kind = 0; *out = s;
        ksnprintf(clip_msg, sizeof clip_msg, "Moved %s", fsdir[s].name); return clip_msg;
    }
    int need = fs_tree_count(s), room = 0;
    for (int i = 0; i < fs_max_files; i++) if (!fsdir[i].used) room++;
    if (need > room) { ksnprintf(clip_msg, sizeof clip_msg, "Not enough room: %d slots needed, %d free.", need, room); return clip_msg; }
    if (fs_unique(parent, fsdir[s].name, nm) < 0) return "Too many copies of that name.";
    int d = fs_copy_tree(s, parent, nm);
    if (d < 0) return "Copy failed (disk error).";
    if (fs_on_disk && !fs_flush_dir()) return "Disk error.";
    *out = d;
    ksnprintf(clip_msg, sizeof clip_msg, "Pasted %s", fsdir[d].name); return clip_msg;
}
/* --- shortcuts: a .LNK file holding "LNK1\napp:NAME\n" or "LNK1\npath:A\B\C\n" --- */
static int fs_path_of(int s, char *out, int max) {
    int idx[16], n = 0, p = s + 1;
    for (; p && n < 16; p = fs_par(p - 1)) idx[n++] = p - 1;
    if (p) return 0;
    int o = 0;
    for (int i = n - 1; i >= 0; i--) {
        int l = slen(fsdir[idx[i]].name);
        if (o + l + 2 > max) return 0;
        memcpy(out + o, fsdir[idx[i]].name, (size_t)l); o += l; if (i) out[o++] = '\\';
    }
    out[o] = 0; return 1;
}
static int fs_resolve_path(const char *path) {
    int par = 0, found = -1; char comp[FS_NAME + 8];
    while (*path) {
        int n = 0;
        while (*path && *path != '\\' && *path != '/') { if (n < FS_NAME + 6) comp[n++] = *path; path++; }
        comp[n] = 0; while (*path == '\\' || *path == '/') path++;
        if (!n) continue;
        int k = fs_find_in(par, comp);
        if (k < 0) return -1;
        found = k; par = k + 1;
        if (*path && !fs_isdir(k)) return -1;
    }
    return found;
}
static int k_ieq(const char *a, const char *b) { while (*a && klower(*a) == klower(*b)) { a++; b++; } return !*a && !*b; }

static const char *icon_label[12];
static int app_by_name(const char *s) {
    for (int a = 0; a < N_APPS && a < 15; a++) if (k_ieq(s, app_names[a])) return a;
    for (int i = 0; i < 11; i++) if (k_ieq(s, icon_label[i])) return i;
    return -1;
}
static int lnk_read(int s, char *t, int max) {
    if (fs_isdir(s) || fsdir[s].size < 6 || memcmp(fsdata[s], "LNK1\n", 5)) return 0;
    int o = 0;
    for (u32 i = 5; i < fsdir[s].size && fsdata[s][i] != '\n' && o < max - 1; i++) t[o++] = (char)fsdata[s][i];
    t[o] = 0; return o > 0;
}
/* what a shortcut points to: 1 = an app (ref = app id), 2 = a file or folder (ref = slot), 0 = broken */
static int lnk_info(int s, int *ref) {
    char t[160];
    if (!lnk_read(s, t, sizeof t)) return 0;
    if (!memcmp(t, "app:", 4)) { int a = app_by_name(t + 4); if (a >= 0) { *ref = a; return 1; } return 0; }
    if (!memcmp(t, "path:", 5)) { int k = fs_resolve_path(t + 5); if (k >= 0) { *ref = k; return 2; } }
    return 0;
}
static int is_lnk(int s) { return !fs_isdir(s) && ext_is(fsdir[s].name, "lnk"); }
/* make a shortcut on the Desktop; 0 ok */
static int lnk_create(const char *label, const char *kind, const char *target, char *msg, int mmax) {
    int d = user_sub("Desktop", 1);
    if (d < 0) { ksnprintf(msg, mmax, "Could not find or make the Desktop folder."); return -1; }
    char base[24], want[FS_NAME], nm[FS_NAME], body[200];
    kstrcpy(base, label, 20); ksnprintf(want, sizeof want, "%s.LNK", base);
    if (fs_unique(d + 1, want, nm) < 0) { ksnprintf(msg, mmax, "Too many shortcuts with that name."); return -1; }
    int n = ksnprintf(body, sizeof body, "LNK1\n%s:%s\n", kind, target);
    int i = fs_create_in(d + 1, nm);
    if (i < 0) { ksnprintf(msg, mmax, "LeactedFS is full (%d files).", fs_max_files); return -1; }
    int r = fs_store(i, body, (u32)n);
    if (r < 0) { ksnprintf(msg, mmax, "Disk error."); return -1; }
    ksnprintf(msg, mmax, "Shortcut %s is on the Desktop.", fsdir[i].name);
    return 0;
}
static int lnk_create_item(int s, char *msg, int mmax) {
    char p[150];
    if (!fs_path_of(s, p, sizeof p)) { ksnprintf(msg, mmax, "That path is too long for a shortcut."); return -1; }
    return lnk_create(fsdir[s].name, "path", p, msg, mmax);
}
/* open the File Manager inside a LeactedFS folder */
static void fm_goto(int dir) {
    open_app(A_FILES); raise_app(A_FILES);
    int d = fs_on_disk ? fs_drive : FM_RAM;
    int chain[16], n = 0;
    for (int p = dir + 1; p && n < 15; p = fs_par(p - 1)) chain[n++] = p - 1;
    fm_pick_drive(d);
    for (int i = n - 1; i >= 0; i--) {
        struct dent e; memset(&e, 0, sizeof e);
        kstrcpy(e.name, fsdir[chain[i]].name, sizeof e.name); e.isdir = 1; e.cluster = (u32)chain[i] + 1;
        fm_enter(&e);
    }
}
static void cmd_shortcut(char **av, int ac) {
    if (ac < 2) { tputs("Usage: shortcut FILE_OR_FOLDER [NAME]   or   shortcut app:NAME [NAME]\nMakes an icon on the Desktop (the USERS\\you\\Desktop folder).\n"); return; }
    char m[80];
    if (!memcmp(av[1], "app:", 4)) {
        int a = app_by_name(av[1] + 4);
        if (a < 0) { tprintf("No app called %s.\n", av[1] + 4); return; }
        lnk_create(ac > 2 ? av[2] : app_names[a], "app", app_names[a], m, sizeof m); tprintf("%s\n", m); return;
    }
    char last[FS_NAME]; int par; const char *err = fs_walk(av[1], &par, last);
    if (err) { tprintf("%s\n", err); return; }
    int s = last[0] ? fs_find_in(par, last) : par - 1;
    if (s < 0) { tprintf("Not found: %s\n", av[1]); return; }
    if (ac > 2) {
        char p[150];
        if (!fs_path_of(s, p, sizeof p)) { tputs("That path is too long for a shortcut.\n"); return; }
        lnk_create(av[2], "path", p, m, sizeof m);
    } else lnk_create_item(s, m, sizeof m);
    tprintf("%s\n", m);
}
static void fm_clip(int cut) {
    if (fm_sel < 0 || fm_sel >= fm_n) { kstrcpy(fm_msg, "Select a file first.", sizeof fm_msg); return; }
    struct dent *e = &fm_ents[fm_sel];
    if (fm_is_leacted()) {
        int s = fm_slot(e);
        if (fs_tree_has_sys(s)) { kstrcpy(fm_msg, "System files cannot be copied or moved.", sizeof fm_msg); return; }
        clip.kind = 1; clip.cut = cut; clip.slot = s;
    } else {
        if (e->isdir) { kstrcpy(fm_msg, "Folders on FAT drives cannot be copied yet.", sizeof fm_msg); return; }
        clip.kind = 2; clip.cut = 0; clip.f.kind = 2; clip.f.drive = fm_drive; clip.f.cluster = e->cluster; clip.f.size = e->size;
        kstrcpy(clip.f.name, e->name, sizeof clip.f.name);
        clip.cut = cut; clip.parent = fm_stack[fm_depth];
    }
    ksnprintf(fm_msg, sizeof fm_msg, "%s %s - now Paste it in a folder.", cut ? "Cut" : "Copied", e->name);
}
static void fm_paste(void) {
    if (fm_drive >= 0 && drv[fm_drive].type == DT_FAT) {
        if (clip.kind == 0) { kstrcpy(fm_msg, "Nothing to paste. Copy or cut a file first.", sizeof fm_msg); return; }
        struct dent src; int r = 0;
        if (clip.kind == 2) {
            struct fatvol sv;
            if (!fat_mount(clip.f.drive, &sv) || !fat_find_entry(&sv, clip.parent, clip.f.name, &src)) {
                kstrcpy(fm_msg, "The copied FAT file no longer exists.", sizeof fm_msg); clip.kind = 0; return;
            }
            struct dent same;
            if (clip.f.drive == fm_drive && clip.parent == fm_stack[fm_depth] &&
                fat_find_entry(&fm_v, fm_stack[fm_depth], src.name, &same) && same.cluster == src.cluster) {
                kstrcpy(fm_msg, "That file is already in this folder.", sizeof fm_msg); return;
            }
            r = fat_copy_file(&sv, &src, &fm_v, fm_stack[fm_depth], src.name);
            if (r && clip.cut) {
                if (!fat_remove_entry(&sv, clip.parent, &src)) {
                    clip.kind = 0;
                    kstrcpy(fm_msg, "File copied; original could not be removed.", sizeof fm_msg);
                    fm_refresh();
                    return;
                }
                clip.kind = 0;
            }
        } else {
            int s = clip.slot;
            if (s < 0 || s >= FS_MAX || !fsdir[s].used || fs_isdir(s)) { kstrcpy(fm_msg, "Only files can be copied to FAT drives.", sizeof fm_msg); return; }
            r = fat_store_file(&fm_v, fm_stack[fm_depth], fsdir[s].name, fsdata[s], fsdir[s].size);
            if (r && clip.cut) {
                if (fs_delete(s) < 0) {
                    clip.kind = 0;
                    kstrcpy(fm_msg, "File copied; original could not be removed.", sizeof fm_msg);
                    fm_refresh();
                    return;
                }
                clip.kind = 0;
            }
        }
        kstrcpy(fm_msg, r ? "Pasted file to FAT drive." : "Could not paste the file.", sizeof fm_msg);
        fm_refresh();
        return;
    }
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Open a FAT or LeactedFS folder to paste.", sizeof fm_msg); return; }
    int ns; const char *m = clip_paste((int)fm_stack[fm_depth], &ns);
    kstrcpy(fm_msg, m, sizeof fm_msg);
    fm_refresh();
    if (ns >= 0) for (int k = 0; k < fm_n; k++) if (fm_slot(&fm_ents[k]) == ns) { fm_sel = k; fm_show_sel(); break; }
}
static void fm_shortcut(void) {
    if (fm_sel < 0 || fm_sel >= fm_n) { kstrcpy(fm_msg, "Select a file first.", sizeof fm_msg); return; }
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Shortcuts can only point to LeactedFS items.", sizeof fm_msg); return; }
    lnk_create_item(fm_slot(&fm_ents[fm_sel]), fm_msg, sizeof fm_msg);
}
static int fm_rows_list(int *out) {
    int n = 0;
    for (int d = 0; d < N_DRIVES; d++) if (drv[d].present) out[n++] = d;
    if (!fs_on_disk) out[n++] = FM_RAM;
    return n;
}
static void fm_show_sel(void) {
    if (fm_sel < fm_scroll) fm_scroll = fm_sel;
    if (fm_sel >= fm_scroll + FM_ROWS) fm_scroll = fm_sel - FM_ROWS + 1;
    if (fm_scroll < 0) fm_scroll = 0;
}
#define FM_NB 10
static const char *fm_bl[FM_NB] = { "Open", "Import", "Delete", "New", "Folder", "Refresh", "Copy", "Cut", "Paste", "Shortcut" };
static const int fm_bw[FM_NB] = { 44, 56, 52, 36, 52, 60, 40, 34, 46, 70 };
static void files_draw(int x, int y, int w, int h) {
    button(x + 6, y + 4, 44, 22, "Up", 0);
    rect(x + 56, y + 4, w - 62, 22, C_LIGHT); frame(x + 56, y + 4, w - 62, 22, C_DARK);
    draw_str(x + 62, y + 11, fm_path[0] ? fm_path : "No drive selected", C_TEXT);
    /* drives */
    rect(x + 6, y + 32, 92, h - 66, C_LIGHT); frame(x + 6, y + 32, 92, h - 66, C_DARK);
    int rows[5], nr = fm_rows_list(rows);
    for (int i = 0; i < nr; i++) {
        int ry = y + 34 + i * 36, d = rows[i], sel = d == fm_drive;
        if (sel) rect(x + 7, ry, 90, 34, RGB(49, 106, 197));
        u32 fg = sel ? C_LIGHT : C_TEXT;
        rect(x + 12, ry + 6, 20, 14, RGB(150, 150, 160)); rect(x + 14, ry + 16, 4, 2, RGB(60, 230, 60));
        char t[16], tn[16];
        if (d == FM_RAM) { kstrcpy(tn, "RAM files", sizeof tn); draw_str(x + 38, ry + 9, "R:", fg); }
        else {
            dtype_str(d, tn, sizeof tn);
            if (drv[d].type == DT_EMPTY) kstrcpy(tn, "Empty", sizeof tn);
            ksnprintf(t, sizeof t, "%c:", 'C' + d); draw_str(x + 38, ry + 9, t, fg);
        }
        draw_str(x + 12, ry + 23, tn, sel ? RGB(220, 230, 250) : C_DARK);
    }
    /* file list */
    int x0 = x + 104, w0 = w - 110;
    rect(x0, y + 32, w0, h - 66, C_LIGHT); frame(x0, y + 32, w0, h - 66, C_DARK);
    rect(x0 + 1, y + 33, w0 - 2, 12, C_DARK);
    draw_str(x0 + 6, y + 35, "Name", C_LIGHT); draw_str(x0 + w0 - 108, y + 35, "Size", C_LIGHT);
    for (int i = 0; i < FM_ROWS; i++) {
        int k = fm_scroll + i;
        if (k >= fm_n) break;
        const struct dent *e = &fm_ents[k];
        int ry = y + 47 + i * 11, sel = k == fm_sel;
        if (sel) rect(x0 + 1, ry - 1, w0 - 15, 11, RGB(49, 106, 197));
        u32 fg = sel ? C_LIGHT : C_TEXT;
        if (e->isdir) { rect(x0 + 4, ry + 1, 8, 6, RGB(240, 200, 70)); rect(x0 + 4, ry, 4, 2, RGB(240, 200, 70)); }
        else { rect(x0 + 5, ry, 6, 8, C_LIGHT); frame(x0 + 5, ry, 6, 8, sel ? C_LIGHT : C_DARK); }
        char nm[36]; kstrcpy(nm, e->name, sizeof nm);
        if (fm_is_leacted() && fs_issys(fm_slot(e))) { if (!sel) fg = RGB(170, 30, 30); draw_str(x0 + w0 - 150, ry, "system", sel ? C_LIGHT : RGB(170, 30, 30)); }
        draw_str(x0 + 16, ry, nm, fg);
        char sz[16];
        if (e->isdir) kstrcpy(sz, "<DIR>", sizeof sz);
        else if (e->size >= 1048576) ksnprintf(sz, sizeof sz, "%u MB", e->size / 1048576);
        else if (e->size >= 1024) ksnprintf(sz, sizeof sz, "%u KB", e->size / 1024);
        else ksnprintf(sz, sizeof sz, "%u B", e->size);
        draw_str(x0 + w0 - 108, ry, sz, fg);
    }
    if (fm_n > FM_ROWS) {                                    /* scroll bar */
        int sx = x0 + w0 - 13, top = y + 46, bot = y + 47 + FM_ROWS * 11 - 12;
        button(sx, top, 12, 12, "^", 0); button(sx, bot, 12, 12, "v", 0);
        int tr0 = top + 13, tr1 = bot - 1, th_ = (tr1 - tr0) * FM_ROWS / fm_n; if (th_ < 8) th_ = 8;
        int pos = (tr1 - tr0 - th_) * fm_scroll / (fm_n - FM_ROWS);
        rect(sx, tr0, 12, tr1 - tr0, RGB(220, 218, 205)); bevel(sx, tr0 + pos, 12, th_, 0);
    }
    if (fm_msg[0]) draw_str(x + 8, y + h - 31, fm_msg, RGB(150, 40, 0));
    else drawf(x + 8, y + h - 31, C_DARK, "%d item(s)  -  %s", fm_n, fm_drive == FM_RAM ? "RAM (not saved)" : fm_drive >= 0 ? "double-click to open" : "pick a drive");
    for (int i = 0, bx = 6; i < FM_NB; bx += fm_bw[i] + 4, i++) button(x + bx, y + h - 22, fm_bw[i], 20, fm_bl[i], 0);
}
static void files_click(int rx, int ry) {
    int w = CW(A_FILES), h = CH(A_FILES);
    if (inrect(rx, ry, 6, 4, 44, 22)) { fm_up(); return; }
    int rows[5], nr = fm_rows_list(rows);
    for (int i = 0; i < nr; i++) if (inrect(rx, ry, 7, 34 + i * 36, 90, 34)) { fm_pick_drive(rows[i]); return; }
    int x0 = 104, w0 = w - 110;
    if (fm_n > FM_ROWS) {
        int sx = x0 + w0 - 13, top = 46, bot = 47 + FM_ROWS * 11 - 12;
        if (inrect(rx, ry, sx, top, 12, 12)) { fm_scroll = fm_scroll > 3 ? fm_scroll - 3 : 0; return; }
        if (inrect(rx, ry, sx, bot, 12, 12)) { fm_scroll += 3; if (fm_scroll > fm_n - FM_ROWS) fm_scroll = fm_n - FM_ROWS; return; }
    }
    for (int i = 0; i < FM_ROWS; i++) {
        int k = fm_scroll + i;
        if (k >= fm_n) break;
        if (inrect(rx, ry, x0 + 1, 47 + i * 11 - 1, w0 - 15, 11)) {
            int dbl = fm_lrow == k && ticks - fm_ltick < 60;
            fm_sel = k; fm_lrow = k; fm_ltick = ticks; fm_msg[0] = 0;
            if (dbl) fm_open_sel();
            return;
        }
    }
    for (int i = 0, bx = 6; i < FM_NB; bx += fm_bw[i] + 4, i++) if (inrect(rx, ry, bx, h - 22, fm_bw[i], 20)) {
        switch (i) {
        case 0: fm_open_sel(); break;
        case 1: fm_import(); break;
        case 2: fm_delete(); break;
        case 3: fm_new(); break;
        case 4: fm_newdir(); break;
        case 5: fm_msg[0] = 0; fm_refresh(); break;
        case 6: fm_clip(0); break;
        case 7: fm_clip(1); break;
        case 8: fm_paste(); break;
        default: fm_shortcut(); break;
        }
        return;
    }
}
static void files_key(int k) {
    if (k == K_UP) { if (fm_sel > 0) fm_sel--; else if (fm_sel < 0 && fm_n) fm_sel = 0; fm_show_sel(); }
    else if (k == K_DOWN) { if (fm_sel < fm_n - 1) fm_sel++; fm_show_sel(); }
    else if (k == K_PGUP) { fm_sel = fm_sel > FM_ROWS ? fm_sel - FM_ROWS : (fm_n ? 0 : -1); fm_show_sel(); }
    else if (k == K_PGDN) { fm_sel += FM_ROWS; if (fm_sel >= fm_n) fm_sel = fm_n - 1; fm_show_sel(); }
    else if (k == K_HOME) { fm_sel = fm_n ? 0 : -1; fm_show_sel(); }
    else if (k == K_END) { fm_sel = fm_n - 1; fm_show_sel(); }
    else if (k == '\n') fm_open_sel();
    else if (k == '\b') fm_up();
    else if (k == K_DEL) fm_delete();
    else if (k == 3) fm_clip(0);            /* ctrl+C */
    else if (k == 24) fm_clip(1);           /* ctrl+X */
    else if (k == 22) fm_paste();           /* ctrl+V */
}

/* ------------------------------------------------------------------ */
/* About / Installer                                                   */
/* ------------------------------------------------------------------ */
static int inst_state;      /* IS_IDLE, IS_CONFIRM, IS_OK, IS_FAIL, IS_RUN */
static void about_draw(int x, int y, int w, int h) {
    blit_argb(x + (w - logo96_W) / 2, y + 4, logo96_W, logo96_H, logo96);
    draw_str_c(x + w / 2, y + 106, OS_VERSION " \"" OS_CODENAME "\"", RGB(0, 70, 190));
    draw_str_c(x + w / 2, y + 118, "From-scratch hobby OS", C_DARK);
    rect(x + 10, y + 132, w - 20, 1, C_DARK);
    u32 s = ticks / 100;
    drawf(x + 14, y + 142, C_TEXT, "Display : %dx%d, 32-bit color", W, H);
    if (mem_kb) drawf(x + 14, y + 156, C_TEXT, "Memory  : %u MB", mem_kb / 1024);
    else drawf(x + 14, y + 156, C_TEXT, "Memory  : unknown");
    if (n_drives()) drawf(x + 14, y + 170, C_TEXT, "Disk    : %d drive(s)", n_drives());
    else drawf(x + 14, y + 170, C_TEXT, "Disk    : none detected");
    drawf(x + 14, y + 184, C_TEXT, "FS      : %s", fs_on_disk ? (fs_ver == 1 ? "LeactedFS v1 (small)" : "LeactedFS v2") : "none");
    drawf(x + 14, y + 198, C_TEXT, "Uptime  : %02u:%02u:%02u", (s / 3600) % 100, (s / 60) % 60, s % 60);
    drawf(x + 14, y + 212, C_TEXT, "Mode    : %s", is_root ? "super (root)" : "normal");
    if (sys_user[0]) drawf(x + 14, y + 226, C_TEXT, "User    : %s on %s", sys_user, sys_comp);
    button(x + w - 74, y + h - 30, 62, 22, "OK", 0);
}
static void about_click(int rx, int ry) {
    if (inrect(rx, ry, CW(A_ABOUT) - 74, CH(A_ABOUT) - 30, 62, 22)) close_app(A_ABOUT);
}
static int inst_sel = -1;
static void install_pick_default(void) {
    inst_sel = -1;
    for (int d = 0; d < N_DRIVES; d++) if (drv[d].present && drv[d].type == DT_EMPTY) { inst_sel = d; return; }
    for (int d = 0; d < N_DRIVES; d++) if (drv[d].present && drv[d].type == DT_LEACTED) { inst_sel = d; return; }
    for (int d = 0; d < N_DRIVES; d++) if (drv[d].present) { inst_sel = d; return; }
}
/* The install runs one small piece per frame (inst_tick) so the window can show progress. */
enum { IS_IDLE, IS_CONFIRM, IS_OK, IS_FAIL, IS_RUN };
enum { ST_PREP, ST_LOADER, ST_SYSTEM, ST_FILES, ST_VERIFY, ST_DONE };
static const char *const inst_steps[5] = { "Preparing the disk", "Writing the boot loader", "Copying the system", "Copying your files", "Checking the installed system" };
static int inst_step, inst_pos, inst_drive;
static const char *inst_err = "";
static u8 inst_tmp[64 * 512];
static u32 inst_ksecs(void) { return (sys_n + 511) / 512; }
static void inst_fail(const char *why) {
    inst_err = why; inst_state = IS_FAIL;
    if (inst_step >= ST_LOADER) { fs_on_disk = 0; fs_drive = -1; }
}
static int inst_progress(void) {                                   /* 0..100 */
    u32 ks = inst_ksecs(), kc = (ks + 63) / 64 + 1; int nf = fs_count();
    u32 total = 2 + kc + (u32)nf + 1 + kc, done = 0;
    if (inst_step > ST_PREP) done += 1;
    if (inst_step > ST_LOADER) done += 1;
    if (inst_step == ST_SYSTEM) done += (u32)inst_pos; else if (inst_step > ST_SYSTEM) done += kc;
    if (inst_step == ST_FILES) done += (u32)inst_pos; else if (inst_step > ST_FILES) done += (u32)nf;
    if (inst_step > ST_FILES) done += 1;
    if (inst_step == ST_VERIFY) done += (u32)inst_pos; else if (inst_step > ST_VERIFY) done += kc;
    return total ? (int)(done * 100 / total) : 100;
}
static void inst_tick(void) {
    if (inst_state != IS_RUN) return;
    int d = inst_drive;
    u8 sec[512];
    switch (inst_step) {
    case ST_PREP:
        fat_cache_drive = -1;
        sys_boot_sector(sec, drv[d].sectors);
        if (!sys_ok) { sec[0] = 0; memset(sec, 0, 446); }
        if (!ata_write(d, 0, 1, sec)) { inst_fail("Cannot write the boot sector."); return; }
        if (!fs_write_super(d, drv[d].sectors)) { inst_fail("Cannot write the file system."); return; }
        fs_on_disk = 1; fs_drive = d; fs_ver = 2; fs_max_files = FS_MAX; fs_slot_limit = FS_SLOT;
        sys_make(sys_ok, 1);                                       /* SYSTEM folder; KERNEL.SYS / LOADER.SYS are the boot area itself */
        fs_set_sysflag(d);
        inst_step = ST_LOADER; inst_pos = 0; return;
    case ST_LOADER:
        if (sys_ok) {
            static u8 s2[4096]; sys_stage2(s2);
            if (!ata_write(d, S2_LBA, 8, s2)) { inst_fail("Cannot write the boot loader."); return; }
        }
        inst_step = ST_SYSTEM; inst_pos = 0; return;
    case ST_SYSTEM: {
        u32 ks = inst_ksecs(), first = (u32)inst_pos * 64;
        if (!sys_ok || first >= ks) { inst_step = ST_FILES; inst_pos = 0; return; }
        u32 n = ks - first > 64 ? 64 : ks - first;
        if (!ata_write(d, SYS_LBA + first, (int)n, sys_img + first * 512)) { inst_fail("Cannot write the system."); return; }
        inst_pos++; return;
    }
    case ST_FILES:
        while (inst_pos < FS_MAX && (!fsdir[inst_pos].used || (fsdir[inst_pos].used & (FSU_DIR | FSU_PHYS)))) inst_pos++;
        if (inst_pos < FS_MAX) {
            if (!fs_flush_file(inst_pos)) { inst_fail("Cannot copy your files."); return; }
            inst_pos++; return;
        }
        if (!fs_flush_dir()) { inst_fail("Cannot write the directory."); return; }
        inst_step = ST_VERIFY; inst_pos = 0; return;
    case ST_VERIFY: {
        u32 ks = inst_ksecs(), first = (u32)inst_pos * 64;
        if (!sys_ok) { inst_step = ST_DONE; return; }
        if (inst_pos == 0) {                                       /* boot sector and loader first */
            u8 want[512], s2[4096];
            sys_boot_sector(want, drv[d].sectors);
            if (!ata_read(d, 0, 1, sec) || memcmp(sec, want, 512)) { inst_fail("Boot sector check failed."); return; }
            sys_stage2(s2);
            for (int i = 0; i < 8; i++) if (!ata_read(d, S2_LBA + (u32)i, 1, sec) || memcmp(sec, s2 + i * 512, 512)) { inst_fail("Boot loader check failed."); return; }
        }
        if (first >= ks) { inst_step = ST_DONE; return; }
        u32 n = ks - first > 64 ? 64 : ks - first;
        if (!ata_read(d, SYS_LBA + first, (int)n, inst_tmp) || memcmp(inst_tmp, sys_img + first * 512, n * 512)) { inst_fail("System check failed."); return; }
        inst_pos++; return;
    }
    default:
        drive_probe(d);
        inst_state = IS_OK;
        if (wins[A_FILES].open) fm_pick_drive(fs_drive);
        return;
    }
}
static void install_draw(int x, int y, int w, int h) {
    (void)h;
    draw_str(x + 12, y + 12, "Install LeactedOS on a drive", C_TEXT);
    rect(x + 10, y + 30, w - 20, 1, C_DARK);
    if (inst_state == IS_RUN || inst_state == IS_OK || (inst_state == IS_FAIL && inst_step > ST_PREP)) {
        drawf(x + 12, y + 40, C_TEXT, "Installing on %c:", 'C' + inst_drive);
        for (int i = 0; i < 5; i++) {
            int yy = y + 60 + i * 18;
            int done = inst_state == IS_OK || i < inst_step, cur = inst_state == IS_RUN && i == inst_step, bad = inst_state == IS_FAIL && i == inst_step;
            if (done) draw_str(x + 14, yy, "OK", RGB(0, 130, 0));
            else if (cur) draw_str(x + 14, yy, ">>", RGB(49, 106, 197));
            else if (bad) draw_str(x + 14, yy, "!!", RGB(200, 0, 0));
            draw_str(x + 40, yy, inst_steps[i], done || cur ? C_TEXT : bad ? RGB(200, 0, 0) : C_DARK);
        }
        int pct = inst_state == IS_OK ? 100 : inst_progress();
        rect(x + 14, y + 158, w - 28, 14, C_LIGHT); frame(x + 13, y + 157, w - 26, 16, C_DARK);
        rect(x + 15, y + 160, (w - 32) * pct / 100, 10, RGB(49, 106, 197));
        drawf(x + w / 2 - 12, y + 160, pct > 50 ? C_LIGHT : C_TEXT, "%d%%", pct);
        if (inst_state == IS_OK) {
            draw_str_c(x + w / 2, y + 182, "Install successful!", RGB(0, 130, 0));
            draw_str_c(x + w / 2, y + 196, sys_ok ? (boot_from_cd ? "Remove the CD and restart to boot from the disk." : "Restart without the -kernel option to boot it.") : "Files copied (data disk only).", C_DARK);
            button(x + w / 2 - 74, y + 212, 148, 24, "Restart now", 0);
        } else if (inst_state == IS_FAIL) draw_str_c(x + w / 2, y + 182, inst_err, RGB(200, 0, 0));
        return;
    }
    if (!n_drives()) {
        draw_str(x + 12, y + 44, "No disk detected!", RGB(180, 0, 0));
        draw_str(x + 12, y + 62, "Attach a drive when starting QEMU:", C_TEXT);
        draw_str(x + 12, y + 76, "-drive file=disk.img,format=raw,if=ide", C_DARK);
        draw_str(x + 12, y + 92, "Create one with:", C_TEXT);
        draw_str(x + 12, y + 106, "qemu-img create -f raw disk.img 64M", C_DARK);
        return;
    }
    if (inst_sel < 0 || !drv[inst_sel].present) install_pick_default();
    draw_str(x + 12, y + 38, "Select the target drive:", C_TEXT);
    for (int d = 0, row = 0; d < N_DRIVES; d++) {
        if (!drv[d].present) continue;
        int ry = y + 52 + row * 18; row++;
        int sel = d == inst_sel;
        if (sel) rect(x + 8, ry - 2, w - 16, 16, RGB(255, 255, 255));
        fill_circle_aa(x + 18, ry + 5, 5, C_DARK); fill_circle_aa(x + 18, ry + 5, 4, C_LIGHT);
        if (sel) fill_circle_aa(x + 18, ry + 5, 2, RGB(49, 106, 197));
        char m[14], t[16]; kstrcpy(m, drv[d].model, sizeof m); dtype_str(d, t, sizeof t);
        drawf(x + 30, ry + 1, C_TEXT, "%c: %s", 'C' + d, m);
        drawf(x + 216, ry + 1, C_DARK, "%u MB", drv[d].sectors / 2048);
        draw_str(x + 276, ry + 1, t, drv[d].type == DT_FAT ? RGB(170, 0, 0) : C_DARK);
    }
    int ty = inst_sel >= 0 ? drv[inst_sel].type : DT_NONE;
    if (ty == DT_FAT) draw_str(x + 12, y + 130, "This drive has FAT files: they will be ERASED!", RGB(190, 0, 0));
    else if (ty == DT_LEACTED) draw_str(x + 12, y + 130, "Already LeactedFS (it will be reset)", RGB(160, 100, 0));
    else draw_str(x + 12, y + 130, "Drive is empty / unformatted", C_TEXT);
    if (inst_sel >= 0 && drv[inst_sel].sectors < FS2_MIN_SECTORS) draw_str(x + 12, y + 144, "Too small: needs about 9 MB or more.", RGB(190, 0, 0));
    else if (sys_ok) drawf(x + 12, y + 144, C_TEXT, "Writes boot loader, system (%u KB), your files.", (sys_n + 1023) / 1024);
    else draw_str(x + 12, y + 144, "Files in RAM are copied to the drive.", C_TEXT);
    button(x + w / 2 - 74, y + 164, 148, 26, inst_state == IS_CONFIRM ? "Click again to erase" : "Install Now", 0);
    if (inst_state == IS_FAIL) draw_str_c(x + w / 2, y + 202, inst_err[0] ? inst_err : "Install FAILED", RGB(200, 0, 0));
    if (boot_from_disk) draw_str_c(x + w / 2, y + 220, boot_from_cd ? "(running from the install CD)" : "(running from an installed disk)", C_DARK);
}
static void fm_pick_drive(int d);
/* install without the window: used by tests and scripts */
__attribute__((unused)) static int fs_install(int d) {
    if (d < 0 || d >= N_DRIVES || !drv[d].present || drv[d].sectors < FS2_MIN_SECTORS) return 0;
    inst_drive = d; inst_step = ST_PREP; inst_pos = 0; inst_err = ""; inst_state = IS_RUN;
    for (int g = 0; g < 200000 && inst_state == IS_RUN; g++) inst_tick();
    return inst_state == IS_OK;
}
static void install_click(int rx, int ry) {
    int w = CW(A_INSTALL);
    if (inst_state == IS_RUN) return;
    if (inst_state == IS_OK) { if (inrect(rx, ry, w / 2 - 74, 212, 148, 24)) reboot_now(); return; }
    if (inst_state == IS_FAIL && inst_step > ST_PREP) { inst_state = IS_IDLE; return; }
    if (!n_drives()) return;
    for (int d = 0, row = 0; d < N_DRIVES; d++) {
        if (!drv[d].present) continue;
        if (inrect(rx, ry, 8, 50 + row * 18, w - 16, 16)) { inst_sel = d; inst_state = IS_IDLE; return; }
        row++;
    }
    if (inrect(rx, ry, w / 2 - 74, 164, 148, 26)) {
        if (inst_sel < 0 || drv[inst_sel].sectors < FS2_MIN_SECTORS) { inst_err = "Drive too small."; inst_state = IS_FAIL; return; }
        if (inst_state != IS_CONFIRM) { inst_state = IS_CONFIRM; return; }
        inst_drive = inst_sel; inst_step = ST_PREP; inst_pos = 0; inst_err = ""; inst_state = IS_RUN;
    }
}

/* ------------------------------------------------------------------ */
/* Settings                                                            */
/* ------------------------------------------------------------------ */
static char set_msg[40];

static void settings_save(void) {
    char b[112];
    int n = ksnprintf(b, sizeof b, "theme=%d\nicons=%d\nterm=%d\nvol=%d\nmute=%d\nchime=%d\nscreen=%d\n", th_id, show_icons, term_color_idx, au_vol, au_mute, au_chime, scr_mode);
    int sd = sys_dir();
    int i = fs_create_in(sd, "SETTINGS.CFG");
    if (i < 0) { kstrcpy(set_msg, "Not saved (disk full)", sizeof set_msg); return; }
    if (sd) fsdir[i].used |= FSU_SYS;
    int r = fs_store(i, b, n);
    kstrcpy(set_msg, r == 0 ? "Saved to disk." : r == 1 ? "Applied (RAM only)." : "Disk error!", sizeof set_msg);
}
static void settings_load(void) {
    int i = fs_find_in(sys_dir(), "SETTINGS.CFG");
    if (i < 0) i = fs_find("SETTINGS.CFG");
    if (i < 0) return;
    char b[113]; u32 n = fsdir[i].size > 112 ? 112 : fsdir[i].size;
    memcpy(b, fsdata[i], n); b[n] = 0;
    for (char *p = b; *p;) {
        if (!memcmp(p, "vol=", 4)) { int v = 0; for (const char *q = p + 4; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0'); if (v <= 100) au_vol = v; }
        else if (!memcmp(p, "mute=", 5) && (p[5] == '0' || p[5] == '1')) au_mute = p[5] - '0';
        else if (!memcmp(p, "chime=", 6) && (p[6] == '0' || p[6] == '1')) au_chime = p[6] - '0';
        else if (!memcmp(p, "screen=", 7) && p[7] >= '0' && p[7] < '0' + N_MODES) scr_mode = p[7] - '0';
        char v = (p[0] && p[1] && p[2] && p[3] && p[4] && p[5]) ? p[6] : 0;
        if (!memcmp(p, "theme=", 6) && v >= '0' && v < '0' + N_THEMES) th_id = v - '0';
        else if (!memcmp(p, "icons=", 6) && (v == '0' || v == '1')) show_icons = v - '0';
        else if (!memcmp(p, "term=", 5) && p[5] >= '0' && p[5] <= '3') term_color_idx = p[5] - '0';
        while (*p && *p != '\n') p++;
        if (*p) p++;
    }
}
static void theme_preview(int x, int y, int id) {
    const struct theme *t = &themes[id];
    rect(x, y, 64, 36, t->face); frame(x, y, 64, 36, t->frame_a);
    if (id == TH_XP) {
        gradient_v(x + 1, y + 1, 62, 9, t->ta1, t->ta2);
        gradient_v(x + 1, y + 28, 62, 7, RGB(60, 130, 245), RGB(30, 88, 220));
        rect(x + 1, y + 28, 18, 7, RGB(60, 160, 60));
    } else if (id == TH_UNITY) {
        rect(x + 1, y + 1, 62, 5, RGB(52, 51, 47));
        rect(x + 1, y + 6, 10, 29, RGB(48, 42, 40));
        for (int k = 0; k < 3; k++) rect(x + 3, y + 9 + k * 8, 6, 6, k == 0 ? RGB(221, 72, 20) : RGB(150, 140, 130));
        gradient_v(x + 14, y + 10, 46, 8, t->ta1, t->ta2);
        fill_circle_aa(x + 18, y + 14, 2, RGB(221, 72, 20));
    } else if (id == TH_LMODERN) {
        rect(x + 1, y + 1, 62, 5, RGB(246, 246, 247)); rect(x + 1, y + 6, 62, 1, RGB(200, 204, 210));
        rrect_aa(x + 3, y + 2, 14, 3, 1, 0, RGB(82, 148, 226));
        rect(x + 1, y + 7, 62, 28, RGB(70, 130, 200));
        rrect_aa(x + 8, y + 12, 36, 14, 3, 0, RGB(240, 240, 240)); rect(x + 8, y + 14, 36, 4, RGB(222, 225, 230));
        rrect_aa(x + 14, y + 28, 36, 6, 3, 0, RGB(250, 250, 250));
        for (int k = 0; k < 4; k++) fill_circle_aa(x + 20 + k * 8, y + 31, 2, k == 0 ? RGB(82, 148, 226) : RGB(150, 156, 164));
    } else {
        gradient_v(x + 1, y + 1, 62, 9, t->ta1, t->ta2);
        gradient_v(x + 1, y + 28, 62, 7, RGB(214, 220, 232), RGB(160, 170, 190));
        rect(x + 1, y + 28, 12, 7, RGB(60, 110, 190));
    }
}
#define SET_ROW(i) (24 + (i) * 40)
#define SET_B (24 + N_THEMES * 40 + 4)      /* the rows below the theme list */
static void settings_draw(int x, int y, int w, int h) {
    draw_str(x + 8, y + 8, "Appearance", C_TEXT);
    for (int i = 0; i < N_THEMES; i++) {
        int ry = y + SET_ROW(i);
        int sel = th_id == i;
        rect(x + 6, ry, w - 12, 38, sel ? RGB(255, 255, 255) : C_FACE);
        frame(x + 6, ry, w - 12, 38, sel ? RGB(49, 106, 197) : C_DARK);
        theme_preview(x + 12, ry + 1, i);
        draw_str(x + 88, ry + 6, themes[i].name, C_TEXT);
        draw_str(x + 88, ry + 20, themes[i].blurb, C_DARK);
        fill_circle_aa(x + w - 24, ry + 19, 6, C_DARK);
        fill_circle_aa(x + w - 24, ry + 19, 5, C_LIGHT);
        if (sel) fill_circle_aa(x + w - 24, ry + 19, 3, RGB(49, 106, 197));
    }
    frame(x + 12, y + SET_B, 14, 14, C_DARK); rect(x + 13, y + SET_B + 1, 12, 12, C_LIGHT);
    if (show_icons) { line(x + 15, y + SET_B + 7, x + 18, y + SET_B + 11, C_BLACK); line(x + 18, y + SET_B + 11, x + 24, y + SET_B + 3, C_BLACK); line(x + 15, y + SET_B + 6, x + 18, y + SET_B + 10, C_BLACK); line(x + 18, y + SET_B + 10, x + 24, y + SET_B + 2, C_BLACK); }
    draw_str(x + 34, y + SET_B + 3, "Show desktop icons", C_TEXT);
    draw_str(x + 8, y + SET_B + 26, "Terminal text color", C_TEXT);
    for (int i = 0; i < 4; i++) {
        rect(x + 12 + i * 40, y + SET_B + 40, 32, 18, term_cols[i]);
        frame(x + 12 + i * 40, y + SET_B + 40, 32, 18, i == term_color_idx ? RGB(255, 0, 255) : C_DARK);
    }
    draw_str(x + 8, y + SET_B + 68, "Screen size", C_TEXT);
    for (int i = 0; i < N_MODES; i++) {
        char t[12]; ksnprintf(t, sizeof t, "%dx%d", scr_modes[i][0], scr_modes[i][1]);
        int bx = x + 12 + i * 88, sel = i == scr_mode;
        rect(bx, y + SET_B + 82, 82, 20, sel ? RGB(255, 255, 255) : C_FACE); frame(bx, y + SET_B + 82, 82, 20, sel ? RGB(49, 106, 197) : C_DARK);
        draw_str(bx + 41 - slen(t) * 4, y + SET_B + 88, t, C_TEXT);
    }
    draw_str(x + 8, y + SET_B + 108, "Linux (experimental)", C_TEXT);
    button(x + 12, y + SET_B + 120, 220, 22, "Install LeactedOS Alpine...", 0);
    drawf(x + 8, y + h - 20, C_DARK, "%s", set_msg[0] ? set_msg : "Settings are kept in SETTINGS.CFG");
    button(x + w - 74, y + h - 30, 62, 22, "Close", 0);
}
static void settings_click(int rx, int ry) {
    int w = CW(A_SETTINGS), h = CH(A_SETTINGS);
    for (int i = 0; i < N_THEMES; i++)
        if (inrect(rx, ry, 6, SET_ROW(i), w - 12, 38)) { theme_apply(i); settings_save(); return; }
    if (inrect(rx, ry, 12, SET_B, 150, 14)) { show_icons = !show_icons; settings_save(); return; }
    for (int i = 0; i < 4; i++)
        if (inrect(rx, ry, 12 + i * 40, SET_B + 40, 32, 18)) { term_color_idx = i; settings_save(); return; }
    for (int i = 0; i < N_MODES; i++)
        if (inrect(rx, ry, 12 + i * 88, SET_B + 82, 82, 20)) { if (i != scr_mode) { set_mode(i); settings_save(); } return; }
    if (inrect(rx, ry, 12, SET_B + 120, 220, 22)) { open_app(A_ALPINST); return; }
    if (inrect(rx, ry, w - 74, h - 30, 62, 22)) close_app(A_SETTINGS);
}


/* ------------------------------------------------------------------ */
/* Install LeactedOS Alpine: copies ALPINE/KERNEL.IMG + INITRD.CPI|GZ   */
/* from an attached FAT drive onto a FAT drive that has room for them.   */
/* It only ever ADDS a folder named ALPINE (and the two files in it):    */
/* nothing is formatted, overwritten or deleted on the target drive.     */
/* ------------------------------------------------------------------ */
enum { AI_PICK, AI_CONFIRM, AI_RUN, AI_DONE, AI_FAIL };
static int ai_state, ai_sel = -1, ai_src = -1;
static struct fatvol ai_srcv, ai_dv;
static struct dent ai_sf[3];
static char ai_nm[3][16];
static int ai_nf = 2;                            /* KERNEL.IMG, INITRD.*, and ALPINEVM.LAPP when the pack has it */
static const char *ai_err = "";
static u32 ai_free[N_DRIVES];                    /* free bytes (clusters x size), per FAT drive */
static int ai_has[N_DRIVES];                     /* the drive already has ALPINE/KERNEL.IMG */
static int ai_f, ai_started, ai_made_dir, ai_done_files;
static u32 ai_dir, ai_first, ai_dc, ai_sc, ai_at, ai_dsec, ai_ssec, ai_total, ai_copied;

static u32 fat_free_bytes(const struct fatvol *v) {            /* free space, counted a FAT sector at a time; stops counting at 1 GB */
    u64 n = 0, x; u32 cap = (1u << 30) / (v->spc * 512); u32 c = 2;
    if (v->type == 12) { u32 t; for (; c < v->clusters + 2; c++) if (fat_get_entry(v, c, &t) && !t) n++; return (u32)(n * v->spc * 512); }
    u32 per = v->type == 16 ? 256 : 128, last = v->clusters + 2; u8 s[512];
    for (u32 sec = 0; sec * per < last && n < cap; sec++) {
        if (!ata_read(v->drive, v->fat_lba + sec, 1, s)) break;
        for (u32 i = 0; i < per && sec * per + i < last; i++) {
            if (sec * per + i < 2) continue;
            x = v->type == 16 ? rd16(s + i * 2) : (rd32(s + i * 4) & 0x0FFFFFFF);
            if (!x) n++;
        }
    }
    return (u32)(n * v->spc * 512 > 0xFFFFFFFFull ? 0xFFFFFFFFu : n * v->spc * 512);
}
static u32 ai_need_for(const struct fatvol *v) {            /* bytes of whole clusters the install needs on drive v (files + the folder) */
    u32 csz = v->spc * 512, n = csz;
    for (int i = 0; i < ai_nf; i++) n += (ai_sf[i].size + csz - 1) / csz * csz;
    return n;
}
static void ai_scan(void) {
    ai_src = -1; ai_sel = -1; ai_total = 0;
    for (int d = 0; d < N_DRIVES; d++) { ai_free[d] = 0; ai_has[d] = 0; }
    for (int d = 0; d < N_DRIVES; d++) {
        struct fatvol v; struct dent e; u32 p; char n[44];
        if (!drv[d].present || drv[d].type != DT_FAT || !fat_mount(d, &v)) continue;
        ai_free[d] = fat_free_bytes(&v);
        if (!fat_path_parent(&v, "ALPINE/KERNEL.IMG", &p, n, &e) || e.isdir) continue;
        ai_has[d] = 1;
        if (ai_src >= 0) continue;
        struct dent k = e, r; const char *rn = "ALPINE/INITRD.CPI"; const char *nm = "INITRD.CPI";
        if (!fat_path_parent(&v, rn, &p, n, &r) || r.isdir) { rn = "ALPINE/INITRD.GZ"; nm = "INITRD.GZ"; if (!fat_path_parent(&v, rn, &p, n, &r) || r.isdir) continue; }
        ai_src = d; ai_srcv = v; ai_sf[0] = k; ai_sf[1] = r;
        kstrcpy(ai_nm[0], "KERNEL.IMG", 16); kstrcpy(ai_nm[1], nm, 16);
        ai_total = k.size + r.size; ai_nf = 2;
        struct dent a3;
        if (fat_path_parent(&v, "ALPINE/ALPINEVM.LAPP", &p, n, &a3) && !a3.isdir) { ai_sf[2] = a3; kstrcpy(ai_nm[2], "ALPINEVM.LAPP", 16); ai_nf = 3; ai_total += a3.size; }
    }
    ai_state = AI_PICK; ai_err = "";
}
static int ai_can(int d) {            /* may the pack be installed on drive d? (the message says why not) */
    if (!drv[d].present || drv[d].type != DT_FAT) return 0;
    if (ai_src < 0 || ai_has[d]) return 0;
    struct fatvol v; if (!fat_mount(d, &v)) return 0;
    return ai_free[d] >= ai_need_for(&v);
}
static void ai_cleanup(void) {         /* undo what this run added: only objects it created itself */
    struct dent e;
    if (ai_started && ai_first) fat_free_chain(&ai_dv, ai_first);
    ai_started = 0;
    for (int i = 0; i < ai_done_files; i++)
        if (fat_find_entry(&ai_dv, ai_dir, ai_nm[i], &e) && !e.isdir) fat_remove_entry(&ai_dv, ai_dir, &e);
    ai_done_files = 0;
    if (ai_made_dir && fat_find_entry(&ai_dv, 0, "ALPINE", &e) && e.isdir && e.cluster == ai_dir) { fat_remove_entry(&ai_dv, 0, &e); ai_made_dir = 0; }   /* the folder this run created */
}
static void ai_fail(const char *why) { ai_cleanup(); ai_err = why; ai_state = AI_FAIL; }
static void ai_begin(void) {
    if (ai_sel < 0 || !ai_can(ai_sel) || !fat_mount(ai_sel, &ai_dv)) { ai_err = "That drive can not take the files."; ai_state = AI_FAIL; return; }
    struct dent e;
    ai_made_dir = !fat_find_entry(&ai_dv, 0, "ALPINE", &e);
    if (ai_made_dir) { if (!fat_make_dir(&ai_dv, 0, "ALPINE", &e)) { ai_err = "Could not create the ALPINE folder."; ai_state = AI_FAIL; return; } }
    else if (!e.isdir) { ai_err = "A file named ALPINE is in the way."; ai_state = AI_FAIL; return; }
    ai_dir = e.cluster; ai_f = 0; ai_started = 0; ai_done_files = 0; ai_copied = 0; ai_first = 0;
    ai_state = AI_RUN;
}
static void ai_tick(void) {            /* one slice of the copy per frame, so the desktop stays alive */
    if (ai_state != AI_RUN) return;
    if (ai_f >= ai_nf) { ai_state = AI_DONE; return; }
    const struct dent *s = &ai_sf[ai_f];
    u32 dcsz = ai_dv.spc * 512;
    if (!ai_started) {
        u32 count = (s->size + dcsz - 1) / dcsz;
        struct dent ex;
        if (fat_find_entry(&ai_dv, ai_dir, ai_nm[ai_f], &ex)) { ai_fail("A file with that name appeared. Nothing was overwritten."); return; }
        ai_first = count ? fat_alloc_chain(&ai_dv, count) : 0;
        if (count && !ai_first) { ai_fail("The drive ran out of space."); return; }
        ai_dc = ai_first; ai_sc = s->cluster; ai_at = 0; ai_dsec = 0; ai_ssec = 0; ai_started = 1;
        return;
    }
    u8 buf[512];
    for (int k = 0; k < 200 && ai_at < s->size; k++) {
        if (ai_sc < 2 || ai_dc < 2) { ai_fail("The files could not be read."); return; }
        u32 n = s->size - ai_at < 512 ? s->size - ai_at : 512;
        if (!ata_read(ai_srcv.drive, ai_srcv.data_lba + (ai_sc - 2) * ai_srcv.spc + ai_ssec, 1, buf)) { ai_fail("Read error on the source drive."); return; }
        if (n < 512) memset(buf + n, 0, 512 - n);
        if (!ata_write(ai_dv.drive, ai_dv.data_lba + (ai_dc - 2) * ai_dv.spc + ai_dsec, 1, buf)) { ai_fail("Write error on the target drive."); return; }
        ai_at += n; ai_copied += n;
        if (++ai_ssec == ai_srcv.spc) { ai_ssec = 0; ai_sc = fat_next(&ai_srcv, ai_sc); }
        if (++ai_dsec == ai_dv.spc) { ai_dsec = 0; ai_dc = fat_next(&ai_dv, ai_dc); }
    }
    if (ai_at >= s->size) {
        if (!fat_add_entry(&ai_dv, ai_dir, ai_nm[ai_f], ai_first, s->size, 0, NULL)) { ai_fail("Could not add the file to the folder."); return; }
        ai_started = 0; ai_first = 0; ai_done_files++; ai_f++;
    }
}
static void ai_mb(char *o, int n, u32 bytes) { if (bytes < (1u << 20)) ksnprintf(o, n, "%u KB", bytes >> 10); else ksnprintf(o, n, "%u MB", (bytes + 524288) >> 20); }
static void alpinst_closed(void) { if (ai_state == AI_RUN) ai_fail("Closed. The copied files were removed."); }
static void alpinst_draw(int x, int y, int w, int h) {
    char b[96], m[16], m2[16];
    draw_str(x + 8, y + 8, "Runs real Alpine Linux (with apk) in LeactedOS.", C_TEXT);
    draw_str(x + 8, y + 20, "Experimental and slow: it is emulated.", C_DARK);
    if (ai_src < 0) {
        draw_str(x + 8, y + 42, "No Alpine files found.", RGB(170, 0, 0));
        draw_str(x + 8, y + 56, "Attach a FAT drive that holds the folder", C_TEXT);
        draw_str(x + 8, y + 68, "ALPINE with KERNEL.IMG and INITRD.CPI,", C_TEXT);
        draw_str(x + 8, y + 80, "then press Rescan.", C_TEXT);
    } else {
        ai_mb(m, sizeof m, ai_total);
        ksnprintf(b, sizeof b, "Files: %s on drive %c (%s)", "ALPINE", tp_letter(ai_src), m);
        draw_str(x + 8, y + 42, b, C_TEXT);
    }
    draw_str(x + 8, y + 94, "Install to:", C_TEXT);
    int row = 0;
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present) continue;
        int ry = y + 108 + row * 18, ok = ai_state == AI_PICK && ai_can(d), sel = ai_sel == d;
        char t[12]; dtype_str(d, t, sizeof t);
        ai_mb(m, sizeof m, drv[d].sectors * 512);
        const char *why = "";
        if (drv[d].type != DT_FAT) why = "not FAT";
        else if (ai_has[d]) why = "has Alpine";
        else if (ai_src < 0) why = "";
        else if (!ok) { struct fatvol v; if (fat_mount(d, &v)) { ai_mb(m2, sizeof m2, ai_need_for(&v)); } why = "too small"; }
        rect(x + 8, ry, w - 16, 16, sel ? RGB(255, 255, 255) : C_FACE);
        frame(x + 8, ry, w - 16, 16, sel ? RGB(49, 106, 197) : C_DARK);
        if (drv[d].type == DT_FAT) { char f[16]; ai_mb(f, sizeof f, ai_free[d]); ksnprintf(b, sizeof b, "%c: %s %s, %s free  %s", tp_letter(d), t, m, f, why); }
        else ksnprintf(b, sizeof b, "%c: %s %s  %s", tp_letter(d), t, m, why);
        draw_str(x + 12, ry + 4, b, (ok || ai_src < 0) ? C_TEXT : C_DARK);
        row++;
    }
    int by = y + h - 70;
    if (ai_state == AI_PICK || ai_state == AI_FAIL) {
        if (ai_src >= 0) { ai_mb(m, sizeof m, ai_total); ksnprintf(b, sizeof b, "Needs about %s on the target.", m); draw_str(x + 8, by - 14, b, C_DARK); }
        button(x + 8, by, 130, 24, "Install", 0);
        button(x + 146, by, 90, 24, "Rescan", 0);
        if (ai_state == AI_FAIL) draw_str(x + 8, by + 30, ai_err, RGB(170, 0, 0));
        else if (ai_sel < 0) draw_str(x + 8, by + 30, ai_src < 0 ? "" : "Pick a drive from the list.", C_DARK);
    } else if (ai_state == AI_CONFIRM) {
        ai_mb(m, sizeof m, ai_total);
        ksnprintf(b, sizeof b, "Create folder ALPINE on drive %c and copy %s?", tp_letter(ai_sel), m);
        draw_str(x + 8, by - 14, b, C_TEXT);
        draw_str(x + 8, by + 30, "Nothing is formatted, replaced or deleted.", C_DARK);
        button(x + 8, by, 130, 24, "Yes, install", 0);
        button(x + 146, by, 90, 24, "Cancel", 0);
    } else if (ai_state == AI_RUN) {
        u32 pct = ai_total ? ai_copied / ((ai_total + 99) / 100) : 0; if (pct > 100) pct = 100;
        draw_str(x + 8, by - 14, "Copying... please wait", C_TEXT);
        rect(x + 8, by, w - 16, 16, C_LIGHT); frame(x + 8, by, w - 16, 16, C_DARK);
        rect(x + 9, by + 1, (int)((u32)(w - 18) * pct / 100), 14, RGB(49, 106, 197));
        ksnprintf(b, sizeof b, "%u%%", pct); draw_str_c(x + w / 2, by + 4, b, pct > 50 ? C_LIGHT : C_TEXT);
        button(x + 8, by + 24, 90, 22, "Cancel", 0);
    } else {
        draw_str(x + 8, by - 14, "Done! Start > LeactedOS Alpine.", RGB(0, 120, 0));
        draw_str(x + 8, by + 4, "(Needs 256 MB of RAM: QEMU -m 256.)", C_DARK);
        button(x + 8, by + 24, 90, 22, "Close", 0);
    }
}
static void alpinst_click(int rx, int ry) {
    int h = CH(A_ALPINST), by = h - 70;
    if (ai_state == AI_RUN) { if (inrect(rx, ry, 8, by + 24, 90, 22)) ai_fail("Cancelled. The copied files were removed."); return; }
    if (ai_state == AI_DONE) { if (inrect(rx, ry, 8, by + 24, 90, 22)) close_app(A_ALPINST); return; }
    if (ai_state == AI_CONFIRM) {
        if (inrect(rx, ry, 8, by, 130, 24)) ai_begin();
        else if (inrect(rx, ry, 146, by, 90, 24)) ai_state = AI_PICK;
        return;
    }
    int row = 0;
    for (int d = 0; d < N_DRIVES; d++) {
        if (!drv[d].present) continue;
        if (inrect(rx, ry, 8, 108 + row * 18, CW(A_ALPINST) - 16, 16)) { ai_sel = ai_can(d) ? d : -1; ai_state = AI_PICK; ai_err = ""; return; }
        row++;
    }
    if (inrect(rx, ry, 146, by, 90, 24)) { ai_scan(); return; }
    if (inrect(rx, ry, 8, by, 130, 24)) {
        if (ai_sel >= 0 && ai_can(ai_sel)) ai_state = AI_CONFIRM;
        else { ai_err = ai_src < 0 ? "There are no Alpine files to install." : "Pick a drive with enough free space."; ai_state = AI_FAIL; }
    }
}

/* ------------------------------------------------------------------ */
/* Task Manager                                                        */
/* ------------------------------------------------------------------ */
static int tsel = -1;
static u32 frame_count, fps_t, fps_f, fps;

static void task_draw(int x, int y, int w, int h) {
    (void)h;
    draw_str(x + 8, y + 6, "Applications", C_TEXT);
    rect(x + 6, y + 20, w - 12, 140, C_LIGHT); frame(x + 6, y + 20, w - 12, 140, C_DARK);
    rect(x + 7, y + 21, w - 14, 12, C_DARK);
    draw_str(x + 10, y + 23, "Task", C_LIGHT); draw_str(x + 220, y + 23, "Status", C_LIGHT);
    int row = 0, n = 0;
    for (int a = 0; a < N_APPS; a++) {
        if (!wins[a].open) continue;
        n++;
        if (row >= 11) continue;
        int ry = y + 35 + row * 11;
        if (a == tsel) rect(x + 7, ry - 1, w - 14, 11, RGB(49, 106, 197));
        u32 fg = a == tsel ? C_LIGHT : C_TEXT;
        draw_str(x + 10, ry, wins[a].title, fg);
        draw_str(x + 220, ry, wins[a].min ? "Minimized" : top_app() == a ? "Active" : "Running", fg);
        row++;
    }
    button(x + 6, y + 166, 76, 22, "End Task", 0);
    button(x + 88, y + 166, 76, 22, "Switch To", 0);
    drawf(x + 176, y + 174, C_DARK, "%d task(s) running", n);
    rect(x + 6, y + 196, w - 12, 1, C_DARK);
    draw_str(x + 8, y + 202, "System", C_TEXT);
    u32 s = ticks / 100;
    drawf(x + 12, y + 216, C_TEXT, "Uptime  : %02u:%02u:%02u", (s / 3600) % 100, (s / 60) % 60, s % 60);
    u32 used_kb = (u32)((sizeof back + sizeof bgimg + sizeof fsdata + sizeof canvas + sizeof tg + sizeof app_mem + sizeof app_big + sizeof app_tmp + 65536) / 1024);
    drawf(x + 12, y + 230, C_TEXT, "Kernel  : %u KB of %u KB", used_kb, mem_kb ? mem_kb : used_kb);
    int bw = w - 24, fill = mem_kb ? (int)((u32)bw * used_kb / mem_kb) : bw;
    if (fill < 2) fill = 2;
    rect(x + 12, y + 242, bw, 8, C_LIGHT); frame(x + 12, y + 242, bw, 8, C_DARK);
    rect(x + 13, y + 243, fill > bw - 2 ? bw - 2 : fill, 6, RGB(60, 170, 70));
    drawf(x + 12, y + 256, C_TEXT, "Files   : %d / %d", fs_count(), fs_max_files);
    drawf(x + 12, y + 270, C_TEXT, "Disk    : %d drive(s), LeactedFS %s", n_drives(), fs_on_disk ? "on disk" : "in RAM");
    drawf(x + 12, y + 284, C_TEXT, "Display : 640x480  %u fps  [%s]", fps, themes[th_id].name);
}
static void task_click(int rx, int ry) {
    int w = CW(A_TASK);
    int row = 0;
    for (int a = 0; a < N_APPS && row < 11; a++) {
        if (!wins[a].open) continue;
        if (inrect(rx, ry, 7, 35 + row * 11 - 1, w - 14, 11)) { tsel = a; return; }
        row++;
    }
    if (inrect(rx, ry, 6, 166, 76, 22)) { if (tsel >= 0 && wins[tsel].open) { close_app(tsel); tsel = -1; } return; }
    if (inrect(rx, ry, 88, 166, 76, 22)) { if (tsel >= 0 && wins[tsel].open) raise_app(tsel); return; }
}

/* ------------------------------------------------------------------ */
/* Calculator (fixed point, 2 decimals)                                */
/* ------------------------------------------------------------------ */
static i32 c_acc, c_ent;
static char c_op;
static int c_have, c_neg, c_frac = -1, c_after, c_err;

static void calc_reset(void) { c_acc = 0; c_ent = 0; c_op = 0; c_have = 0; c_neg = 0; c_frac = -1; c_after = 0; c_err = 0; }
static int calc_math(i32 a, char op, i32 b, i32 *r) {
    switch (op) {
    case '+': return !__builtin_add_overflow(a, b, r);
    case '-': return !__builtin_sub_overflow(a, b, r);
    case '*': {
        i32 q = a / 100, m = a % 100, t1, t2a, t2b;
        if (__builtin_mul_overflow(q, b, &t1)) return 0;
        if (__builtin_mul_overflow(m, b / 100, &t2a)) return 0;
        if (__builtin_mul_overflow(m, b % 100, &t2b)) return 0;
        i32 t2 = t2a + t2b / 100;
        return !__builtin_add_overflow(t1, t2, r);
    }
    case '/': {
        if (b == 0) return 0;
        i32 q = a / b, rem = a % b, t1, t2;
        if (__builtin_mul_overflow(q, 100, &t1)) return 0;
        if (__builtin_mul_overflow(rem, 100, &t2)) t2 = (b >= 100 || b <= -100) ? rem / (b / 100) : 0;
        else t2 = t2 / b;
        return !__builtin_add_overflow(t1, t2, r);
    }
    }
    return 0;
}
static void calc_fmt(i32 v, char *o) {
    u32 u;
    if (v < 0) { *o++ = '-'; u = (u32)0 - (u32)v; } else u = (u32)v;
    o += ksnprintf(o, 14, "%u", u / 100);
    u32 fp = u % 100;
    if (fp) { *o++ = '.'; *o++ = '0' + fp / 10; if (fp % 10) *o++ = '0' + fp % 10; }
    *o = 0;
}
static void calc_fmt_entry(char *o) {
    if (c_neg) *o++ = '-';
    o += ksnprintf(o, 14, "%u", (u32)c_ent / 100);
    if (c_frac >= 0) {
        *o++ = '.';
        if (c_frac >= 1) *o++ = '0' + (c_ent % 100) / 10;
        if (c_frac >= 2) *o++ = '0' + c_ent % 10;
    }
    *o = 0;
}
static void calc_commit(void) {
    i32 v = c_neg ? -c_ent : c_ent;
    if (c_op) { i32 r; if (!calc_math(c_acc, c_op, v, &r)) { c_err = 1; return; } c_acc = r; }
    else c_acc = v;
    c_have = 0; c_ent = 0; c_neg = 0; c_frac = -1;
}
static void calc_start_entry(void) { if (!c_have) { c_have = 1; c_ent = 0; c_neg = 0; c_frac = -1; } }
static void calc_press(char k) {
    if (c_err && k != 'C') return;
    if (k >= '0' && k <= '9') {
        if (c_after) calc_reset();
        calc_start_entry();
        int d = k - '0';
        if (c_frac < 0) { if (c_ent / 100 < 1000000) c_ent = (c_ent / 100 * 10 + d) * 100; }
        else if (c_frac == 0) { c_ent += d * 10; c_frac = 1; }
        else if (c_frac == 1) { c_ent += d; c_frac = 2; }
        return;
    }
    switch (k) {
    case 'C': calc_reset(); break;
    case '.': if (c_after) calc_reset(); calc_start_entry(); if (c_frac < 0) c_frac = 0; break;
    case '<':
        if (c_have) {
            if (c_frac >= 0) { if (c_frac == 2) c_ent -= c_ent % 10; else if (c_frac == 1) c_ent -= c_ent % 100; c_frac--; }
            else c_ent = (c_ent / 100 / 10) * 100;
        }
        break;
    case 'N': if (c_have) c_neg = !c_neg; else if (c_acc != (i32)0x80000000) c_acc = -c_acc; break;
    case '%': if (c_have) { c_ent /= 100; c_frac = 2; } break;
    case '+': case '-': case '*': case '/':
        if (c_have) calc_commit();
        if (!c_err) { c_op = k; c_after = 0; }
        break;
    case '=':
        if (c_have) calc_commit();
        c_op = 0; c_after = 1;
        break;
    }
}
static const char *calc_lbl[20] = { "C", "<", "%", "/", "7", "8", "9", "x", "4", "5", "6", "-", "1", "2", "3", "+", "+/-", "0", ".", "=" };
static const char calc_map[20] = { 'C', '<', '%', '/', '7', '8', '9', '*', '4', '5', '6', '-', '1', '2', '3', '+', 'N', '0', '.', '=' };

static void calc_draw(int x, int y, int w, int h) {
    (void)h;
    int ox = x + (w - 196) / 2;
    rect(ox, y + 8, 196, 40, C_LIGHT); frame(ox, y + 8, 196, 40, C_DARK);
    char b[24];
    if (c_err) kstrcpy(b, "Error", sizeof b);
    else if (c_have) calc_fmt_entry(b);
    else calc_fmt(c_acc, b);
    int len = slen(b), sc = len * 16 <= 184 ? 2 : 1, tw = len * 8 * sc;
    draw_str_s(ox + 196 - 6 - tw, y + 8 + (40 - 8 * sc) / 2, b, c_err ? RGB(190, 0, 0) : C_TEXT, sc);
    if (c_op) draw_char(ox + 6, y + 12, c_op, RGB(0, 70, 190));
    for (int i = 0; i < 20; i++) {
        int bx = ox + (i % 4) * 50, by = y + 58 + (i / 4) * 42;
        char k = calc_map[i];
        if (k == '=') { bevel(bx, by, 46, 38, 0); rect(bx + 2, by + 2, 42, 34, RGB(60, 130, 245)); }
        else bevel(bx, by, 46, 38, 0);
        u32 col = k == '=' ? C_LIGHT : k == 'C' ? RGB(200, 20, 20) : (k >= '0' && k <= '9') || k == '.' ? C_BLACK : RGB(0, 70, 190);
        if (slen(calc_lbl[i]) == 1) draw_str_s(bx + 15, by + 11, calc_lbl[i], col, 2);
        else draw_str(bx + 11, by + 15, calc_lbl[i], col);
    }
}
static void calc_click(int rx, int ry) {
    int ox = (CW(A_CALC) - 196) / 2;
    for (int i = 0; i < 20; i++)
        if (inrect(rx, ry, ox + (i % 4) * 50, 58 + (i / 4) * 42, 46, 38)) { calc_press(calc_map[i]); return; }
}
static void calc_key(int k) {
    if (k >= '0' && k <= '9') calc_press(k);
    else if (k == '+' || k == '-' || k == '*' || k == '/' || k == '.' || k == '%') calc_press(k);
    else if (k == 'x' || k == 'X') calc_press('*');
    else if (k == '=' || k == '\n') calc_press('=');
    else if (k == '\b') calc_press('<');
    else if (k == 'c' || k == 'C' || k == K_ESC) calc_press('C');
}

/* ------------------------------------------------------------------ */
/* Network commands (run as background jobs) and the Browser           */
/* ------------------------------------------------------------------ */
static int tj_stage, tj_sent, tj_ok, tj_wait;
static u32 tj_t, tj_ip;
static char tj_host[100], tj_save[24];

static void net_hint(void) { tputs("No network card found.\nStart QEMU with: -nic user,model=rtl8139\n"); }
static int net_job_ok(void) {
    if (!net_have_nic) { net_hint(); return 0; }
    if (tjob || http_active()) { tputs("The network is busy. Wait, or press Ctrl+C.\n"); return 0; }
    return 1;
}
/* 1 = we have an address, 0 = still waiting, -1 = DHCP failed */
static int tj_wait_net(void) {
    if (net_ip) return 1;
    if (dhcp_state == 0) dhcp_start();
    return dhcp_state == 4 ? -1 : 0;
}
static void tjob_cancel(void) {
    if (tjob == TJ_WGET || tjob == TJ_LGET || tjob == TJ_STORE) http_cancel();
    tjob = TJ_NONE;
    tputs("^C\n");
}
static void dl_name(char *out, int max, const char *url, const char *given) {
    if (given && given[0]) { kstrcpy(out, given, max); return; }
    const char *p = url; int slash = 0;
    for (const char *c = url; *c && *c != '?' && *c != '#'; c++) {
        if (c[0] == ':' && c[1] == '/' && c[2] == '/') { p = c + 3; slash = 0; continue; }
        if (*c == '/') { if (!slash && p != url && c >= p) { slash = 1; } p = c + 1; }
    }
    char seg[32]; int l = 0;
    for (const char *c = p; *c && *c != '?' && *c != '#' && l < 23; c++) seg[l++] = *c;
    seg[l] = 0;
    for (int i = 0; i < l; i++) { char ch = seg[i]; if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == '_')) seg[i] = '_'; }
    /* a bare host name ("http://example.com") has no file name */
    int has_path = 0; for (const char *c = url; *c && *c != '?' && *c != '#'; c++) if (*c == '/' && c[1] != '/' && c > url && c[-1] != '/') has_path = 1;
    if (!l || !has_path) kstrcpy(seg, "index.html", sizeof seg);
    kstrcpy(out, seg, max);
}
/* the Downloads folder: USERS\<user>\Downloads when a user exists, else a top-level Downloads folder (made on demand) */
static int dl_folder(void) {
    if (sys_user[0]) {
        int u = fs_find_dir(0, "USERS"); u = u >= 0 ? fs_find_dir(u + 1, sys_user) : -1;
        int d = u >= 0 ? fs_find_dir(u + 1, "Downloads") : -1;
        if (d >= 0) return d + 1;
    }
    int d = fs_find_dir(0, "Downloads");
    if (d < 0) d = fs_mkdir(0, "Downloads");
    return d >= 0 ? d + 1 : 0;
}
static int dl_save(const char *name, char *msg, int mmax) {
    int i = fs_create_in(dl_folder(), name);
    if (i < 0) { ksnprintf(msg, mmax, "LeactedFS is full - could not save %s", name); return -1; }
    u32 n = http_len > FS_SLOT ? FS_SLOT : http_len;
    int r = fs_store(i, http_body, n);
    if (r < 0) { ksnprintf(msg, mmax, "Disk write failed saving %s", name); return -1; }
    ksnprintf(msg, mmax, "Saved %s (%u bytes)%s", fsdir[i].name, n, http_len > n ? ", cut at 128 KB" : "");
    return 0;
}
static void cmd_ifconfig(void) {
    if (!net_have_nic) { net_hint(); return; }
    char b[20];
    tprintf("MAC      %02x:%02x:%02x:%02x:%02x:%02x\n", net_mac[0], net_mac[1], net_mac[2], net_mac[3], net_mac[4], net_mac[5]);
    net_fmt_ip(b, net_ip); tprintf("Address  %s\n", net_ip ? b : "(none)");
    net_fmt_ip(b, net_mask); tprintf("Mask     %s\n", net_ip ? b : "(none)");
    net_fmt_ip(b, net_gw); tprintf("Gateway  %s\n", net_gw ? b : "(none)");
    net_fmt_ip(b, net_dns); tprintf("DNS      %s\n", net_dns ? b : "(none)");
    tprintf("DHCP     %s\n", dhcp_state == 3 ? "bound" : dhcp_state == 4 ? "failed" : dhcp_state == 0 ? "idle" : "working...");
    tprintf("Packets  in %u  out %u  dropped %u\n", net_stat_rx, net_stat_tx, net_stat_drop);
}
static void cmd_dhcp(void) {
    if (!net_job_ok()) return;
    dhcp_start(); tjob = TJ_DHCP; tj_t = net_ms();
    tputs("Asking for an address...\n");
}
static void cmd_ping(char **av, int ac) {
    if (ac < 2) { tputs("Usage: ping HOST\n"); return; }
    if (!net_job_ok()) return;
    kstrcpy(tj_host, av[1], sizeof tj_host);
    tjob = TJ_PING; tj_stage = 0; tj_sent = 0; tj_ok = 0; tj_wait = 0; tj_t = net_ms();
}
static void cmd_nslookup(char **av, int ac) {
    if (ac < 2) { tputs("Usage: nslookup HOST\n"); return; }
    if (!net_job_ok()) return;
    kstrcpy(tj_host, av[1], sizeof tj_host);
    tjob = TJ_LOOKUP; tj_stage = 0; tj_t = net_ms();
}
static void cmd_wget(char **av, int ac) {
    if (ac < 2) { tputs("Usage: wget URL [NAME]\n"); return; }
    if (!net_job_ok()) return;
    tj_save[0] = 0; if (ac > 2) kstrcpy(tj_save, av[2], sizeof tj_save);
    http_start(av[1]); tjob = TJ_WGET; tj_t = net_ms();
    tputs("Downloading... (Ctrl+C stops)\n");
}
static void tjob_tick(void) {
    if (!tjob) return;
    u32 now = net_ms(); char b[20];
    switch (tjob) {
    case TJ_DHCP:
        if (dhcp_state == 3) { net_fmt_ip(b, net_ip); tprintf("Address %s\n", b); tjob = TJ_NONE; }
        else if (dhcp_state == 4) { tputs("No DHCP answer.\n"); tjob = TJ_NONE; }
        break;
    case TJ_LOOKUP:
        if (tj_stage == 0) {
            int r = tj_wait_net();
            if (r < 0) { tputs("No network address (DHCP failed).\n"); tjob = TJ_NONE; }
            else if (r > 0) { dns_start(tj_host); tj_stage = 1; }
        } else if (dns_state == 2) { net_fmt_ip(b, dns_ip); tprintf("%s has address %s\n", tj_host, b); tjob = TJ_NONE; }
        else if (dns_state == 3) { tprintf(dns_nx ? "Host not found: %s\n" : "Lookup failed: %s\n", tj_host); tjob = TJ_NONE; }
        break;
    case TJ_PING:
        if (tj_stage == 0) {
            int r = tj_wait_net();
            if (r < 0) { tputs("No network address (DHCP failed).\n"); tjob = TJ_NONE; }
            else if (r > 0) { dns_start(tj_host); tj_stage = 1; }
        } else if (tj_stage == 1) {
            if (dns_state == 2) { tj_ip = dns_ip; net_fmt_ip(b, tj_ip); tprintf("Pinging %s [%s]\n", tj_host, b); tj_stage = 2; tj_t = now - 1000; }
            else if (dns_state == 3) { tprintf("Cannot find %s\n", tj_host); tjob = TJ_NONE; }
        } else {
            if (!tj_wait && tj_sent < 4 && now - tj_t >= 1000) { ping_send(tj_ip, (u16)(++tj_sent)); tj_wait = 1; tj_t = now; }
            if (tj_wait) {
                if (ping_got == tj_sent) {
                    net_fmt_ip(b, ping_from);
                    if (ping_rtt < 10) tprintf("Reply from %s: time<10ms\n", b); else tprintf("Reply from %s: time=%ums\n", b, ping_rtt);
                    tj_ok++; tj_wait = 0;
                } else if (now - tj_t >= 2000) { tputs("Request timed out.\n"); tj_wait = 0; }
            }
            if (!tj_wait && tj_sent >= 4) { tprintf("%d sent, %d received\n", tj_sent, tj_ok); tjob = TJ_NONE; }
        }
        break;
    case TJ_LGET: lg_job_tick(); break;
    case TJ_STORE: store_job_tick(); break;
    case TJ_WGET:
        if (http_active()) break;
        if (http_st == H_ERR) tprintf("Failed: %s\n", http_msg);
        else {
            char nm[24], msg[80];
            dl_name(nm, sizeof nm, http_url, tj_save);
            if (http_code >= 400) tprintf("The server answered %d - saving anyway.\n", http_code);
            dl_save(nm, msg, sizeof msg); tputs(msg); tputc('\n');
            int l = slen(nm);
            if (l > 5 && !kstrcmp(nm + l - 5, ".lapp")) tputs("Start it with: run NAME\n");
        }
        tjob = TJ_NONE;
        break;
    }
}

#include "browser.h"
static void cmd_proxy(char **av, int ac) {
    if (ac > 1) {
        if (!kstrcmp(av[1], "off")) http_proxy_on = 0;
        else if (!kstrcmp(av[1], "on")) http_proxy_on = 1;
        else {
            char *c = av[1]; int l = 0; while (c[l] && c[l] != ':') l++;
            if (l < 1 || l > 22) { tputs("Usage: proxy [on|off|HOST[:PORT]]\n"); return; }
            u32 port = 8080;
            if (c[l] == ':') { port = 0; for (const char *d = c + l + 1; *d >= '0' && *d <= '9'; d++) port = port * 10 + (u32)(*d - '0'); if (!port || port > 65535) { tputs("Bad port.\n"); return; } }
            memcpy(http_proxy_host, c, (size_t)l); http_proxy_host[l] = 0; http_proxy_port = (u16)port; http_proxy_on = 1;
        }
    }
    tprintf("HTTPS gateway: %s  %s:%u\n", http_proxy_on ? "on" : "off (https uses the built-in TLS)", http_proxy_host, (u32)http_proxy_port);
    if (http_proxy_on) tputs("https:// goes through it instead of TLS. Run on your PC:\n  python3 tools/leact-gateway.py\n");
}
static void cmd_tls(char **av, int ac) {
    if (ac > 2 && !kstrcmp(av[1], "verify")) {
        if (!kstrcmp(av[2], "off")) { tls_verify = 0; tputs("Certificate checking is OFF: connections are encrypted but the server is not verified.\n"); return; }
        if (!kstrcmp(av[2], "on")) tls_verify = 1;
        else { tputs("Usage: tls verify on|off\n"); return; }
    }
    tputs("TLS 1.2  ECDHE (X25519), AES-128-GCM, RSA / ECDSA certificates\n");
    tprintf("Trusted root certificates: %d\n", TLS_ROOTS_N + (int)(tls_uroots_len ? 1 : 0));
    tprintf("Certificate checking: %s\n", tls_verify ? "on (chain, host name, dates)" : "OFF");
    if (tls.st) tprintf("Last connection: %s, %s\n", tls_suite_name(), tls.secure ? "certificate verified" : "certificate not verified");
    tprintf("Clock used for certificate dates: %s\n", net_now() ? "set" : "not usable (date checks skipped)");
}
static int net_command(const char *c, char **av, int ac) {
    if (!kstrcmp(c, "tls")) { cmd_tls(av, ac); return 1; }
    if (!kstrcmp(c, "proxy") || !kstrcmp(c, "gateway")) { cmd_proxy(av, ac); return 1; }
    if (!kstrcmp(c, "ifconfig") || !kstrcmp(c, "ipconfig") || !kstrcmp(c, "net")) cmd_ifconfig();
    else if (!kstrcmp(c, "dhcp")) cmd_dhcp();
    else if (!kstrcmp(c, "ping")) cmd_ping(av, ac);
    else if (!kstrcmp(c, "nslookup") || !kstrcmp(c, "dig")) cmd_nslookup(av, ac);
    else if (!kstrcmp(c, "wget") || !kstrcmp(c, "download")) cmd_wget(av, ac);
    else if (!kstrcmp(c, "browse") || !kstrcmp(c, "browser") || !kstrcmp(c, "web")) {
        open_app(A_BROWSER);
        if (ac > 1) br_go(av[1], 1);
    }
    else return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* Per-app dispatch                                                    */
/* ------------------------------------------------------------------ */
static void app_init(int a) {
    if (a == A_TERM) {
        tclear(); ilen = 0; iline[0] = 0; nhist = 0; hpos = 0;
        tputs("LeactedOS Terminal (640x480)\nType help for commands.\n");
    } else if (a == A_NOTE) {
        nlen = 0; nbuf[0] = 0; ndirty = 0; nmsg[0] = 0; kstrcpy(nname, "UNTITLED.TXT", FS_NAME);
    } else if (a == A_PAINT) {
        static int first = 1;
        if (first) { memset(canvas, 1, sizeof canvas); first = 0; }
        plastx = -1;
    }
    else if (a == A_SETTINGS) set_msg[0] = 0;
    else if (a == A_STORE) store_open();
    else if (a == A_ALPINST) ai_scan();
    else if (a == A_TASK) tsel = -1;
    else if (a == A_CALC) calc_reset();
    else if (a == A_BROWSER) br_open();
    else if (a == A_FILES) { if (fm_drive < 0 || (fm_drive != FM_RAM && !drv[fm_drive].present)) fm_pick_drive(fs_on_disk ? fs_drive : FM_RAM); else fm_refresh(); }
    else if (a == A_INSTALL) { if (inst_state != IS_RUN) inst_state = IS_IDLE; install_pick_default(); }
    else if (a >= A_EXT0) { if (xcall(a, EV_INIT, 0, 0, 0, 0)) xapp[a - A_EXT0].want_close = 1; }
}
static void app_draw(int a, int x, int y, int w, int h) {
    clip_set(x, y, w, h);
    rect(x, y, w, h, C_FACE);
    switch (a) {
    case A_TERM: term_draw(x, y, w, h); break;
    case A_NOTE: note_draw(x, y, w, h); break;
    case A_PAINT: paint_draw(x, y, w, h); break;
    case A_FILES: files_draw(x, y, w, h); break;
    case A_CLOCK: clock_draw(x, y, w, h); break;
    case A_ABOUT: about_draw(x, y, w, h); break;
    case A_INSTALL: install_draw(x, y, w, h); break;
    case A_SETTINGS: settings_draw(x, y, w, h); break;
    case A_TASK: task_draw(x, y, w, h); break;
    case A_CALC: calc_draw(x, y, w, h); break;
    case A_BROWSER: br_draw(x, y, w, h); break;
    case A_OPENWITH: ow_draw(x, y, w, h); break;
    case A_HEX: hex_draw(x, y, w, h); break;
    case A_IMG: img_draw(x, y, w, h); break;
    case A_SOUND: sound_draw(x, y, w, h); break;
    case A_STORE: store_draw(x, y, w, h); break;
    case A_ALPINST: alpinst_draw(x, y, w, h); break;
    default:
        if (a >= A_EXT0) { xdraw = 1; xox = x; xoy = y; xcall(a, EV_DRAW, 0, 0, 0, 0); xdraw = 0; }
    }
    clip_reset();
}
static void app_click(int a, int rx, int ry) {
    switch (a) {
    case A_NOTE: note_click(rx, ry); break;
    case A_PAINT: paint_click(rx, ry); paint_drag(rx, ry); break;
    case A_FILES: files_click(rx, ry); break;
    case A_ABOUT: about_click(rx, ry); break;
    case A_INSTALL: install_click(rx, ry); break;
    case A_SETTINGS: settings_click(rx, ry); break;
    case A_TASK: task_click(rx, ry); break;
    case A_CALC: calc_click(rx, ry); break;
    case A_BROWSER: br_click(rx, ry); break;
    case A_OPENWITH: ow_click(rx, ry); break;
    case A_HEX: hex_click(rx, ry); break;
    case A_SOUND: sound_click(rx, ry); break;
    case A_STORE: store_click(rx, ry); break;
    case A_ALPINST: alpinst_click(rx, ry); break;
    default: if (a >= A_EXT0) xcall(a, EV_CLICK, rx, ry, 0, 1);
    }
}
static void app_key(int a, int k) {
    if (a == A_TERM) term_key(k);
    else if (a == A_NOTE) note_key(k);
    else if (a == A_CALC) calc_key(k);
    else if (a == A_BROWSER) br_key(k);
    else if (a == A_FILES) files_key(k);
    else if (a == A_OPENWITH) ow_key(k);
    else if (a == A_HEX) hex_key(k);
    else if (a == A_SOUND) sound_key(k);
    else if (a == A_STORE) store_key(k);
    else if (a >= A_EXT0) xcall(a, EV_KEY, 0, 0, k, 0);
}

/* ------------------------------------------------------------------ */
/* Desktop, themes, panels, start menu                                 */
/* ------------------------------------------------------------------ */
#define UBAR_H 24            /* Unity top panel */
#define LAUNCH_W 52          /* Unity left launcher */
#define LAUNCH_SLOT 36
#define START_W 84
#define TB_X0 90
#define LAUNCH_TOP (UBAR_H + 52)
#define PANEL_H 28           /* LModern top panel */
#define DOCK_P 42            /* LModern dock: pitch of the icons */
#define DOCK_H 48
#define LM_APP_W 124         /* the Applications button */
#define LM_BX0 136           /* first window button in the panel */
static int dock_w(void) { return N_PIN * DOCK_P + 12; }
static int dock_x(void) { return (W - dock_w()) / 2; }
static int dock_y(void) { return H - DOCK_H - 6; }

static int area_x0, area_y0, area_y1;   /* usable desktop area for windows */
static int sm_x, sm_y;                  /* start menu / dash position */

static void wp_xp(void) {
    for (int y = 0; y < H; y++) {
        u32 sky = mix(RGB(30, 94, 214), RGB(176, 214, 250), y > 330 ? 330 : y, 330);
        for (int x = 0; x < W; x++) {
            int dx = x - 260;
            int hill = 335 + ((dx * dx) >> 9) / 2;
            if (hill > 470) hill = 470;
            u32 c = sky;
            if (y >= hill) c = mix(RGB(96, 176, 52), RGB(30, 110, 24), y - hill > 140 ? 140 : y - hill, 140);
            bgimg[y * W + x] = c;
        }
    }
}
static void wp_unity(void) {            /* aubergine with a warm glow */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            u32 c = mix(RGB(52, 10, 40), RGB(118, 36, 68), y, H - 1);
            int dx = x - 540, dy = y - 450, d2 = dx * dx + dy * dy;
            if (d2 < 90000) c = mix(c, RGB(244, 120, 44), ((90000 - d2) / 352) * 3 / 4, 255);
            dx = x - 90; dy = y - 60; d2 = dx * dx + dy * dy;
            if (d2 < 40000) c = mix(c, RGB(160, 70, 120), ((40000 - d2) / 157) / 3, 255);
            bgimg[y * W + x] = c;
        }
}
static void wp_kde(void) {              /* deep blue with a bright burst */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            u32 c = mix(RGB(8, 34, 104), RGB(72, 142, 216), y, H - 1);
            int dx = x - 470, dy = y - 110, d2 = dx * dx + dy * dy;
            if (d2 < 160000) c = mix(c, RGB(200, 230, 255), ((160000 - d2) / 628) / 2, 255);
            bgimg[y * W + x] = c;
        }
}
static void wp_lmodern(void) {          /* soft blue with large translucent circles (drawn with the smooth shapes) */
    for (int y = 0; y < H; y++) {
        u32 c = mix(RGB(38, 104, 180), RGB(126, 184, 232), y, H - 1);
        for (int x = 0; x < W; x++) back[y * W + x] = c;
    }
    clip_reset(); aa_alpha = 34;
    fill_circle_aa(W * 78 / 100, H * 30 / 100, H * 36 / 100, RGB(255, 255, 255));
    fill_circle_aa(W * 14 / 100, H * 88 / 100, H * 26 / 100, RGB(255, 255, 255));
    ring_circle_aa(W * 78 / 100, H * 30 / 100, H * 48 / 100, 3, RGB(255, 255, 255));
    ring_circle_aa(W * 14 / 100, H * 88 / 100, H * 36 / 100, 2, RGB(255, 255, 255));
    aa_alpha = 255;
    memcpy(bgimg, back, (size_t)W * H * 4);
}
static void build_wallpaper(void) {
    if (th_id == TH_LMODERN) { wp_lmodern(); return; }
    if (th_id == TH_UNITY) wp_unity();
    else if (th_id == TH_KDE) wp_kde();
    else wp_xp();
}

static void clamp_win(struct win *w) {
    if (w->y < area_y0) w->y = area_y0;
    if (w->y > area_y1 - 26) w->y = area_y1 - 26;
    if (w->x < area_x0 + 80 - w->w) w->x = area_x0 + 80 - w->w;
    if (w->x > W - 80) w->x = W - 80;
}

/* Start an app from a complete .lapp file in memory. Returns NULL or an error message. */
static const char *lapp_start(const u8 *file, u32 len, const char *fname, lapp_entry_fn native) {
    struct lapp_header h; const char *err = lapp_check(file, len, &h);
    if (err) return err;
    int big = (h.flags & LAPP_F_BIG) != 0;
    int s = 0; while (s < N_EXT && xapp[s].used) s++;
    if (s == N_EXT) return "Too many apps running (4 at most)";
    if (big) for (int k = 0; k < N_EXT; k++) if (xapp[k].used && xapp[k].big) return "A big app is already running (only one at a time)";
    u8 *mem = big ? app_big : app_mem[s];
    err = lapp_load(file, &h, mem, (u32)(uintptr_t)mem);
    if (err) return err;
    struct xapp *p = &xapp[s];
    memset(p, 0, sizeof *p);
    p->used = 1; p->big = big; p->mem = mem; p->entry = h.entry_off; p->native = native;
    kstrcpy(p->title, h.name[0] ? h.name : fname, sizeof p->title);
    int a = A_EXT0 + s; struct win *w = &wins[a];
    w->title = p->title; w->w = h.win_w + 6; w->h = h.win_h + 6 + TITLE_H;
    w->x = area_x0 + 30 + s * 26; w->y = area_y0 + 16 + s * 26;
    clamp_win(w);
    open_app(a);
    return NULL;
}
static const char *lapp_run_fref(const struct fref *f) {
    if (f->size > APP_FILE_MAX) return "App file is too big";
    u32 n = fref_load(f, app_tmp, APP_FILE_MAX);
    if (n != f->size) return "Could not read the app file";
    return lapp_start(app_tmp, n, f->name, 0);
}

static int start_open;
#define SM_W 200
#define SM_ITEM 24
#define SM_HEAD 30
#define SM_N (N_PIN + 5)
#define SM_H (SM_HEAD + SM_N * SM_ITEM + 6)

static void theme_apply(int id) {
    if (id < 0 || id >= N_THEMES) id = 0;
    th_id = id; th = &themes[id];
    if (id == TH_UNITY) { area_x0 = LAUNCH_W; area_y0 = UBAR_H; area_y1 = H; sm_x = LAUNCH_W; sm_y = UBAR_H; }
    else if (id == TH_LMODERN) { area_x0 = 0; area_y0 = PANEL_H; area_y1 = H - DOCK_H - 12; sm_x = 6; sm_y = PANEL_H + 2; }
    else { area_x0 = 0; area_y0 = 0; area_y1 = H - TB_H; sm_x = 2; sm_y = H - TB_H - SM_H; }
    start_open = 0;
    build_wallpaper();
    for (int a = 0; a < N_APPS; a++) clamp_win(&wins[a]);
}

static void set_mode(int idx) {
    if (idx < 0 || idx >= N_MODES) return;
    scr_mode = idx;
    int nw = scr_modes[idx][0], nh = scr_modes[idx][1];
#ifndef HOST
    vbe_write(4, 0);
    vbe_write(1, (u16)nw); vbe_write(2, (u16)nh); vbe_write(3, 32);
    vbe_write(6, (u16)nw); vbe_write(7, (u16)nh); vbe_write(8, 0); vbe_write(9, 0);
    vbe_write(4, 0x41);
#endif
    W = nw; H = nh;
    clip_reset();
    memset(back, 0, (size_t)W * H * 4);
    if (mx > W - 1) mx = W - 1;
    if (my > H - 1) my = H - 1;
    theme_apply(th_id);
    if (idx > 0) {                                           /* the Browser is the app that profits most from room: let it fill the screen */
        struct win *b = &wins[A_BROWSER];
        b->w = W - 40; b->h = H - 68; b->x = area_x0 + 20; b->y = area_y0 + 8;
        if (b->x + b->w > W) b->w = W - b->x - 8;
        if (b->y + b->h > area_y1) b->h = area_y1 - b->y - 8;
    } else { wins[A_BROWSER].w = 600; wins[A_BROWSER].h = 412; wins[A_BROWSER].x = 20; wins[A_BROWSER].y = 8; }
    for (int a = 0; a < N_APPS; a++) clamp_win(&wins[a]);
    if (cmd_mode) { tc_n = cmd_cols(); tr_n = cmd_rows(); }
}

static const char *icon_label[12] = { "Terminal", "Notepad", "Paint", "Files", "Clock", "About", "Install", "Settings", "Tasks", "Calc", "Browser", "Reboot" };
#define N_ICONS 12
static int icon_x(int i) { return area_x0 + 14 + (i / 4) * 84; }
static int icon_y(int i) { return area_y0 + 12 + (i % 4) * 82; }
static int icon_sel = -1;
static u32 icon_tick; static int icon_last = -1;

/* icon ids 0..8 are the app ids, 9 = reboot. 32x32 at x,y */
static void draw_icon(int i, int x, int y) {
    switch (i) {
    case 0: rect(x, y + 2, 32, 28, RGB(60, 60, 70)); rect(x + 2, y + 6, 28, 22, C_BLACK); draw_str(x + 5, y + 12, ">_", RGB(80, 255, 80)); break;
    case 1: rect(x + 4, y, 24, 32, C_LIGHT); rect(x + 4, y, 24, 5, RGB(60, 110, 220)); for (int k = 0; k < 4; k++) rect(x + 8, y + 10 + k * 5, 16, 1, C_DARK); break;
    case 2: fill_circle(x + 16, y + 16, 15, RGB(220, 190, 140)); fill_circle(x + 10, y + 11, 3, RGB(220, 30, 30)); fill_circle(x + 19, y + 9, 3, RGB(30, 90, 220)); fill_circle(x + 23, y + 17, 3, RGB(240, 210, 30)); fill_circle(x + 15, y + 22, 3, RGB(30, 170, 40)); break;
    case 3: rect(x, y + 8, 14, 5, RGB(230, 190, 60)); rect(x, y + 12, 32, 18, RGB(250, 210, 80)); rect(x, y + 12, 32, 2, RGB(255, 235, 140)); break;
    case 4: fill_circle(x + 16, y + 16, 15, C_DARK); fill_circle(x + 16, y + 16, 13, C_LIGHT); line(x + 16, y + 16, x + 16, y + 7, C_BLACK); line(x + 16, y + 16, x + 23, y + 18, C_BLACK); break;
    case 5: fill_circle(x + 16, y + 16, 15, RGB(40, 100, 220)); draw_str_s(x + 11, y + 9, "i", C_LIGHT, 2); break;
    case 6: rect(x, y + 6, 32, 20, RGB(150, 150, 160)); rect(x + 3, y + 18, 26, 4, RGB(60, 60, 70)); rect(x + 24, y + 11, 5, 3, RGB(60, 230, 60)); break;
    case 7:  /* settings: gear */
        for (int k = 0; k < 8; k++) {
            int tx = x + 16 + sin60[k * 7 % 60] * 13 / 256, ty = y + 16 - sin60[(k * 7 + 15) % 60] * 13 / 256;
            rect(tx - 3, ty - 3, 6, 6, RGB(120, 126, 140));
        }
        fill_circle(x + 16, y + 16, 11, RGB(140, 146, 160)); fill_circle(x + 16, y + 16, 5, RGB(236, 233, 216)); break;
    case 8:  /* task manager: window with bars */
        rect(x, y + 2, 32, 28, C_LIGHT); frame(x, y + 2, 32, 28, C_DARK); rect(x + 1, y + 3, 30, 4, RGB(60, 110, 220));
        rect(x + 5, y + 20, 5, 7, RGB(60, 170, 70)); rect(x + 13, y + 14, 5, 13, RGB(60, 170, 70)); rect(x + 21, y + 17, 5, 10, RGB(220, 160, 40)); break;
    case 9:  /* calculator */
        rect(x + 3, y, 26, 32, RGB(120, 128, 142)); rect(x + 5, y + 3, 22, 8, RGB(150, 220, 150));
        for (int k = 0; k < 9; k++) { rect(x + 6 + (k % 3) * 7, y + 14 + (k / 3) * 6, 5, 4, k == 8 ? RGB(60, 130, 245) : RGB(225, 228, 235)); }
        break;
    case 10:  /* browser: globe */
        fill_circle(x + 16, y + 16, 15, RGB(40, 110, 220)); fill_circle(x + 11, y + 12, 5, RGB(70, 170, 80)); fill_circle(x + 21, y + 21, 6, RGB(70, 170, 80));
        fill_circle(x + 22, y + 9, 3, RGB(70, 170, 80)); rect(x + 3, y + 15, 26, 1, RGB(200, 225, 255)); rect(x + 15, y + 2, 1, 28, RGB(200, 225, 255)); break;
    case 12:  /* sound: speaker with waves */
        rect(x + 3, y + 11, 8, 10, RGB(90, 96, 110)); rect(x + 9, y + 7, 4, 18, RGB(90, 96, 110)); rect(x + 13, y + 4, 3, 24, RGB(120, 128, 146));
        for (int k = 1; k <= 3; k++) { int r = 4 + k * 4; for (int a = -35; a <= 35; a += 5) { int px = x + 16 + r * (100 - a * a / 14) / 100, py = y + 16 + r * a / 40; pset(px, py, RGB(60, 150, 235)); pset(px + 1, py, RGB(60, 150, 235)); } }
        break;
    case 13:  /* app store: shopping bag */
        rect(x + 4, y + 10, 24, 20, RGB(240, 140, 30)); rect(x + 4, y + 10, 24, 3, RGB(255, 190, 90));
        for (int k = 0; k < 2; k++) { rect(x + 10 + k * 8, y + 3, 2, 9, RGB(110, 70, 20)); } rect(x + 10, y + 3, 10, 2, RGB(110, 70, 20));
        fill_circle(x + 16, y + 21, 5, RGB(255, 235, 200)); break;
    case 11: fill_circle(x + 16, y + 16, 15, RGB(210, 60, 30)); fill_circle(x + 16, y + 16, 8, RGB(255, 255, 255)); fill_circle(x + 16, y + 16, 6, RGB(210, 60, 30)); rect(x + 14, y + 3, 4, 14, C_LIGHT); break;
    }
}
/* ---- the Desktop folder: its files, folders and shortcuts are shown as desktop icons ---- */
static int desk_n, desk_slot[16], desk_focus, desk_arm = -1;
static char desk_msg[72]; static u32 desk_msg_t;
static void desk_flash(const char *m) { kstrcpy(desk_msg, m, sizeof desk_msg); desk_msg_t = ticks + 400; }
static int desk_cap(void) { int cols = (W - area_x0 - 14) / 84 - 3; if (cols < 0) cols = 0; return cols * 4 > 16 ? 16 : cols * 4; }
static int desk_less(int a, int b) {
    if (fs_isdir(a) != fs_isdir(b)) return fs_isdir(a);
    return kstrcmp(fsdir[a].name, fsdir[b].name) < 0;
}
static void desk_scan(void) {
    int all[FS_MAX], n = 0, f = user_sub("Desktop", 0);
    desk_n = 0;
    if (f < 0) return;
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used && fs_par(i) == f + 1) {
        int j = n++;
        while (j > 0 && desk_less(i, all[j - 1])) { all[j] = all[j - 1]; j--; }
        all[j] = i;
    }
    int cap = desk_cap();
    for (int i = 0; i < n && i < cap; i++) desk_slot[desk_n++] = all[i];
}
static void draw_page_icon(int x, int y, u32 accent) {
    rect(x + 5, y, 22, 31, C_LIGHT); frame(x + 5, y, 22, 31, C_DARK);
    rect(x + 20, y + 1, 6, 6, RGB(205, 208, 216)); line(x + 20, y + 1, x + 20, y + 7, C_DARK); line(x + 20, y + 7, x + 26, y + 7, C_DARK);
    for (int k = 0; k < 4; k++) rect(x + 9, y + 12 + k * 4, 14, 2, k == 0 ? accent : RGB(190, 194, 204));
}
static void draw_item_icon(int s, int x, int y) {          /* the icon of a plain file or folder */
    if (fs_isdir(s)) { draw_icon(3, x, y); return; }
    int r = ow_recommend(fsdir[s].name);
    if (r == 0) draw_icon(1, x, y);
    else if (r == 4) draw_icon(12, x, y);
    else if (r == 1) { rect(x + 2, y + 4, 28, 24, C_LIGHT); frame(x + 2, y + 4, 28, 24, C_DARK); rect(x + 4, y + 6, 24, 20, RGB(120, 190, 240)); fill_circle(x + 22, y + 11, 3, RGB(250, 220, 80)); rect(x + 4, y + 20, 24, 6, RGB(70, 160, 80)); }
    else if (r == 3) draw_icon(6, x, y);
    else draw_page_icon(x, y, RGB(100, 140, 230));
}
static void draw_desk_icon(int s, int x, int y) {
    if (!is_lnk(s)) { draw_item_icon(s, x, y); return; }
    int ref, k = lnk_info(s, &ref);
    if (k == 1) { if (ref <= 10) draw_icon(ref, x, y); else if (ref == A_SOUND) draw_icon(12, x, y); else if (ref == A_STORE) draw_icon(13, x, y); else draw_icon(7, x, y); }
    else if (k == 2) draw_item_icon(ref, x, y);
    else { draw_page_icon(x, y, RGB(210, 50, 40)); line(x + 8, y + 12, x + 24, y + 28, RGB(210, 50, 40)); line(x + 24, y + 12, x + 8, y + 28, RGB(210, 50, 40)); }
    rect(x, y + 20, 12, 12, C_LIGHT); frame(x, y + 20, 12, 12, C_DARK);       /* the little arrow of a shortcut */
    line(x + 3, y + 28, x + 8, y + 23, RGB(30, 90, 220)); line(x + 4, y + 28, x + 9, y + 23, RGB(30, 90, 220));
    rect(x + 4, y + 23, 6, 2, RGB(30, 90, 220)); rect(x + 8, y + 23, 2, 5, RGB(30, 90, 220));
}
static void desk_label(int s, char *out, int max) {
    char n[FS_NAME]; kstrcpy(n, fsdir[s].name, sizeof n);
    int l = slen(n);
    if (is_lnk(s) && l > 4) n[l - 4] = 0;
    if (slen(n) > 10) { n[9] = '~'; n[10] = 0; }
    kstrcpy(out, n, max);
}
static void desk_open_item(int s) {
    if (fs_isdir(s)) { fm_goto(s); return; }
    struct fref f; f.kind = 1; f.drive = fs_on_disk ? fs_drive : FM_RAM; f.cluster = (u32)s; f.size = fsdir[s].size;
    kstrcpy(f.name, fsdir[s].name, sizeof f.name);
    int r = ow_recommend(f.name);
    if (r == 0) note_open_slot(s);
    else if (r == 1) img_open(&f);
    else if (r == 4) sound_play_fref(&f);
    else openwith_show(&f);
}
static void desk_open(int s) {
    if (!is_lnk(s)) { desk_open_item(s); return; }
    int ref, k = lnk_info(s, &ref);
    if (k == 1) { open_app(ref); raise_app(ref); }
    else if (k == 2) desk_open_item(ref);
    else desk_flash("This shortcut points to something that no longer exists.");
}
static void desk_delete(int s) {
    if (fs_issys(s)) { desk_flash("System files cannot be deleted from the desktop."); return; }
    if (fs_isdir(s) && fs_has_children(s) && desk_arm != s) { desk_arm = s; desk_flash("That folder has files in it. Delete it again to remove everything."); return; }
    desk_arm = -1;
    int r = fs_isdir(s) ? fs_delete_tree(s) : fs_delete(s);
    desk_flash(r < 0 ? "Disk error while deleting." : "Deleted."); icon_sel = -1;
}
static void desk_paste(void) {
    int d = user_sub("Desktop", 1), ns;
    if (d < 0) { desk_flash("Could not find or make the Desktop folder."); return; }
    desk_flash(clip_paste(d + 1, &ns));
}
static void desk_new(int dir) {
    int d = user_sub("Desktop", 1);
    if (d < 0) { desk_flash("Could not find or make the Desktop folder."); return; }
    char nm[FS_NAME];
    if (fs_unique(d + 1, dir ? "New folder" : "NEW.TXT", nm) < 0) { desk_flash("Too many items with that name."); return; }
    int i = dir ? fs_mkdir(d + 1, nm) : fs_create_in(d + 1, nm);
    if (i < 0) { desk_flash("LeactedFS is full."); return; }
    if (dir) { if (fs_on_disk) fs_flush_dir(); } else fs_store(i, "", 0);
    desk_flash(dir ? "Folder created. Rename it with: mv" : "Text file created.");
}
static void desk_key(int k) {
    desk_scan();
    int s = (icon_sel >= N_ICONS && icon_sel - N_ICONS < desk_n) ? desk_slot[icon_sel - N_ICONS] : -1;
    if (k == 22) { desk_paste(); return; }                                    /* ctrl+V */
    if (s < 0) return;
    if (k == 3 || k == 24) {                                                  /* ctrl+C / ctrl+X */
        if (fs_tree_has_sys(s)) { desk_flash("System files cannot be copied or moved."); return; }
        clip.kind = 1; clip.cut = k == 24; clip.slot = s; desk_flash(k == 24 ? "Cut. Paste it in a folder." : "Copied. Paste it in a folder.");
    } else if (k == K_DEL) desk_delete(s);
    else if (k == '\n') desk_open(s);
}

/* ---- right-click menu ---- */
enum { CA_OPEN, CA_COPY, CA_CUT, CA_DELETE, CA_PASTE, CA_NEWDIR, CA_NEWTXT, CA_FOLDER, CA_TODESK };
static const char *ca_label[] = { "Open", "Copy", "Cut", "Delete", "Paste", "New folder", "New text file", "Open Desktop folder", "Add to desktop" };
#define CTX_W 170
#define CTX_ITEM 18
static int ctx_on, ctx_x, ctx_y, ctx_n, ctx_act[6], ctx_arg;
static void ctx_show(int x, int y, const int *acts, int n, int arg) {
    ctx_n = n; ctx_arg = arg;
    for (int i = 0; i < n; i++) ctx_act[i] = acts[i];
    ctx_x = x + CTX_W > W ? W - CTX_W : x; ctx_y = y + n * CTX_ITEM + 4 > H ? H - n * CTX_ITEM - 4 : y; ctx_on = 1;
}
static int ctx_enabled(int a) { return a != CA_PASTE || clip.kind != 0; }
static int ctx_hit(int x, int y) {
    if (!ctx_on || !inrect(x, y, ctx_x, ctx_y, CTX_W, ctx_n * CTX_ITEM + 4)) return -1;
    int i = (y - ctx_y - 2) / CTX_ITEM;
    return i >= 0 && i < ctx_n ? i : -1;
}
static void ctx_run(int i) {
    int a = ctx_act[i];
    if (!ctx_enabled(a)) return;
    desk_scan();
    switch (a) {
    case CA_OPEN: desk_open(ctx_arg); break;
    case CA_COPY: case CA_CUT:
        if (fs_tree_has_sys(ctx_arg)) { desk_flash("System files cannot be copied or moved."); break; }
        clip.kind = 1; clip.cut = a == CA_CUT; clip.slot = ctx_arg; desk_flash(a == CA_CUT ? "Cut. Paste it in a folder." : "Copied. Paste it in a folder."); break;
    case CA_DELETE: desk_delete(ctx_arg); break;
    case CA_PASTE: desk_paste(); break;
    case CA_NEWDIR: desk_new(1); break;
    case CA_NEWTXT: desk_new(0); break;
    case CA_FOLDER: { int d = user_sub("Desktop", 1); if (d >= 0) fm_goto(d); break; }
    case CA_TODESK: {
        char m[72]; int app = ctx_arg;
        lnk_create(app_names[app], "app", app_names[app], m, sizeof m); desk_flash(m); start_open = 0; break;
    }
    }
}
static void ctx_draw(void) {
    if (!ctx_on) return;
    rect(ctx_x + 2, ctx_y + 2, CTX_W, ctx_n * CTX_ITEM + 4, RGB(60, 60, 60));
    rect(ctx_x, ctx_y, CTX_W, ctx_n * CTX_ITEM + 4, th->menu_bg); frame(ctx_x, ctx_y, CTX_W, ctx_n * CTX_ITEM + 4, th->menu_edge);
    for (int i = 0; i < ctx_n; i++) {
        int iy = ctx_y + 2 + i * CTX_ITEM, ok = ctx_enabled(ctx_act[i]);
        int hot = ok && inrect(mx, my, ctx_x, iy, CTX_W, CTX_ITEM);
        if (hot) rect(ctx_x + 2, iy, CTX_W - 4, CTX_ITEM, th->menu_hl);
        draw_str(ctx_x + 12, iy + 5, ca_label[ctx_act[i]], !ok ? RGB(150, 150, 150) : hot ? th->menu_hl_fg : th->menu_fg);
    }
}
static void on_rpress(int x, int y) {
    ctx_on = 0;
    if (start_open && inrect(x, y, sm_x, sm_y + SM_HEAD, SM_W, SM_N * SM_ITEM)) {
        int i = (y - sm_y - SM_HEAD) / SM_ITEM;
        if (i <= N_PIN + 1) { static const int acts[1] = { CA_TODESK }; ctx_show(x, y, acts, 1, i == N_PIN ? A_SOUND : i == N_PIN + 1 ? A_STORE : i); }
        return;
    }
    start_open = 0;
    for (int i = nz - 1; i >= 0; i--) { struct win *w = &wins[zo[i]]; if (!w->min && inrect(x, y, w->x, w->y, w->w, w->h)) return; }
    if (th_id == TH_UNITY ? (y < UBAR_H || x < LAUNCH_W) : th_id == TH_LMODERN ? (y < PANEL_H || inrect(x, y, dock_x(), dock_y(), dock_w(), DOCK_H)) : y >= H - TB_H) return;
    desk_focus = 1; desk_scan();
    if (show_icons) for (int i = 0; i < N_ICONS + desk_n; i++) if (inrect(x, y, icon_x(i), icon_y(i), 64, 56)) {
        if (i < N_ICONS) return;
        icon_sel = i;
        static const int acts[4] = { CA_OPEN, CA_COPY, CA_CUT, CA_DELETE };
        ctx_show(x, y, acts, 4, desk_slot[i - N_ICONS]);
        return;
    }
    static const int acts[4] = { CA_PASTE, CA_NEWDIR, CA_NEWTXT, CA_FOLDER };
    icon_sel = -1; ctx_show(x, y, acts, 4, 0);
}
static void draw_desktop(void) {
    memcpy(back, bgimg, sizeof back);
    if (!show_icons) return;
    desk_scan();
    if (icon_sel >= N_ICONS + desk_n) icon_sel = -1;
    for (int i = 0; i < N_ICONS + desk_n; i++) {
        int ix = icon_x(i), iy = icon_y(i);
        char lb[16];
        if (i < N_ICONS) { draw_icon(i, ix + 16, iy); kstrcpy(lb, icon_label[i], sizeof lb); }
        else { draw_desk_icon(desk_slot[i - N_ICONS], ix + 16, iy); desk_label(desk_slot[i - N_ICONS], lb, sizeof lb); }
        int tw = slen(lb) * 8, tx = ix + 32 - tw / 2, ty = iy + 38;
        if (i == icon_sel) rect(tx - 2, ty - 2, tw + 4, 12, th_id == TH_UNITY ? RGB(221, 72, 20) : RGB(49, 106, 197));
        draw_str(tx + 1, ty + 1, lb, C_BLACK);
        draw_str(tx, ty, lb, C_LIGHT);
    }
    if (desk_msg[0] && ticks < desk_msg_t) { int ty = area_y1 - 16, tx = area_x0 + 10; draw_str(tx + 1, ty + 1, desk_msg, C_BLACK); draw_str(tx, ty, desk_msg, C_LIGHT); }
}

/* ---- window decoration ---- */
static void close_rect(int a, int *x, int *y, int *w, int *h) {
    struct win *wn = &wins[a];
    if (th_id == TH_UNITY) { *x = wn->x + 9; *y = wn->y + 7; *w = 16; *h = 16; }
    else { *x = wn->x + wn->w - 24; *y = wn->y + 6; *w = 18; *h = 18; }
}
static void min_rect(int a, int *x, int *y, int *w, int *h) {
    struct win *wn = &wins[a];
    if (th_id == TH_UNITY) { *x = wn->x + 29; *y = wn->y + 7; *w = 16; *h = 16; }
    else { *x = wn->x + wn->w - 46; *y = wn->y + 6; *w = 18; *h = 18; }
}
static void lm_window(int a, int focus) {              /* LModern: flat, rounded, light */
    struct win *w = &wins[a];
    rrect_aa(w->x, w->y, w->w, w->h, 7, 0, focus ? th->frame_a : th->frame_i);
    rrect_aa(w->x + 1, w->y + 1, w->w - 2, w->h - 2, 6, 0, th->face);
    u32 t1 = focus ? th->ta1 : th->ti1, t2 = focus ? th->ta2 : th->ti2;
    rrect_aa(w->x + 1, w->y + 1, w->w - 2, 14, 6, 0, t1);
    gradient_v(w->x + 1, w->y + 8, w->w - 2, TITLE_H - 6, t1, t2);
    rect(w->x + 1, w->y + TITLE_H + 2, w->w - 2, 1, focus ? RGB(196, 200, 207) : RGB(218, 220, 224));
    draw_str(w->x + 10, w->y + 11, w->title, focus ? th->txt_a : th->txt_i);
    int bx, by, bw, bh;
    close_rect(a, &bx, &by, &bw, &bh);
    fill_circle_aa(bx + 9, by + 8, 7, focus ? RGB(224, 86, 76) : RGB(190, 194, 200));
    line_aa(bx + 6, by + 5, bx + 12, by + 11, C_LIGHT); line_aa(bx + 12, by + 5, bx + 6, by + 11, C_LIGHT);
    if (!(a >= N_PIN && a < A_EXT0)) {                   /* helper windows cannot be minimised */
        min_rect(a, &bx, &by, &bw, &bh);
        fill_circle_aa(bx + 9, by + 8, 7, focus ? RGB(150, 160, 172) : RGB(190, 194, 200));
        rect(bx + 5, by + 8, 8, 2, C_LIGHT);
    }
    app_draw(a, CX(a), CY(a), CW(a), CH(a));
}
static void draw_window(int a) {
    struct win *w = &wins[a];
    int focus = top_app() == a;
    if (th_id == TH_LMODERN) { lm_window(a, focus); return; }
    rect(w->x, w->y, w->w, w->h, focus ? th->frame_a : th->frame_i);
    gradient_v(w->x + 3, w->y + 3, w->w - 6, TITLE_H, focus ? th->ta1 : th->ti1, focus ? th->ta2 : th->ti2);
    u32 tc = focus ? th->txt_a : th->txt_i;
    int bx, by, bw, bh;
    close_rect(a, &bx, &by, &bw, &bh);
    if (th_id == TH_UNITY) {
        draw_str(w->x + 54, w->y + 11, w->title, tc);
        fill_circle_aa(bx + 8, by + 8, 7, focus ? RGB(221, 72, 20) : RGB(110, 108, 100));
        line(bx + 5, by + 5, bx + 11, by + 11, C_LIGHT); line(bx + 11, by + 5, bx + 5, by + 11, C_LIGHT);
        min_rect(a, &bx, &by, &bw, &bh);
        fill_circle_aa(bx + 8, by + 8, 7, RGB(110, 108, 100));
        rect(bx + 4, by + 9, 8, 2, C_LIGHT);
    } else if (th_id == TH_KDE) {
        draw_str(w->x + 9, w->y + 11, w->title, tc);
        rect(bx, by, bw, bh, RGB(228, 232, 240)); frame(bx, by, bw, bh, th->frame_a);
        line(bx + 5, by + 5, bx + 12, by + 12, RGB(150, 30, 30)); line(bx + 12, by + 5, bx + 5, by + 12, RGB(150, 30, 30));
        line(bx + 6, by + 5, bx + 13, by + 12, RGB(150, 30, 30)); line(bx + 13, by + 5, bx + 6, by + 12, RGB(150, 30, 30));
        min_rect(a, &bx, &by, &bw, &bh);
        rect(bx, by, bw, bh, RGB(228, 232, 240)); frame(bx, by, bw, bh, th->frame_a);
        rect(bx + 4, by + 11, 9, 3, RGB(40, 60, 110));
    } else {
        draw_str(w->x + 9, w->y + 11, w->title, tc);
        rect(bx, by, bw, bh, RGB(217, 83, 58)); frame(bx, by, bw, bh, C_LIGHT);
        line(bx + 5, by + 5, bx + 12, by + 12, C_LIGHT); line(bx + 12, by + 5, bx + 5, by + 12, C_LIGHT);
        line(bx + 6, by + 5, bx + 13, by + 12, C_LIGHT); line(bx + 13, by + 5, bx + 6, by + 12, C_LIGHT);
        min_rect(a, &bx, &by, &bw, &bh);
        rect(bx, by, bw, bh, RGB(50, 110, 230)); frame(bx, by, bw, bh, C_LIGHT);
        rect(bx + 4, by + 11, 8, 3, C_LIGHT);
    }
    if (a >= N_PIN && a < A_EXT0) {      /* helper windows cannot be minimised */
        u32 c1 = focus ? th->ta1 : th->ti1, c2 = focus ? th->ta2 : th->ti2;
        min_rect(a, &bx, &by, &bw, &bh);
        for (int j = 0; j < bh; j++) rect(bx, by + j, bw, 1, mix(c1, c2, by + j - (w->y + 3), TITLE_H - 1));
    }
    app_draw(a, CX(a), CY(a), CW(a), CH(a));
}

/* ---- panels ---- */
static struct rtc cached_rtc; static u32 rtc_tick = 0xFFFFFFFF;
static int tb_count(void) { int n = 0; for (int a = 0; a < N_APPS; a++) n += wins[a].open ? 1 : 0; return n; }
static int tb_bw(void) {
    int n = tb_count(), avail = W - TB_X0 - 70;
    if (n <= 0) return 104;
    int bw = avail / n - 4;
    return bw > 104 ? 104 : bw;
}
static void clock_refresh(void) {
    if (rtc_tick == 0xFFFFFFFF || ticks - rtc_tick >= 100) { rtc_read(&cached_rtc); rtc_tick = ticks; }
}
static void bar_title(const char *t, int bw, char *out) {
    int n = bw / 8 - 1; if (n > 20) n = 20;
    kstrcpy(out, t, n > 1 ? n : 2);
}
static void bar_xp(void) {
    gradient_v(0, H - TB_H, W, TB_H, RGB(60, 130, 245), RGB(30, 88, 220));
    rect(0, H - TB_H, W, 1, RGB(120, 170, 255));
    gradient_v(0, H - TB_H, START_W, TB_H, RGB(74, 170, 74), RGB(44, 130, 44));
    rect(0, H - TB_H, START_W, 1, RGB(140, 220, 140));
    rect(2, H - TB_H + 2, 32, 24, C_LIGHT);
    blit_argb(4, H - TB_H + 3, logoflag_W, logoflag_H, logoflag);
    draw_str(40, H - TB_H + 10, "start", C_LIGHT);
    int bx = TB_X0, bw = tb_bw();
    for (int a = 0; a < N_APPS; a++) {
        if (!wins[a].open) continue;
        int active = top_app() == a;
        gradient_v(bx, H - TB_H + 3, bw, TB_H - 6, active ? RGB(30, 80, 190) : RGB(70, 140, 250), active ? RGB(40, 100, 220) : RGB(50, 110, 235));
        frame(bx, H - TB_H + 3, bw, TB_H - 6, RGB(20, 60, 160));
        char b[24]; bar_title(wins[a].title, bw, b);
        draw_str(bx + 6, H - TB_H + 10, b, C_LIGHT);
        bx += bw + 4;
    }
    clock_refresh();
    rect(W - 64, H - TB_H, 64, TB_H, RGB(22, 120, 232));
    drawf(W - 52, H - TB_H + 10, C_LIGHT, "%02d:%02d", cached_rtc.h, cached_rtc.m);
}
static void bar_kde(void) {
    gradient_v(0, H - TB_H, W, TB_H, RGB(214, 220, 232), RGB(158, 168, 190));
    rect(0, H - TB_H, W, 1, C_LIGHT);
    gradient_v(0, H - TB_H, START_W, TB_H, RGB(100, 150, 218), RGB(52, 102, 182));
    rect(START_W, H - TB_H, 1, TB_H, RGB(60, 96, 160));
    fill_circle_aa(16, H - TB_H / 2, 10, C_LIGHT);
    draw_str(12, H - TB_H / 2 - 4, "K", RGB(40, 90, 180));
    draw_str(34, H - TB_H + 10, "Menu", C_LIGHT);
    int bx = TB_X0, bw = tb_bw();
    for (int a = 0; a < N_APPS; a++) {
        if (!wins[a].open) continue;
        int active = top_app() == a;
        if (active) { rect(bx, H - TB_H + 3, bw, TB_H - 6, RGB(190, 202, 226)); frame(bx, H - TB_H + 3, bw, TB_H - 6, RGB(60, 96, 160)); }
        else bevel(bx, H - TB_H + 3, bw, TB_H - 6, 0);
        char b[24]; bar_title(wins[a].title, bw, b);
        draw_str(bx + 6, H - TB_H + 10, b, RGB(20, 24, 40));
        bx += bw + 4;
    }
    clock_refresh();
    bevel(W - 64, H - TB_H + 3, 62, TB_H - 6, 1);
    drawf(W - 52, H - TB_H + 10, RGB(20, 24, 40), "%02d:%02d", cached_rtc.h, cached_rtc.m);
}
static void bar_unity(void) {
    /* left launcher */
    rect(0, UBAR_H, LAUNCH_W, H - UBAR_H, RGB(48, 42, 40));
    rect(LAUNCH_W - 1, UBAR_H, 1, H - UBAR_H, RGB(24, 18, 20));
    gradient_v(0, UBAR_H, LAUNCH_W - 1, 52, RGB(240, 110, 50), RGB(200, 60, 20));
    fill_circle_aa(25, UBAR_H + 26, 15, C_LIGHT);
    fill_circle(25, UBAR_H + 26, 10, RGB(220, 80, 30));
    fill_circle(25, UBAR_H + 26, 5, C_LIGHT);
    for (int i = 0; i < N_PIN; i++) {
        int ty = LAUNCH_TOP + i * LAUNCH_SLOT;
        if (wins[i].open) {
            rect(2, ty + 1, LAUNCH_W - 4, LAUNCH_SLOT - 2, top_app() == i ? RGB(100, 92, 86) : RGB(72, 66, 62));
            rect(0, ty + 14, 3, 10, C_LIGHT);
        }
        draw_icon(i, 10, ty + 4);
    }
    /* top panel */
    gradient_v(0, 0, W, UBAR_H, RGB(70, 69, 65), RGB(40, 39, 36));
    rect(0, UBAR_H - 1, W, 1, RGB(20, 18, 16));
    int a = top_app();
    draw_str(LAUNCH_W + 10, 8, a >= 0 ? wins[a].title : "LeactedOS", RGB(235, 232, 226));
    clock_refresh();
    drawf(W - 52, 8, RGB(235, 232, 226), "%02d:%02d", cached_rtc.h, cached_rtc.m);
    rect(W - 66, 6, 6, 12, RGB(190, 186, 178)); rect(W - 74, 10, 4, 8, RGB(190, 186, 178));
}
static int lm_bw(void) {
    int n = tb_count(), avail = W - LM_BX0 - 92;
    if (n <= 0) return 120;
    int bw = avail / n - 4;
    return bw > 120 ? 120 : bw;
}
static void bar_lmodern(void) {
    /* top panel */
    rect(0, 0, W, PANEL_H, RGB(247, 247, 248));
    rect(0, PANEL_H - 1, W, 1, RGB(200, 204, 210));
    int hot = inrect(mx, my, 0, 0, LM_APP_W + 6, PANEL_H) || start_open;
    rrect_aa(6, 3, LM_APP_W, PANEL_H - 7, 9, 0, hot ? RGB(214, 228, 246) : RGB(236, 238, 241));
    fill_circle_aa(20, PANEL_H / 2 - 1, 7, RGB(82, 148, 226));
    fill_circle_aa(20, PANEL_H / 2 - 1, 3, RGB(255, 255, 255));
    draw_str(34, 9, "Applications", RGB(46, 52, 54));
    int bx = LM_BX0, bw = lm_bw();
    for (int a = 0; a < N_APPS; a++) {
        if (!wins[a].open) continue;
        int active = top_app() == a && !wins[a].min, over = inrect(mx, my, bx, 3, bw, PANEL_H - 7);
        rrect_aa(bx, 3, bw, PANEL_H - 7, 9, 0, active ? RGB(206, 224, 246) : over ? RGB(232, 234, 238) : RGB(240, 241, 243));
        if (active) rrect_aa(bx, 3, bw, PANEL_H - 7, 9, 1, RGB(120, 170, 232));
        char b[24]; bar_title(wins[a].title, bw, b);
        draw_str(bx + 10, 9, b, wins[a].min ? RGB(130, 136, 144) : RGB(46, 52, 54));
        bx += bw + 4;
    }
    clock_refresh();
    drawf(W - 52, 9, RGB(46, 52, 54), "%02d:%02d", cached_rtc.h, cached_rtc.m);
    fill_circle_aa(W - 66, PANEL_H / 2 - 1, 4, net_ip ? RGB(70, 170, 90) : RGB(170, 174, 180));
    fill_circle_aa(W - 80, PANEL_H / 2 - 1, 4, au_mute ? RGB(200, 90, 80) : RGB(82, 148, 226));
    /* the dock */
    int dx = dock_x(), dy = dock_y(), dw = dock_w();
    aa_alpha = 215; rrect_aa(dx, dy, dw, DOCK_H, 14, 0, RGB(255, 255, 255)); aa_alpha = 255;
    rrect_aa(dx, dy, dw, DOCK_H, 14, 1, RGB(190, 196, 204));
    for (int i = 0; i < N_PIN; i++) {
        int ix = dx + 6 + i * DOCK_P;
        int over = inrect(mx, my, ix, dy + 2, DOCK_P, DOCK_H - 4);
        if (over || (wins[i].open && top_app() == i)) { aa_alpha = over ? 90 : 60; rrect_aa(ix + 1, dy + 4, DOCK_P - 2, DOCK_H - 8, 9, 0, RGB(82, 148, 226)); aa_alpha = 255; }
        draw_icon(i, ix + (DOCK_P - 32) / 2, dy + 5 - (over ? 2 : 0));
        if (wins[i].open) fill_circle_aa(ix + DOCK_P / 2, dy + DOCK_H - 5, 2, RGB(82, 148, 226));
    }
}
static void draw_bar(void) {
    if (th_id == TH_LMODERN) bar_lmodern();
    else if (th_id == TH_UNITY) bar_unity();
    else if (th_id == TH_KDE) bar_kde();
    else bar_xp();
}

static void startmenu_lmodern(void) {
    static const u32 bc[N_PIN] = { RGB(60, 60, 70), RGB(60, 110, 220), RGB(220, 60, 50), RGB(240, 200, 60), RGB(120, 120, 130),
                                    RGB(40, 100, 220), RGB(80, 160, 80), RGB(140, 146, 160), RGB(60, 170, 70), RGB(90, 100, 120), RGB(40, 110, 220) };
    rrect_aa(sm_x, sm_y, SM_W, SM_H, 9, 0, RGB(250, 250, 250)); rrect_aa(sm_x, sm_y, SM_W, SM_H, 9, 1, th->menu_edge);
    draw_str(sm_x + 14, sm_y + 12, "Applications", RGB(120, 126, 134));
    rect(sm_x + 10, sm_y + SM_HEAD - 3, SM_W - 20, 1, RGB(226, 229, 233));
    for (int i = 0; i < SM_N; i++) {
        int iy = sm_y + SM_HEAD + i * SM_ITEM;
        const char *t = i < N_PIN ? app_names[i] : i == N_PIN ? "Sound" : i == N_PIN + 1 ? "App Store" : i == N_PIN + 2 ? "LeactedOS Alpine" : i == N_PIN + 3 ? "Restart" : "Shut Down";
        if (i == N_PIN + 3) rect(sm_x + 10, iy - 1, SM_W - 20, 1, RGB(226, 229, 233));
        int hot = inrect(mx, my, sm_x, iy, SM_W, SM_ITEM);
        if (hot) rrect_aa(sm_x + 4, iy + 1, SM_W - 8, SM_ITEM - 2, 6, 0, th->menu_hl);
        u32 ic = i < N_PIN ? bc[i] : i == N_PIN ? RGB(150, 70, 200) : i == N_PIN + 1 ? RGB(240, 140, 30) : i == N_PIN + 2 ? RGB(13, 89, 127) : i == N_PIN + 3 ? RGB(90, 160, 220) : RGB(210, 70, 60);
        fill_circle_aa(sm_x + 20, iy + SM_ITEM / 2, 5, ic);
        draw_str(sm_x + 34, iy + 8, t, hot ? th->menu_hl_fg : th->menu_fg);
    }
}
static void draw_startmenu(void) {
    if (th_id == TH_LMODERN) { startmenu_lmodern(); return; }
    rect(sm_x, sm_y, SM_W, SM_H, th->menu_bg); frame(sm_x, sm_y, SM_W, SM_H, th->menu_edge);
    gradient_v(sm_x + 1, sm_y + 1, SM_W - 2, SM_HEAD - 1, th->menu_h1, th->menu_h2);
    rect(sm_x + 6, sm_y + 3, 32, 24, C_LIGHT);
    blit_argb(sm_x + 8, sm_y + 4, logoflag_W, logoflag_H, logoflag);
    draw_str(sm_x + 46, sm_y + 11, th->menu_title, C_LIGHT);
    static const u32 bc[N_PIN] = { RGB(60, 60, 70), RGB(60, 110, 220), RGB(220, 60, 50), RGB(240, 200, 60), RGB(120, 120, 130),
                                    RGB(40, 100, 220), RGB(80, 160, 80), RGB(140, 146, 160), RGB(60, 170, 70), RGB(90, 100, 120), RGB(40, 110, 220) };
    for (int i = 0; i < SM_N; i++) {
        int iy = sm_y + SM_HEAD + i * SM_ITEM;
        const char *t = i < N_PIN ? app_names[i] : i == N_PIN ? "Sound" : i == N_PIN + 1 ? "App Store" : i == N_PIN + 2 ? "LeactedOS Alpine" : i == N_PIN + 3 ? "Restart" : "Shut Down";
        if (i == N_PIN + 3) rect(sm_x + 8, iy - 1, SM_W - 16, 1, th->menu_edge);
        int hot = inrect(mx, my, sm_x, iy, SM_W, SM_ITEM);
        if (hot) rect(sm_x + 2, iy, SM_W - 4, SM_ITEM, th->menu_hl);
        if (i < N_PIN) { rect(sm_x + 10, iy + 7, 10, 10, bc[i]); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        else if (i == N_PIN) { rect(sm_x + 10, iy + 7, 10, 10, RGB(150, 70, 200)); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        else if (i == N_PIN + 1) { rect(sm_x + 10, iy + 7, 10, 10, RGB(240, 140, 30)); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        else if (i == N_PIN + 2) { rect(sm_x + 10, iy + 7, 10, 10, RGB(13, 89, 127)); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        draw_str(sm_x + 34, iy + 8, t, hot ? th->menu_hl_fg : th->menu_fg);
    }
}

/* mouse arrow */
static const char *cur_shape[16] = {
    "X          ", "XX         ", "X.X        ", "X..X       ", "X...X      ", "X....X     ", "X.....X    ", "X......X   ",
    "X.......X  ", "X....XXXXX ", "X..X..X    ", "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     X..X  ", "      XX   ",
};
static void draw_cursor(void) {
    if (mouse_captured()) return;                /* a game has the mouse */
    for (int j = 0; j < 16; j++) for (int i = 0; cur_shape[j][i]; i++) {
        char c = cur_shape[j][i];
        if (c == 'X') pset(mx + i, my + j, C_BLACK); else if (c == '.') pset(mx + i, my + j, C_LIGHT);
    }
}

/* --------------------------- events -------------------------------- */
static int drag_app = -1, drag_dx, drag_dy, press_app = -1;

/* Start > LeactedOS Alpine: runs ALPINEVM.LAPP from the ALPINE folder of the drive that holds the Alpine files (the installer copies it
 * there), or from the top folder of LeactedFS / any FAT drive. With no Alpine files at all it opens the installer. */
static void alpine_launch(void) {
    struct fatvol v; struct dent e; u32 p; char n[44]; struct fref f;
    memset(&f, 0, sizeof f);
    if (!fat_alpine_volume(&v)) { desk_flash("No Alpine files yet: installing..."); open_app(A_ALPINST); return; }
    if (fat_path_parent(&v, "ALPINE/ALPINEVM.LAPP", &p, n, &e) && !e.isdir) { f.kind = 2; f.drive = v.drive; f.cluster = e.cluster; f.size = e.size; }
    else {
        int i = fs_find("ALPINEVM.LAPP");
        if (i >= 0 && !fs_isdir(i)) { f.kind = 1; f.cluster = (u32)i; f.size = fsdir[i].size; }
        for (int d = 0; !f.kind && d < N_DRIVES; d++) {
            struct fatvol w;
            if (drv[d].present && drv[d].type == DT_FAT && fat_mount(d, &w) && fat_find_entry(&w, 0, "ALPINEVM.LAPP", &e) && !e.isdir) { f.kind = 2; f.drive = d; f.cluster = e.cluster; f.size = e.size; }
        }
    }
    if (!f.kind) { desk_flash("ALPINEVM.LAPP not found (put it in the ALPINE folder)"); return; }
    kstrcpy(f.name, "ALPINEVM.LAPP", sizeof f.name);
    const char *err = lapp_run_fref(&f);
    if (err) desk_flash(err);
}
static void start_item(int i) {
    if (i < N_PIN) open_app(i);
    else if (i == N_PIN) open_app(A_SOUND);
    else if (i == N_PIN + 1) open_app(A_STORE);
    else if (i == N_PIN + 2) alpine_launch();
    else if (i == N_PIN + 3) reboot_now();
    else power_off();
}
static void toggle_app(int a) {
    if (!wins[a].open) open_app(a);
    else if (wins[a].min || top_app() != a) raise_app(a);
    else wins[a].min = 1;
}
/* returns 1 if the click landed on a panel */
static int panel_press(int x, int y, int was_open) {
    if (th_id == TH_UNITY) {
        if (y < UBAR_H) return 1;
        if (x < LAUNCH_W) {
            if (y < LAUNCH_TOP) { start_open = !was_open; return 1; }
            int i = (y - LAUNCH_TOP) / LAUNCH_SLOT;
            if (i >= 0 && i < N_PIN) toggle_app(i);
            return 1;
        }
        return 0;
    }
    if (th_id == TH_LMODERN) {
        if (y < PANEL_H) {
            if (x < LM_APP_W + 6) { start_open = !was_open; return 1; }
            int bx = LM_BX0, bw = lm_bw();
            for (int a = 0; a < N_APPS; a++) {
                if (!wins[a].open) continue;
                if (inrect(x, y, bx, 3, bw, PANEL_H - 7)) { toggle_app(a); return 1; }
                bx += bw + 4;
            }
            return 1;
        }
        if (inrect(x, y, dock_x(), dock_y(), dock_w(), DOCK_H)) {
            int i = (x - dock_x() - 6) / DOCK_P;
            if (x >= dock_x() + 6 && i >= 0 && i < N_PIN) toggle_app(i);
            return 1;
        }
        return 0;
    }
    if (y < H - TB_H) return 0;
    if (x < START_W) { start_open = !was_open; return 1; }
    int bx = TB_X0, bw = tb_bw();
    for (int a = 0; a < N_APPS; a++) {
        if (!wins[a].open) continue;
        if (inrect(x, y, bx, H - TB_H + 3, bw, TB_H - 6)) { toggle_app(a); return 1; }
        bx += bw + 4;
    }
    return 1;
}
static void on_press(int x, int y) {
    if (ctx_on) { int i = ctx_hit(x, y); ctx_on = 0; if (i >= 0) ctx_run(i); return; }
    int was_open = start_open;
    desk_focus = 0;
    if (start_open) {
        start_open = 0;
        if (inrect(x, y, sm_x, sm_y + SM_HEAD, SM_W, SM_N * SM_ITEM)) { start_item((y - sm_y - SM_HEAD) / SM_ITEM); return; }
    }
    if (panel_press(x, y, was_open)) return;
    for (int i = nz - 1; i >= 0; i--) {
        int a = zo[i]; struct win *w = &wins[a];
        if (w->min || !inrect(x, y, w->x, w->y, w->w, w->h)) continue;
        raise_app(a);
        int bx, by, bw, bh;
        close_rect(a, &bx, &by, &bw, &bh);
        if (inrect(x, y, bx, by, bw, bh)) { close_app(a); return; }
        min_rect(a, &bx, &by, &bw, &bh);
        if (inrect(x, y, bx, by, bw, bh)) { if (a < N_PIN || a >= A_EXT0) w->min = 1; return; }
        if (y < w->y + 3 + TITLE_H) { drag_app = a; drag_dx = x - w->x; drag_dy = y - w->y; return; }
        press_app = a;
        app_click(a, x - CX(a), y - CY(a));
        return;
    }
    /* desktop icons */
    icon_sel = -1; desk_focus = 1; desk_scan();
    if (!show_icons) return;
    for (int i = 0; i < N_ICONS + desk_n; i++) {
        if (inrect(x, y, icon_x(i), icon_y(i), 64, 56)) {
            int dbl = icon_last == i && ticks - icon_tick < 60;
            icon_sel = i; icon_last = i; icon_tick = ticks;
            if (dbl) { if (i < N_PIN) open_app(i); else if (i < N_ICONS) reboot_now(); else desk_open(desk_slot[i - N_ICONS]); }
            return;
        }
    }
}
static void on_release(void) {
    if (press_app >= A_EXT0 && wins[press_app].open) xcall(press_app, EV_RELEASE, mx - CX(press_app), my - CY(press_app), 0, 0);
    drag_app = -1; press_app = -1; plastx = -1;
}
static void on_move_held(int x, int y) {
    if (drag_app >= 0) {
        struct win *w = &wins[drag_app];
        w->x = x - drag_dx; w->y = y - drag_dy;
        clamp_win(w);
    } else if (press_app == A_PAINT && wins[A_PAINT].open) {
        paint_drag(x - CX(A_PAINT), y - CY(A_PAINT));
    } else if (press_app >= A_EXT0 && wins[press_app].open) {
        xcall(press_app, EV_MOVE, x - CX(press_app), y - CY(press_app), 0, 1);
    }
}

/* ------------------------------------------------------------------ */
/* Frame / main                                                        */
/* ------------------------------------------------------------------ */
/* ------------------------------------------------------------------ */
/* Startup commands, user account and the first-boot Setup             */
/* ------------------------------------------------------------------ */
static void startup_run(void) {
    if (safe_mode) { tputs("Safe mode: SYSTEM\\STARTUP.CMD skipped.\n"); return; }
    int i = fs_find_in(sys_dir(), "STARTUP.CMD");
    if (i < 0 || fs_isdir(i)) return;
    static char buf[2050];
    u32 n = fsdir[i].size > 2048 ? 2048 : fsdir[i].size;
    memcpy(buf, fsdata[i], n); buf[n] = 0;
    for (char *p = buf; *p;) {
        char *e = p; while (*e && *e != '\n') e++;
        char *nx = *e ? e + 1 : e; *e = 0;
        if (e > p && e[-1] == '\r') e[-1] = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (*p && *p != '#') run_cmd(p);
        p = nx;
    }
}
static u32 pw_hash(const char *p) { u32 h = 2166136261u; for (; *p; p++) { h ^= (u8)*p; h *= 16777619u; } return h ? h : 1; }
/* a grey 'guest' style profile picture: round background, round head, shoulders, no face */
static void avatar_draw(int cx, int cy, int r) {
    fill_circle(cx, cy, r, RGB(205, 207, 212));
    fill_circle(cx, cy - r * 20 / 100, r * 32 / 100, RGB(120, 123, 130));
    int sy = cy + r * 82 / 100, rs = r * 62 / 100;
    for (int dy = -r; dy <= r; dy++) {
        int ds = cy + dy - sy; if (ds < -rs || ds > rs) continue;
        int hb = isqrt(r * r - dy * dy), hs = isqrt(rs * rs - ds * ds), h = hb < hs ? hb : hs;
        rect(cx - h, cy + dy, 2 * h + 1, 1, RGB(120, 123, 130));
    }
}
static void user_save(void) {
    char b[80]; int n = ksnprintf(b, sizeof b, "user=%s\ncomputer=%s\npass=%08x\n", sys_user, sys_comp, sys_pass);
    int sd = sys_dir();
    int i = fs_create_in(sd, "USER.CFG");
    if (i >= 0) { fsdir[i].used |= sd ? FSU_SYS : 0; fs_store(i, b, (u32)n); }
}
static int user_load(void) {                 /* SYSTEM\USER.CFG: user=NAME, computer=NAME. 1 = found */
    int i = fs_find_in(sys_dir(), "USER.CFG");
    if (i < 0) return 0;
    char b[161]; u32 n = fsdir[i].size > 160 ? 160 : fsdir[i].size;
    memcpy(b, fsdata[i], n); b[n] = 0;
    sys_user[0] = sys_comp[0] = 0; sys_pass = 0;
    for (char *p = b; *p;) {
        char *dst = 0;
        if (!memcmp(p, "pass=", 5)) { p += 5; u32 v = 0; for (; *p && *p != '\n' && *p != '\r'; p++) { int d = *p >= 'a' ? *p - 'a' + 10 : *p - '0'; v = v * 16 + (u32)(d & 15); } sys_pass = v; }
        if (!memcmp(p, "user=", 5)) { dst = sys_user; p += 5; }
        else if (!memcmp(p, "computer=", 9)) { dst = sys_comp; p += 9; }
        int k = 0;
        while (*p && *p != '\n') { if (dst && *p != '\r' && k < 16) dst[k++] = *p; p++; }
        if (dst) dst[k] = 0;
        if (*p) p++;
    }
    return 1;
}
static int setup_active, setup_page, setup_field, setup_t0;
static char su_name[20], su_comp[20], su_pw[20], su_pw2[20], su_msg[64];
static int setup_theme;
static void setup_start(void) {
    setup_active = 1; setup_page = 0; setup_field = 0; setup_t0 = 0; su_msg[0] = 0;
    kstrcpy(su_name, "User", sizeof su_name); kstrcpy(su_comp, "LEACTED-PC", sizeof su_comp); su_pw[0] = su_pw2[0] = 0;
    setup_theme = th_id;
}
static int fs_mkpath(int par, const char *name) {                  /* find or make a folder, id = slot + 1 or 0 */
    int d = fs_find_dir(par, name);
    if (d < 0) d = fs_mkdir(par, name);
    return d >= 0 ? d + 1 : 0;
}
static void setup_build(void) {                                   /* what the Setup creates on the disk */
    for (char *p = su_name; *p; p++) if (*p == '\\' || *p == '/' || *p == ':') *p = '_';
    if (!su_name[0]) kstrcpy(su_name, "User", sizeof su_name);
    if (!su_comp[0]) kstrcpy(su_comp, "LEACTED-PC", sizeof su_comp);
    char un[FS_NAME], cn[FS_NAME]; fs_norm(un, su_name); fs_norm(cn, su_comp);
    kstrcpy(sys_user, un, sizeof sys_user); kstrcpy(sys_comp, cn, sizeof sys_comp);
    int users = fs_mkpath(0, "USERS"), u = users ? fs_mkpath(users, un) : 0;
    if (u) {
        static const char *sub[4] = { "Documents", "Downloads", "Desktop", "Pictures" };
        for (int k = 0; k < 4; k++) fs_mkpath(u, sub[k]);
        int docs = fs_find_dir(u, "DOCUMENTS");
        if (docs >= 0) {
            char t[200]; int n = ksnprintf(t, sizeof t, "Hello %s!\nThis is your Documents folder.\nYour files go in USERS\\%s.\n", un, un);
            int i = sys_put(docs + 1, "WELCOME.TXT", 0, t, (u32)n); (void)i;
        }
    }
    sys_make(0, 0);
    th_id = setup_theme; theme_apply(th_id);
    sys_pass = su_pw[0] ? pw_hash(su_pw) : 0;
    user_save();
    settings_save();
    if (fs_on_disk) fs_flush_dir();
    kstrcpy(su_msg, fs_on_disk ? "Your account was saved to the disk." : "No disk: this lasts until you shut down.", sizeof su_msg);
}
static void setup_finish(void) {
    setup_active = 0;
    snd_chime();
    open_app(A_TERM);
    tprintf("Welcome, %s.\n", sys_user);
    startup_run();
}
static void setup_next(void) {
    if (setup_page == 1 && !su_name[0]) { kstrcpy(su_msg, "Type a user name first.", sizeof su_msg); return; }
    if (setup_page == 1 && kstrcmp(su_pw, su_pw2)) { kstrcpy(su_msg, "The passwords do not match.", sizeof su_msg); return; }
    su_msg[0] = 0;
    if (setup_page == 2) { setup_build(); setup_t0 = (int)ticks; }
    if (setup_page == 3) { setup_finish(); return; }
    setup_page++; setup_field = 0;
}
static void setup_key(int k) {
    char *f = setup_field == 0 ? su_name : setup_field == 1 ? su_comp : setup_field == 2 ? su_pw : su_pw2; int n = slen(f);
    if (setup_page == 1) {
        if (k == '\t') setup_field = (setup_field + 1) & 3;
        else if (k == '\b') { if (n) f[n - 1] = 0; }
        else if (k == '\n') { if (setup_field < 3) setup_field++; else setup_next(); }
        else if (k >= 32 && k < 127 && n < 16) { f[n] = (char)k; f[n + 1] = 0; }
        su_msg[0] = 0;
    } else if (setup_page == 2) {
        if (k == K_LEFT && setup_theme > 0) setup_theme--;
        else if (k == K_RIGHT && setup_theme < N_THEMES - 1) setup_theme++;
        else if (k == '\n') setup_next();
        th_id = setup_theme; theme_apply(th_id);
    } else if (k == '\n') setup_next();
}
#define SU_X 80
#define SU_Y 60
#define SU_W 480
#define SU_H 360
static void setup_draw(void) {
    gradient_v(0, 0, W, H, RGB(20, 70, 190), RGB(8, 36, 120));
    rect(0, 0, W, 40, RGB(8, 36, 120)); rect(0, H - 40, W, 40, RGB(8, 36, 120));
    draw_str(12, 14, "LeactedOS Setup", RGB(255, 255, 255));
    int x = SU_X, y = SU_Y;
    rect(x, y, SU_W, SU_H, C_FACE); frame(x, y, SU_W, SU_H, C_DARK);
    rect(x, y, SU_W, 22, RGB(30, 90, 210));
    static const char *titles[4] = { "Welcome", "Who is using this computer?", "Choose a look", "Setting up your computer" };
    draw_str(x + 8, y + 7, titles[setup_page], RGB(255, 255, 255));
    drawf(x + SU_W - 60, y + 7, RGB(200, 220, 255), "%d of 4", setup_page + 1);
    int cx = x + 24, cy = y + 40;
    if (setup_page == 0) {
        blit_argb(x + (SU_W - logo96_W) / 2, cy, logo96_W, logo96_H, logo96);
        draw_str_c(x + SU_W / 2, cy + 108, "Welcome to LeactedOS", C_TEXT);
        draw_str(cx, cy + 140, "This short Setup makes your user folder (Documents, Downloads,", C_TEXT);
        draw_str(cx, cy + 154, "Desktop, Pictures), the SYSTEM folder and your settings.", C_TEXT);
        draw_str(cx, cy + 182, fs_on_disk ? "Everything is saved on your LeactedFS disk." : "No LeactedFS disk found. Settings only last until shutdown.", fs_on_disk ? C_TEXT : RGB(170, 40, 0));
        draw_str(cx, cy + 210, "Click Next to start.", C_DARK);
    } else if (setup_page == 1) {
        draw_str(cx, cy, "User name:", C_TEXT);
        rect(cx, cy + 14, 220, 20, C_LIGHT); frame(cx, cy + 14, 220, 20, setup_field == 0 ? RGB(0, 70, 190) : C_DARK);
        draw_str(cx + 4, cy + 20, su_name, C_TEXT);
        if (setup_field == 0 && (ticks / 50) % 2) rect(cx + 4 + slen(su_name) * 8, cy + 19, 2, 11, C_TEXT);
        draw_str(cx, cy + 50, "Computer name:", C_TEXT);
        rect(cx, cy + 64, 220, 20, C_LIGHT); frame(cx, cy + 64, 220, 20, setup_field == 1 ? RGB(0, 70, 190) : C_DARK);
        draw_str(cx + 4, cy + 70, su_comp, C_TEXT);
        if (setup_field == 1 && (ticks / 50) % 2) rect(cx + 4 + slen(su_comp) * 8, cy + 69, 2, 11, C_TEXT);
        draw_str(cx, cy + 100, "Password (optional):", C_TEXT);
        rect(cx, cy + 114, 220, 20, C_LIGHT); frame(cx, cy + 114, 220, 20, setup_field == 2 ? RGB(0, 70, 190) : C_DARK);
        for (int q = 0; q < slen(su_pw); q++) draw_str(cx + 4 + q * 8, cy + 120, "*", C_TEXT);
        if (setup_field == 2 && (ticks / 50) % 2) rect(cx + 4 + slen(su_pw) * 8, cy + 119, 2, 11, C_TEXT);
        draw_str(cx, cy + 150, "Type it again:", C_TEXT);
        rect(cx, cy + 164, 220, 20, C_LIGHT); frame(cx, cy + 164, 220, 20, setup_field == 3 ? RGB(0, 70, 190) : C_DARK);
        for (int q = 0; q < slen(su_pw2); q++) draw_str(cx + 4 + q * 8, cy + 170, "*", C_TEXT);
        if (setup_field == 3 && (ticks / 50) % 2) rect(cx + 4 + slen(su_pw2) * 8, cy + 169, 2, 11, C_TEXT);
        avatar_draw(cx + 340, cy + 50, 48);
        draw_str_c(cx + 340, cy + 106, su_name, C_TEXT);
        draw_str(cx, cy + 196, "Leave the password empty for no login screen. Tab switches the box.", C_DARK);
        draw_str(cx, cy + 210, "Names are stored in capital letters. Files go in USERS\\<your name>.", C_DARK);
    } else if (setup_page == 2) {
        for (int i = 0; i < N_THEMES; i++) {
            int tx = cx + i * 108, sel = i == setup_theme;
            if (sel) rect(tx - 4, cy - 4, 104, 100, RGB(49, 106, 197));
            theme_preview(tx + 18, cy + 4, i);
            draw_str_c(tx + 50, cy + 48, themes[i].name, sel ? C_LIGHT : C_TEXT);
            draw_str_c(tx + 50, cy + 64, themes[i].menu_title, sel ? RGB(220, 230, 250) : C_DARK);
        }
        draw_str(cx, cy + 120, "Click a look or use the left/right keys. You can change it later", C_DARK);
        draw_str(cx, cy + 134, "in Settings.", C_DARK);
    } else {
        int el = (int)(ticks - (u32)setup_t0), pct = el * 100 / 120; if (pct > 100) pct = 100;
        draw_str(cx, cy, pct < 100 ? "Creating your folders and settings..." : "All done.", C_TEXT);
        rect(cx, cy + 24, 400, 16, C_LIGHT); frame(cx, cy + 24, 400, 16, C_DARK);
        rect(cx + 2, cy + 26, 396 * pct / 100, 12, RGB(60, 160, 60));
        if (pct >= 100) {
            drawf(cx, cy + 60, C_TEXT, "User     : %s", sys_user);
            drawf(cx, cy + 74, C_TEXT, "Computer : %s", sys_comp);
            drawf(cx, cy + 88, C_TEXT, "Folder   : USERS\\%s  (Documents, Downloads, Desktop, Pictures)", sys_user);
            drawf(cx, cy + 102, C_TEXT, "System   : SYSTEM  (open the File Manager to see it)");
            draw_str(cx, cy + 126, su_msg, C_DARK);
        }
    }
    if (!(setup_page == 3 && (int)(ticks - (u32)setup_t0) < 120)) button(x + SU_W - 90, y + SU_H - 34, 74, 24, setup_page == 3 ? "Finish" : "Next", 0);
    if (setup_page == 1 || setup_page == 2) button(x + SU_W - 172, y + SU_H - 34, 74, 24, "Back", 0);
    if (su_msg[0] && setup_page != 3) draw_str(x + 16, y + SU_H - 28, su_msg, RGB(170, 40, 0));
}
static void setup_click(int mx_, int my_) {
    int x = SU_X, y = SU_Y, cx = x + 24, cy = y + 40;
    int running = setup_page == 3 && (int)(ticks - (u32)setup_t0) < 120;
    if (!running && inrect(mx_, my_, x + SU_W - 90, y + SU_H - 34, 74, 24)) { setup_next(); return; }
    if ((setup_page == 1 || setup_page == 2) && inrect(mx_, my_, x + SU_W - 172, y + SU_H - 34, 74, 24)) { setup_page--; setup_field = 0; su_msg[0] = 0; return; }
    if (setup_page == 1) {
        if (inrect(mx_, my_, cx, cy + 14, 220, 20)) setup_field = 0;
        if (inrect(mx_, my_, cx, cy + 64, 220, 20)) setup_field = 1;
        if (inrect(mx_, my_, cx, cy + 114, 220, 20)) setup_field = 2;
        if (inrect(mx_, my_, cx, cy + 164, 220, 20)) setup_field = 3;
    }
    if (setup_page == 2) for (int i = 0; i < N_THEMES; i++) if (inrect(mx_, my_, cx + i * 108 - 4, cy - 4, 104, 100)) { setup_theme = i; th_id = i; theme_apply(i); }
}

static int lg_active, lg_boot;
static char lg_pw[20], lg_msg[40];
static void login_start(int boot) { lg_active = 1; lg_boot = boot; lg_pw[0] = 0; lg_msg[0] = 0; }
static void login_try(void) {
    if (pw_hash(lg_pw) != sys_pass) { kstrcpy(lg_msg, "The password is incorrect.", sizeof lg_msg); lg_pw[0] = 0; snd_error(); return; }
    lg_active = 0; lg_pw[0] = 0;
    snd_chime();
    if (lg_boot) { open_app(A_TERM); tprintf("Welcome back, %s.\n", sys_user); startup_run(); }
}
static void login_draw(void) {
    gradient_v(0, 0, W, H, RGB(20, 70, 190), RGB(8, 36, 120));
    rect(0, 0, W, 40, RGB(8, 36, 120)); rect(0, H - 40, W, 40, RGB(8, 36, 120));
    avatar_draw(W / 2, 150, 60);
    draw_str_c(W / 2, 224, sys_user, RGB(255, 255, 255));
    rect(W / 2 - 110, 250, 190, 22, C_LIGHT); frame(W / 2 - 110, 250, 190, 22, RGB(0, 40, 140));
    int n = slen(lg_pw);
    for (int q = 0; q < n; q++) draw_str(W / 2 - 104 + q * 8, 257, "*", C_TEXT);
    if ((ticks / 50) % 2) rect(W / 2 - 104 + n * 8, 255, 2, 11, C_TEXT);
    button(W / 2 + 84, 250, 26, 22, ">", 0);
    draw_str_c(W / 2, 288, lg_msg[0] ? lg_msg : "Type your password and press Enter", lg_msg[0] ? RGB(255, 190, 190) : RGB(200, 220, 255));
    draw_str(12, 14, "LeactedOS", RGB(255, 255, 255));
    if (sys_comp[0]) draw_str(W - 12 - slen(sys_comp) * 8, 14, sys_comp, RGB(200, 220, 255));
}
static void login_key(int k) {
    int n = slen(lg_pw);
    if (k == '\n') login_try();
    else if (k == '\b') { if (n) lg_pw[n - 1] = 0; }
    else if (k >= 32 && k < 127 && n < 16) { lg_pw[n] = (char)k; lg_pw[n + 1] = 0; }
    if (k != '\n') lg_msg[0] = 0;
}

/* ------------------------------------------------------------------ */
/* Recovery: blue screen with Automatic Repair and Command Prompt      */
/* ------------------------------------------------------------------ */
static int rec_active, rec_page, g_have_user;
static void rlog(const char *f, ...) {
    if (rec_n >= 18) { for (int i = 1; i < 18; i++) memcpy(rec_log[i - 1], rec_log[i], 76); rec_n = 17; }
    __builtin_va_list ap; __builtin_va_start(ap, f);
    kvsnprintf(rec_log[rec_n++], 76, f, ap);
    __builtin_va_end(ap);
}
/* Check the LeactedOS installation on the disk and put back what is missing or damaged, using this running system as the source. */
static void rec_repair(void) {
    rec_n = 0; rec_fixed = 0;
    if (!fs_on_disk || fs_ver != 2 || !sys_ok) { rlog(fs_on_disk ? (fs_ver != 2 ? "Found an old LeactedFS v1 disk: not repairable here." : "This system image cannot repair disks.") : "No LeactedOS installation was found on any drive."); return; }
    int d = fs_drive; u8 sec[512], want[512], s2[4096];
    rlog("Checking LeactedOS on drive %c: ...", 'C' + d);
    sys_boot_sector(want, drv[d].sectors);
    if (!ata_read(d, 0, 1, sec)) { rlog("Cannot read the disk."); return; }
    if (memcmp(sec, want, 512)) {
        if (!ata_write(d, 0, 1, want)) { rlog("Boot sector: cannot write."); return; }
        rlog("Boot sector: repaired."); rec_fixed++;
    } else rlog("Boot sector: ok.");
    sys_stage2(s2); int bad = 0;
    for (int i = 0; i < 8; i++) if (!ata_read(d, S2_LBA + (u32)i, 1, sec) || memcmp(sec, s2 + i * 512, 512)) bad = 1;
    if (bad) { if (!ata_write(d, S2_LBA, 8, s2)) { rlog("Boot loader: cannot write."); return; } rlog("Boot loader (LOADER.SYS): repaired."); rec_fixed++; }
    else rlog("Boot loader (LOADER.SYS): ok.");
    u32 ks = inst_ksecs(), fixed = 0;
    for (u32 first = 0; first < ks; first += 64) {
        u32 n = ks - first > 64 ? 64 : ks - first;
        if (!ata_read(d, SYS_LBA + first, (int)n, inst_tmp) || memcmp(inst_tmp, sys_img + first * 512, n * 512)) {
            if (!ata_write(d, SYS_LBA + first, (int)n, sys_img + first * 512)) { rlog("Kernel: cannot write."); return; }
            fixed++;
        }
    }
    if (fixed) { rlog("Kernel (KERNEL.SYS): repaired."); rec_fixed++; } else rlog("Kernel (KERNEL.SYS): ok.");
    rlog("File system: ok.");
    static const char *names[4] = { "KERNEL.SYS", "LOADER.SYS", "BOOT.CFG", "STARTUP.CMD" };
    int sd0 = fs_find_dir(0, "SYSTEM");
    if (sd0 < 0) { rlog("SYSTEM folder: missing, recreated."); rec_fixed++; }
    sys_make(1, 1);
    int sd = sys_dir();
    for (int k = 0; k < 4; k++) if (sd0 >= 0 && fs_find_in(sd0 + 1, names[k]) < 0) { rlog("%s: missing, recreated.", names[k]); rec_fixed++; }
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used & FSU_PHYS) {            /* the file view of KERNEL.SYS / LOADER.SYS = what is on the disk now */
        if (fsdir[i].used & FSU_KERNEL) { u32 n = sys_n > fs_slot_limit ? fs_slot_limit : sys_n; memcpy(fsdata[i], sys_img, n); fsdir[i].size = n; }
        else { sys_stage2(fsdata[i]); fsdir[i].size = 4096; }
    }
    if (!fs_flush_dir()) { rlog("Cannot write the directory."); return; }
    fs_set_sysflag(d);
    if (fs_find_in(sd, "USER.CFG") < 0) rlog("USER.CFG: missing (Setup will run at the next start).");
    if (rec_fixed) rlog("Done. %d problem(s) fixed. Restart your PC.", rec_fixed);
    else rlog("Done. Nothing needed fixing.");
}
static void rec_start(void) { rec_active = 1; rec_page = 0; }
static void rec_continue(void) {                       /* leave recovery and start as usual */
    rec_active = 0; recovery_mode = 0;
    if (g_have_user && sys_pass) { login_start(1); return; }
    if (!g_have_user && fs_on_disk && !safe_mode) { setup_start(); return; }
    open_app(A_TERM); startup_run();
}
static void rec_cmdline(void) {
    rec_active = 0; set_cmd_mode(1);
    tputs("Recovery command prompt. Try: repair, ls, cd, rm -y, edit. Type recovery to go back.\n");
}
#define RB_X 180
#define RB_W 280
static const char *const rec_btn[4] = { "Automatic Repair", "Command Prompt", "Continue to LeactedOS", "Restart PC" };
static void rec_draw(void) {
    u32 fg = RGB(255, 255, 255);
    rect(0, 0, W, H, RGB(0, 90, 190));
    draw_str_c(W / 2, 40, "LeactedOS Recovery", fg);
    rect(W / 2 - 100, 56, 200, 1, fg);
    if (rec_page == 0) {
        draw_str_c(W / 2, 80, "Choose an option", fg);
        for (int i = 0; i < 4; i++) { rect(RB_X, 120 + i * 56, RB_W, 40, RGB(255, 255, 255)); rect(RB_X + 1, 121 + i * 56, RB_W - 2, 38, RGB(0, 70, 160)); draw_str_c(W / 2, 136 + i * 56, rec_btn[i], fg); }
        draw_str_c(W / 2, 400, "Automatic Repair puts back a missing kernel, boot loader and system files.", RGB(190, 215, 255));
    } else {
        draw_str_c(W / 2, 80, "Automatic Repair", fg);
        for (int i = 0; i < rec_n; i++) draw_str(40, 110 + i * 14, rec_log[i], fg);
        rect(RB_X, 400, RB_W, 40, fg); rect(RB_X + 1, 401, RB_W - 2, 38, RGB(0, 70, 160)); draw_str_c(W / 2, 416, "Back", fg);
    }
}
static void rec_click(int x, int y) {
    if (rec_page == 1) { if (inrect(x, y, RB_X, 400, RB_W, 40)) rec_page = 0; return; }
    for (int i = 0; i < 4; i++) if (inrect(x, y, RB_X, 120 + i * 56, RB_W, 40)) {
        if (i == 0) { rec_repair(); rec_page = 1; }
        else if (i == 1) rec_cmdline();
        else if (i == 2) rec_continue();
        else reboot_now();
    }
}
static void rec_key(int k) { if (k == '\n' && rec_page == 1) rec_page = 0; }

static void os_draw(void) {
    frame_count++;
    if (ticks - fps_t >= 100) { fps = (frame_count - fps_f) * 100 / (ticks - fps_t); fps_f = frame_count; fps_t = ticks; }
    clip_reset();
    if (cmd_mode) { term_draw(0, 0, W, H); return; }
    if (rec_active) { rec_draw(); draw_cursor(); return; }
    if (setup_active) { setup_draw(); draw_cursor(); return; }
    if (lg_active) { login_draw(); draw_cursor(); return; }
    xapp_tick();
    ai_tick();
    draw_desktop();
    for (int i = 0; i < nz; i++) if (!wins[zo[i]].min) draw_window(zo[i]);
    draw_bar();
    if (start_open) draw_startmenu();
    ctx_draw();
    if ((i32)(mcap_hint - ticks) > 0) {          /* a few seconds of explanation when the mouse is taken or given back */
        const char *m = mcap_msg ? "Mouse captured - press Ctrl+Alt to get it back" : "Mouse released - click the window to capture it again";
        int tw = (int)strlen(m) * 8 + 16, tx = (W - tw) / 2;
        rect(tx, area_y0 + 6, tw, 18, RGB(255, 255, 225)); frame(tx, area_y0 + 6, tw, 18, C_BLACK);
        draw_str(tx + 8, area_y0 + 11, m, C_BLACK);
    }
    draw_cursor();
    xapp_reap();
}

static int prev_btn;
static int prev_rbtn;
static void os_events(void) {
    xapp_reap();
    input_poll();
    net_poll(); tjob_tick(); br_check(); inst_tick(); audio_pump();
    int k;
    while ((k = kq_pop())) {
        if (cmd_mode) { term_key(k); continue; }
        if (rec_active) { rec_key(k); continue; }
        if (setup_active) { setup_key(k); continue; }
        if (lg_active) { login_key(k); continue; }
        int a = top_app();
        if (desk_focus || a < 0) desk_key(k);
        else app_key(a, k);
    }
    if (cmd_mode) { prev_btn = mbtn & 1; return; }
    if (rec_active) { int l = mbtn & 1; if (l && !prev_btn) rec_click(mx, my); prev_btn = l; return; }
    if (lg_active) { int l = mbtn & 1; if (l && !prev_btn && inrect(mx, my, W / 2 + 84, 250, 26, 22)) login_try(); prev_btn = l; return; }
    if (setup_active) { int l = mbtn & 1; if (l && !prev_btn) setup_click(mx, my); prev_btn = l; return; }
    if (wins[A_BROWSER].open && !wins[A_BROWSER].min) {
        int over = -1;
        for (int i = nz - 1; i >= 0; i--) { int a = zo[i]; struct win *w = &wins[a]; if (!w->min && inrect(mx, my, w->x, w->y, w->w, w->h)) { over = a; break; } }
        br_hover(over == A_BROWSER ? mx - CX(A_BROWSER) : -1, over == A_BROWSER ? my - CY(A_BROWSER) : -1);
    }
    /* mouse captured by an app (API 3): it polls the motion and buttons itself */
    if (mcap_want >= A_EXT0 && !wins[mcap_want].open) { mcap_want = -1; mcap_off = 0; }
    if (mcap_want >= A_EXT0 && !mcap_off && (kheld[0x1D] || kheld[0x9D]) && (kheld[0x38] || kheld[0xB8])) { mcap_off = 1; mcap_hint = ticks + 250; mcap_msg = 0; }
    if (mouse_captured()) {
        if (!mcap_prev) { mcap_hint = ticks + 250; mcap_msg = 1; }
        mcap_prev = 1;
        if (press_app >= 0 || drag_app >= 0) on_release();
        prev_btn = mbtn & 1; prev_rbtn = (mbtn & 2) != 0;
        return;
    }
    mcap_prev = 0;
    if ((mbtn & 1) && !prev_btn && mcap_off && mcap_want >= A_EXT0) {           /* click inside the window: take the mouse back */
        struct win *cw = &wins[mcap_want];
        if (cw->open && !cw->min && inrect(mx, my, cw->x, cw->y, cw->w, cw->h)) mcap_off = 0;
    }
    int right = (mbtn & 2) != 0;
    if (right && !prev_rbtn) on_rpress(mx, my);
    prev_rbtn = right;
    int left = mbtn & 1;
    if (left && !prev_btn) on_press(mx, my);
    else if (left) on_move_held(mx, my);
    else if (prev_btn) on_release();
    prev_btn = left;
}

static void splash(int pct, const char *msg) {
    clip_reset();
    rect(0, 0, W, H, RGB(255, 255, 255));
    blit_argb((W - logo192_W) / 2, 60, logo192_W, logo192_H, logo192);
    draw_str_c(W / 2, 276, "Starting LeactedOS " OS_VERSION " \"" OS_CODENAME "\"...", RGB(70, 70, 70));
    int bx = (W - 240) / 2;
    rect(bx, 300, 240, 12, RGB(230, 230, 230)); frame(bx, 300, 240, 12, RGB(120, 120, 120));
    rect(bx + 2, 302, 236 * pct / 100, 8, RGB(210, 30, 30));
    draw_str_c(W / 2, 322, msg, RGB(120, 120, 120));
    flip();
}
static void os_init(u32 magic, const u32 *mbi) {
    boot_via_multiboot = magic == 0x2BADB002;
    if (boot_via_multiboot && mbi && (mbi[0] & 4) && mbi[4]) {              /* kernel command line from the boot menu: "cmd" = LeactedCmd */
        const char *cl = (const char *)(unsigned long)mbi[4];
        for (const char *p = cl; *p; p++) if ((p == cl || p[-1] == ' ') && !kmemcmp(p, "cmd", 3) && (p[3] == 0 || p[3] == ' ')) cmd_mode = 1;
        for (const char *p = cl; *p; p++) if ((p == cl || p[-1] == ' ') && !kmemcmp(p, "recovery", 8) && (p[8] == 0 || p[8] == ' ')) recovery_mode = 1;
        for (const char *p = cl; *p; p++) if ((p == cl || p[-1] == ' ') && !kmemcmp(p, "safe", 4) && (p[4] == 0 || p[4] == ' ')) safe_mode = 1;
    }
    if (boot_via_multiboot && mbi && (mbi[0] & 0x200) && mbi[16]) { const char *bn = (const char *)(unsigned long)mbi[16]; boot_from_cd = !kmemcmp(bn, "LeactedOS CD", 13); boot_from_disk = boot_from_cd || !kmemcmp(bn, "LeactedOS", 10); }
    if (boot_via_multiboot && mbi && (mbi[0] & 1)) mem_kb = 1024 + mbi[2];
#ifdef HOST
    mem_kb = 262144;
#endif
#ifndef HOST
    { /* switch the x87 unit on for apps that use floats (ClassiCube): no emulation, no lazy task switch, then reset it */
        unsigned int cr0;
        __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
        cr0 &= ~((1u << 2) | (1u << 3)); cr0 |= (1u << 1) | (1u << 5);
        __asm__ volatile("mov %0, %%cr0" : : "r"(cr0));
        __asm__ volatile("fninit");
    }
#endif
    video_init();
    irq_init();
    splash(5, "Video");
    memset(canvas, 1, sizeof canvas);
    ps2_init();
    splash(30, "Keyboard and mouse");
    ata_identify_all();
    for (int d = 0; d < N_DRIVES; d++) drive_probe(d);
    splash(55, "Disk");
    fs_check();
    fs_load();
    sys_boot_files();
    settings_load();
    int have_user = user_load(); g_have_user = have_user;
    net_init();
    audio_init();
    splash(80, "Files and settings");
    if (scr_modes[scr_mode][0] != W || scr_modes[scr_mode][1] != H) set_mode(scr_mode); else theme_apply(th_id);
    splash(100, "Desktop");
    sleep_ticks(cmd_mode ? 20 : 70);
    if (recovery_mode) { rec_start(); return; }
    if (cmd_mode) { set_cmd_mode(1); startup_run(); return; }
    if (have_user && sys_pass) { login_start(1); return; }                          /* password set: login screen first */
    if (!have_user && fs_on_disk && !safe_mode) { setup_start(); return; }     /* first start: Setup */
    open_app(A_TERM);
    snd_chime();
    startup_run();
    if (fs_on_disk && fs_ver == 1) tputs("Your LeactedFS disk is the old small version.\nType fsupgrade for 64 files of 128 KB.\n");
}

void kernel_main(u32 magic, const u32 *mbi) {
    sys_capture();
    os_init(magic, mbi);
    u32 next = ticks;
    for (;;) {
        os_events();
        os_draw();
        flip();
        next += 3;                                   /* ~33 fps */
        while ((i32)(ticks - next) < 0) { wait_tick(); input_poll(); net_poll(); }
        if ((i32)(ticks - next) > 30) next = ticks;  /* fell behind: resync */
    }
}
