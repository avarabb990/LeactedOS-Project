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
typedef int16_t i16;
typedef uint64_t u64;
typedef int64_t i64;

#include "sdk/lapp_load.h"      /* LAPP app format: header check + relocation */

#ifdef HOST
#include <string.h>
#else
/* freestanding libc bits the compiler may call for */
#define NOPAT __attribute__((optimize("no-tree-loop-distribute-patterns")))
NOPAT void *memset(void *d, int c, size_t n) { u8 *p = d; while (n--) *p++ = (u8)c; return d; }
NOPAT void *memcpy(void *d, const void *s, size_t n) { u8 *p = d; const u8 *q = s; while (n--) *p++ = *q++; return d; }
NOPAT void *memmove(void *d, const void *s, size_t n) {
    u8 *p = d; const u8 *q = s;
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
#define W 640
#define H 480
#define TB_H 28          /* taskbar height */

static u32 back[W * H];  /* double buffer */
static u32 bgimg[W * H]; /* pre-rendered wallpaper */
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
static int clx0 = 0, cly0 = 0, clx1 = W, cly1 = H;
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
    for (int j = y0; j < y1; j++) {
        u32 *row = &back[j * W];
        for (int i = x0; i < x1; i++) row[i] = c;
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
static int isqrt(int n) { int r = 0; while ((r + 1) * (r + 1) <= n) r++; return r; }
static void fill_circle(int cx, int cy, int r, u32 c) {
    for (int dy = -r; dy <= r; dy++) { int dx = isqrt(r * r - dy * dy); rect(cx - dx, cy + dy, 2 * dx + 1, 1, c); }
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
enum { TH_XP, TH_UNITY, TH_KDE, N_THEMES };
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
};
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
#include "css.h"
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

static int mx = W / 2, my = H / 2, mbtn;
static u8 mpkt[3]; static int mcyc;

static void mouse_byte(u8 b) {
    if (mcyc == 0 && !(b & 8)) return;           /* out of sync: wait for a flags byte */
    mpkt[mcyc++] = b;
    if (mcyc < 3) return;
    mcyc = 0;
    mbtn = mpkt[0] & 3;
    if (mpkt[0] & 0xC0) return;                  /* overflow: ignore the motion */
    int dx = mpkt[1], dy = mpkt[2];
    if (mpkt[0] & 0x10) dx -= 256;
    if (mpkt[0] & 0x20) dy -= 256;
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
/* FAT12 / FAT16 / FAT32 (read only, 512-byte sectors, long names)     */
/* ------------------------------------------------------------------ */
struct fatvol {
    int drive, type;                              /* type: 12, 16 or 32 */
    u32 base, spc, nfats, fat_lba, fatsz, root_lba, root_sectors, root_cluster, data_lba, clusters;
};
struct dent { char name[44]; u32 size; u32 cluster; u8 isdir; };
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
    u8 s[512]; int n = 0, lfn_ok = 0; u8 lfn_chk = 0; char lfn[64];
    for (u32 idx = 0; idx < 100000; idx++) {
        if (!fat_dir_sector(v, cluster, idx, s)) break;
        for (int o = 0; o < 512; o += 32) {
            const u8 *e = s + o;
            if (e[0] == 0) return n;
            if (e[0] == 0xE5) { lfn_ok = 0; continue; }
            u8 attr = e[11];
            if (attr == 0x0F) {                   /* long-name fragment */
                u8 seq = e[0]; int ord = seq & 0x1F;
                if (seq & 0x40) { memset(lfn, 0, sizeof lfn); lfn_ok = 1; lfn_chk = e[13]; }
                if (!lfn_ok || ord < 1) continue;
                for (int k = 0; k < 13; k++) {
                    u32 cp = rd16(e + lpos[k]);
                    int at = (ord - 1) * 13 + k;
                    if (at < (int)sizeof lfn - 1) lfn[at] = (cp == 0 || cp == 0xFFFF) ? 0 : cp < 128 ? (char)cp : '?';
                }
                continue;
            }
            if (attr & 0x08) { lfn_ok = 0; continue; }    /* volume label */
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
            kstrcpy(d->name, use_lfn ? lfn : nm, sizeof d->name);
            d->size = rd32(e + 28);
            d->cluster = ((u32)rd16(e + 20) << 16) | rd16(e + 26);
            if (v->type != 32) d->cluster &= 0xFFFF;
            d->isdir = (attr & 0x10) ? 1 : 0;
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
        "Welcome to LeactedOS XP Edition!\n"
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
enum { A_TERM, A_NOTE, A_PAINT, A_FILES, A_CLOCK, A_ABOUT, A_INSTALL, A_SETTINGS, A_TASK, A_CALC, A_BROWSER, A_OPENWITH, A_HEX, A_IMG, A_SOUND, A_EXT0, A_EXT1, A_EXT2, A_EXT3, N_APPS };
#define N_EXT 4                  /* loaded apps (.lapp) that can run at once */
#define N_PIN A_OPENWITH         /* apps shown in menus, launcher and on the desktop */
static void theme_apply(int id);
static void settings_save(void);
static void sound_draw(int x, int y, int w, int h);
static void sound_click(int rx, int ry);
static void sound_key(int k);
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
    [A_SETTINGS] = { 0, 0, 120, 50, 380, 300, "Settings" },
    [A_TASK]    = { 0, 0, 100, 30, 380, 336, "Task Manager" },
    [A_CALC]    = { 0, 0, 260, 40, 232, 300, "Calculator" },
    [A_BROWSER] = { 0, 0, 20, 8, 600, 412, "Browser" },
    [A_OPENWITH] = { 0, 0, 170, 40, 300, 342, "Open With" },
    [A_HEX]     = { 0, 0, 120, 50, 380, 330, "Hex Viewer" },
    [A_IMG]     = { 0, 0, 90, 40, 440, 360, "Image Viewer" },
    [A_SOUND]   = { 0, 0, 130, 60, 360, 258, "Sound" },
};
static const char *app_names[N_APPS] = { "Terminal", "Notepad", "Paint", "File Manager", "Clock", "About", "Installer", "Settings", "Task Manager", "Calculator", "Browser", "Open With", "Hex Viewer", "Image Viewer", "Sound" };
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
static void z_remove(int a) {
    int j = 0;
    for (int i = 0; i < nz; i++) if (zo[i] != a) zo[j++] = zo[i];
    nz = j;
}
static void raise_app(int a) { z_remove(a); zo[nz++] = a; wins[a].min = 0; }

static void app_init(int a);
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
    if (a == A_BROWSER && br_wait) { http_cancel(); br_wait = 0; }
    if (a >= A_EXT0 && wins[a].open) xapp_on_close(a);
    wins[a].open = 0; wins[a].min = 0; z_remove(a);
}

/* ------------------------------------------------------------------ */
/* Loadable apps (.lapp): slots, kernel API, event dispatch            */
/* ------------------------------------------------------------------ */
#define APP_FILE_MAX (LAPP_HDR_SIZE + LAPP_MAX_MEM + LAPP_MAX_RELOC * 4u)
typedef int (*lapp_entry_fn)(const struct leact_api *, const struct leact_event *);
struct xapp { int used, want_close; u32 entry; u8 *mem; char title[25]; lapp_entry_fn native; };
static struct xapp xapp[N_EXT];
static u8 app_mem[N_EXT][LAPP_MAX_MEM] __attribute__((aligned(16)));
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
static void x_rect(int x, int y, int w, int h, u32 c) { if (xdraw) rect(xox + x, xoy + y, w, h, c); }
static void x_frame(int x, int y, int w, int h, u32 c) { if (xdraw) frame(xox + x, xoy + y, w, h, c); }
static void x_line(int x0, int y0, int x1, int y1, u32 c) {
    if (xdraw && x0 > -4000 && x0 < 4000 && y0 > -4000 && y0 < 4000 && x1 > -4000 && x1 < 4000 && y1 > -4000 && y1 < 4000)
        line(xox + x0, xoy + y0, xox + x1, xoy + y1, c);
}
static void x_circle(int cx, int cy, int r, u32 c) { if (xdraw && r >= 0 && r <= 300) fill_circle(xox + cx, xoy + cy, r, c); }
static void x_pixel(int x, int y, u32 c) { if (xdraw) pset(xox + x, xoy + y, c); }
static int x_text(int x, int y, const char *s, u32 c) { if (!xdraw) return x; return draw_str_s(xox + x, xoy + y, s, c, 1) - xox; }
static int x_text_scaled(int x, int y, const char *s, u32 c, int sc) {
    if (!xdraw) return x;
    if (sc < 1) sc = 1;
    if (sc > 8) sc = 8;
    return draw_str_s(xox + x, xoy + y, s, c, sc) - xox;
}
static void x_button(int x, int y, int w, int h, const char *l, int pr) { if (xdraw) button(xox + x, xoy + y, w, h, l, pr); }
static void x_blit(int x, int y, int w, int h, const u32 *src) {
    if (xdraw && src && w > 0 && h > 0 && w <= 640 && h <= 480) blit_argb(xox + x, xoy + y, w, h, src);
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
static struct leact_api xapi = {
    .size = sizeof(struct leact_api), .version = LAPP_API_VERSION,
    .rect = x_rect, .frame = x_frame, .line = x_line, .circle = x_circle, .pixel = x_pixel,
    .text = x_text, .text_scaled = x_text_scaled, .button = x_button, .blit = x_blit,
    .ticks = x_ticks, .rand = x_rand, .beep = x_beep, .set_title = x_set_title, .close = x_close, .log = x_log,
    .file_read = x_file_read, .file_write = x_file_write, .file_delete = x_file_delete, .file_name = x_file_name,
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
    xapp[s].used = 0; xapp[s].want_close = 0; xapp[s].native = 0;
}
static void xapp_reap(void) {
    for (int s = 0; s < N_EXT; s++) if (xapp[s].used && xapp[s].want_close) close_app(A_EXT0 + s);
}
static void xapp_tick(void) {
    for (int s = 0; s < N_EXT; s++) if (xapp[s].used && wins[A_EXT0 + s].open) xcall(A_EXT0 + s, EV_TICK, 0, 0, 0, 0);
}

/* ------------------------------------------------------------------ */
/* Terminal                                                            */
/* ------------------------------------------------------------------ */
#define TCMAX 78                 /* widest console: LeactedCmd, full screen */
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
enum { TJ_NONE, TJ_PING, TJ_LOOKUP, TJ_WGET, TJ_DHCP, TJ_LGET };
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
    u32 n = fref_load(&f, tbuf, FS_SLOT);
    if (n != f.size) return "Disk read error.";
    return lg_store(a, tbuf, n, state);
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
        if (lg_installed(lg_apps[i].name) < 0) continue;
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
                tprintf("%s %-14s %-5s %s\n", lg_installed(lg_apps[i].name) >= 0 ? "*" : " ", lg_apps[i].name, lg_apps[i].ver, lg_apps[i].desc);
            tputs("Update installed apps with: leact-get update\n");
            tjob = TJ_NONE; return;
        }
        if (lg_op == LGO_INFO) {
            int i = lg_find(lg_arg);
            if (i < 0) tprintf("No app called %s in the repository.\n", lg_arg);
            else tprintf("%s  version %s\n%s\nfile: %s\nInstalled: %s\n", lg_apps[i].name, lg_apps[i].ver[0] ? lg_apps[i].ver : "?", lg_apps[i].desc, lg_apps[i].file, lg_installed(lg_apps[i].name) < 0 ? "no" : "yes");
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
        int ins = lg_installed(lg_apps[i].name);
        tprintf("Installed: %s\n", ins < 0 ? "no" : "yes");
        return;
    }
    if (!kstrcmp(sub, "remove") || !kstrcmp(sub, "uninstall")) {
        if (ac < 3) { tputs("Usage: leact-get remove NAME\n"); return; }
        int ins = lg_installed(av[2]);
        if (ins < 0) { tprintf("%s is not installed.\n", av[2]); return; }
        char nm[FS_NAME]; kstrcpy(nm, fsdir[ins].name, sizeof nm);
        int r = fs_delete(ins);
        if (r < 0) tputs("Disk write failed!\n"); else tprintf("Removed %s.\n", nm);
        return;
    }
    if (!kstrcmp(sub, "update") || !kstrcmp(sub, "upgrade")) {
        if (lg_use_remote()) { lg_remote_start(LGO_UPDATE, ac > 2 ? av[2] : 0); return; }
        if (lg_load(&repo) < 0) return;
        int done = 0, checked = 0;
        for (int i = 0; i < lg_n; i++) {
            if (ac > 2 && !tp_ieq(lg_apps[i].name, av[2])) continue;
            if (lg_installed(lg_apps[i].name) < 0) continue;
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
static void set_cmd_mode(int on) {
    cmd_mode = on; tc_n = on ? TCMAX : 56; tr_n = on ? 46 : 29;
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
    tputs(" theme xp|unity|kde  beep [hz]  super  clear\n");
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
        tputs("LeactedOS XP Edition 3.0 (640x480)\nFrom-scratch hobby OS, rebuilt & upgraded.\n");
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
    else if (!kstrcmp(c, "theme")) {
        int t = -1;
        if (ac >= 2) {
            if (!kstrcmp(av[1], "xp")) t = TH_XP;
            else if (!kstrcmp(av[1], "unity") || !kstrcmp(av[1], "ubuntu")) t = TH_UNITY;
            else if (!kstrcmp(av[1], "kde")) t = TH_KDE;
        }
        if (t < 0) { tprintf("Current theme: %s\nUsage: theme xp | unity | kde\n", themes[th_id].name); return; }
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
        fill_circle(x + w - 24, ry + 26, 5, C_DARK); fill_circle(x + w - 24, ry + 26, 4, C_LIGHT);
        if (sel) fill_circle(x + w - 24, ry + 26, 2, RGB(49, 106, 197));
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
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Only LeactedFS files can be deleted.", sizeof fm_msg); return; }
    if (fm_sel < 0 || fm_sel >= fm_n) { kstrcpy(fm_msg, "Select a file first.", sizeof fm_msg); return; }
    struct dent *e = &fm_ents[fm_sel];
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
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "New files go on LeactedFS (R: or its drive).", sizeof fm_msg); return; }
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
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Folders can only be made on LeactedFS.", sizeof fm_msg); return; }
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
static struct { int kind, cut, slot; struct fref f; } clip;        /* kind: 0 empty, 1 LeactedFS item, 2 file on a FAT drive */
static char clip_msg[72];
/* paste the clipboard into a LeactedFS folder (slot+1, 0 = top level); returns a message and the new slot (or -1) */
static const char *clip_paste(int parent, int *out) {
    *out = -1;
    char nm[FS_NAME];
    if (clip.kind == 0) return "Nothing to paste. Copy or cut something first.";
    if (clip.kind == 2) {
        u32 n = fref_load(&clip.f, fm_tmp, fs_slot_limit);
        if (fs_unique(parent, clip.f.name, nm) < 0) return "Too many copies of that name.";
        int i = fs_create_in(parent, nm);
        if (i < 0) { ksnprintf(clip_msg, sizeof clip_msg, "LeactedFS is full (%d files).", fs_max_files); return clip_msg; }
        int r = fs_store(i, fm_tmp, n); *out = i;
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
        if (cut) { kstrcpy(fm_msg, "FAT drives are read-only: use Copy.", sizeof fm_msg); return; }
        if (e->isdir) { kstrcpy(fm_msg, "Folders on FAT drives cannot be copied yet.", sizeof fm_msg); return; }
        clip.kind = 2; clip.cut = 0; clip.f.kind = 2; clip.f.drive = fm_drive; clip.f.cluster = e->cluster; clip.f.size = e->size;
        kstrcpy(clip.f.name, e->name, sizeof clip.f.name);
    }
    ksnprintf(fm_msg, sizeof fm_msg, "%s %s - now Paste it in a folder.", cut ? "Cut" : "Copied", e->name);
}
static void fm_paste(void) {
    if (!fm_is_leacted()) { kstrcpy(fm_msg, "Open a LeactedFS folder (R: or its drive) to paste.", sizeof fm_msg); return; }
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
    draw_str_c(x + w / 2, y + 106, "XP Edition 3.0", RGB(0, 70, 190));
    draw_str_c(x + w / 2, y + 118, "From-scratch hobby OS", C_DARK);
    rect(x + 10, y + 132, w - 20, 1, C_DARK);
    u32 s = ticks / 100;
    drawf(x + 14, y + 142, C_TEXT, "Display : 640x480, 32-bit color");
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
        fill_circle(x + 18, ry + 5, 5, C_DARK); fill_circle(x + 18, ry + 5, 4, C_LIGHT);
        if (sel) fill_circle(x + 18, ry + 5, 2, RGB(49, 106, 197));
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
    char b[96];
    int n = ksnprintf(b, sizeof b, "theme=%d\nicons=%d\nterm=%d\nvol=%d\nmute=%d\nchime=%d\n", th_id, show_icons, term_color_idx, au_vol, au_mute, au_chime);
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
    char b[97]; u32 n = fsdir[i].size > 96 ? 96 : fsdir[i].size;
    memcpy(b, fsdata[i], n); b[n] = 0;
    for (char *p = b; *p;) {
        if (!memcmp(p, "vol=", 4)) { int v = 0; for (const char *q = p + 4; *q >= '0' && *q <= '9'; q++) v = v * 10 + (*q - '0'); if (v <= 100) au_vol = v; }
        else if (!memcmp(p, "mute=", 5) && (p[5] == '0' || p[5] == '1')) au_mute = p[5] - '0';
        else if (!memcmp(p, "chime=", 6) && (p[6] == '0' || p[6] == '1')) au_chime = p[6] - '0';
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
        fill_circle(x + 18, y + 14, 2, RGB(221, 72, 20));
    } else {
        gradient_v(x + 1, y + 1, 62, 9, t->ta1, t->ta2);
        gradient_v(x + 1, y + 28, 62, 7, RGB(214, 220, 232), RGB(160, 170, 190));
        rect(x + 1, y + 28, 12, 7, RGB(60, 110, 190));
    }
}
#define SET_ROW(i) (24 + (i) * 46)
static void settings_draw(int x, int y, int w, int h) {
    draw_str(x + 8, y + 8, "Appearance", C_TEXT);
    for (int i = 0; i < N_THEMES; i++) {
        int ry = y + SET_ROW(i);
        int sel = th_id == i;
        rect(x + 6, ry, w - 12, 42, sel ? RGB(255, 255, 255) : C_FACE);
        frame(x + 6, ry, w - 12, 42, sel ? RGB(49, 106, 197) : C_DARK);
        theme_preview(x + 12, ry + 3, i);
        draw_str(x + 88, ry + 8, themes[i].name, C_TEXT);
        draw_str(x + 88, ry + 22, themes[i].blurb, C_DARK);
        fill_circle(x + w - 24, ry + 21, 6, C_DARK);
        fill_circle(x + w - 24, ry + 21, 5, C_LIGHT);
        if (sel) fill_circle(x + w - 24, ry + 21, 3, RGB(49, 106, 197));
    }
    frame(x + 12, y + 168, 14, 14, C_DARK); rect(x + 13, y + 169, 12, 12, C_LIGHT);
    if (show_icons) { line(x + 15, y + 175, x + 18, y + 179, C_BLACK); line(x + 18, y + 179, x + 24, y + 171, C_BLACK); line(x + 15, y + 174, x + 18, y + 178, C_BLACK); line(x + 18, y + 178, x + 24, y + 170, C_BLACK); }
    draw_str(x + 34, y + 171, "Show desktop icons", C_TEXT);
    draw_str(x + 8, y + 194, "Terminal text color", C_TEXT);
    for (int i = 0; i < 4; i++) {
        rect(x + 12 + i * 40, y + 208, 32, 18, term_cols[i]);
        frame(x + 12 + i * 40, y + 208, 32, 18, i == term_color_idx ? RGB(255, 0, 255) : C_DARK);
    }
    drawf(x + 8, y + h - 20, C_DARK, "%s", set_msg[0] ? set_msg : "Settings are kept in SETTINGS.CFG");
    button(x + w - 74, y + h - 30, 62, 22, "Close", 0);
}
static void settings_click(int rx, int ry) {
    int w = CW(A_SETTINGS), h = CH(A_SETTINGS);
    for (int i = 0; i < N_THEMES; i++)
        if (inrect(rx, ry, 6, SET_ROW(i), w - 12, 42)) { theme_apply(i); settings_save(); return; }
    if (inrect(rx, ry, 12, 168, 150, 14)) { show_icons = !show_icons; settings_save(); return; }
    for (int i = 0; i < 4; i++)
        if (inrect(rx, ry, 12 + i * 40, 208, 32, 18)) { term_color_idx = i; settings_save(); return; }
    if (inrect(rx, ry, w - 74, h - 30, 62, 22)) close_app(A_SETTINGS);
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
    u32 used_kb = (u32)((sizeof back + sizeof bgimg + sizeof fsdata + sizeof canvas + sizeof tg + sizeof app_mem + sizeof app_tmp + 65536) / 1024);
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
    if (tjob == TJ_WGET || tjob == TJ_LGET) http_cancel();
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

/* ---------------------------- Browser ------------------------------ */
#define BR_TXT 98304
#define BR_ROWS 4000
#define BR_LINKS 200
#define BR_TB 30                    /* toolbar height */
#define BR_SB 18                    /* status bar height */
enum { BK_NORMAL, BK_H1, BK_H2, BK_H3, BK_PRE, BK_HR };
struct brow { u32 off; u16 len; u8 kind, indent, align, big, hasbg; i32 bg; };   /* align: 0 left 2 centre 3 right */
static char br_t[BR_TXT]; static u8 br_lk[BR_TXT], br_bd[BR_TXT];   /* br_bd bits: 1 bold, 2 link without underline, 4 underline */
static i32 br_fg[BR_TXT];                                            /* text colour, CSS_NONE = default */
/* CSS state of the element being laid out */
static struct cel br_stk[CSS_MAXDEPTH]; static int br_sd;
static i32 br_fgc = CSS_NONE, br_bgc = CSS_NONE, br_pagebg = CSS_NONE;
static int br_big, br_align, br_cind, br_hide, br_xform, br_deco, br_nolist, br_sbold, br_pretag;
static struct brow br_rows[BR_ROWS];
static int br_nrows, br_col, br_lastsp, br_cols = 70, br_full, br_txt_lim = BR_TXT - 64, br_row_lim = BR_ROWS - 4;
static u32 br_n, br_rs;
static int br_bk, br_ind, br_pre, br_bold, br_cur_link, br_intitle, br_depth, br_ol[4], br_cnt[4];
static char br_links[BR_LINKS][160]; static int br_nlinks;
static char br_title[64], br_base[320], br_url[320], br_addr[320], br_status[80], br_wtitle[96];
static char br_hist[12][320];
static int br_nh, br_alen, br_focus = 1, br_scroll, br_sel = 1;     /* br_sel: the address bar text is selected */

static int br_eind(void) { int v = br_ind + br_cind; return v > 60 ? 60 : v; }
static void br_push(u32 off, int len, int kind, int ind) {
    if (br_nrows >= br_row_lim) { br_full = 1; return; }
    struct brow *r = &br_rows[br_nrows];
    r->off = off; r->len = (u16)len; r->kind = (u8)kind; r->indent = (u8)ind;
    r->align = (u8)(len ? br_align : 0); r->big = (u8)(len ? br_big : 0);
    r->hasbg = (u8)(br_bgc != CSS_NONE && kind != BK_HR); r->bg = br_bgc;
    br_nrows++;
}
static void br_endrow(void) {
    int len = (int)(br_n - br_rs);
    if (!br_pre) while (len > 0 && br_t[br_rs + (u32)len - 1] == ' ') len--;
    if (len > 0 || (br_pre && br_n > br_rs)) br_push(br_rs, len, br_bk, br_eind());
    br_rs = br_n; br_col = 0; br_lastsp = -1;
}
static void br_blank(void) {
    br_endrow();
    if (br_nrows && br_rows[br_nrows - 1].len) br_push(br_n, 0, 0, 0);
}
static void br_put(unsigned char c) {
    if (br_full || br_n >= (u32)br_txt_lim) { br_full = 1; return; }
    if (br_hide && !br_intitle) return;
    if (br_intitle) {
        int l = slen(br_title);
        if (c < 32) c = ' ';
        if (!(c == ' ' && (l == 0 || br_title[l - 1] == ' ')) && l < 62) { br_title[l] = (char)c; br_title[l + 1] = 0; }
        return;
    }
    if (br_pre) {
        if (c == '\r') return;
        if (c == '\n') { if (br_n == br_rs) br_push(br_n, 0, br_bk, br_eind()); else br_endrow(); return; }
        if (c == '\t') { for (int k = 0; k < 4; k++) br_put(' '); return; }
    } else if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        if (br_n == br_rs || br_t[br_n - 1] == ' ') return;
        c = ' ';
    }
    if (c < 32 || c > 126) c = '?';
    if (br_xform == 1 && c >= 'a' && c <= 'z') c = (unsigned char)(c - 32);
    else if (br_xform == 2 && c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
    br_t[br_n] = (char)c; br_lk[br_n] = (u8)br_cur_link; br_fg[br_n] = br_fgc;
    br_bd[br_n] = (u8)((br_bold > 0 || br_sbold ? 1 : 0) | (br_cur_link ? (br_deco == 1 ? 2 : 0) : (br_deco == 2 ? 4 : 0)));
    br_n++; br_col++;
    if (c == ' ' && !br_pre) br_lastsp = (int)br_n - 1;
    int limit = (br_cols - br_eind()) / (br_big ? 2 : 1);
    if (limit < 8) limit = 8;
    if (br_col > limit) {
        if (!br_pre && br_lastsp >= (int)br_rs) {
            br_push(br_rs, br_lastsp - (int)br_rs, br_bk, br_eind());
            br_rs = (u32)br_lastsp + 1; br_col = (int)(br_n - br_rs); br_lastsp = -1;
        } else {
            br_push(br_rs, (int)(br_n - 1 - br_rs), br_bk, br_eind());
            br_rs = br_n - 1; br_col = 1; br_lastsp = -1;
        }
    }
}
static void br_text(const char *s) { while (*s) br_put((unsigned char)*s++); }
static void br_cp(u32 cp) {
    if (cp < 128) { br_put((unsigned char)cp); return; }
    switch (cp) {
    case 0xA0: br_put(' '); break;
    case 0x2018: case 0x2019: case 0x2032: br_put('\''); break;
    case 0x201C: case 0x201D: br_put('"'); break;
    case 0x2013: case 0x2014: br_put('-'); break;
    case 0x2026: br_text("..."); break;
    case 0x2022: case 0xB7: br_put('*'); break;
    case 0xA9: br_text("(c)"); break;
    case 0xAB: br_text("<<"); break;
    case 0xDF: br_text("ss"); break;
    case 0xBB: br_text(">>"); break;
    default:
        if (cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) {      /* accented Latin letters -> plain letters */
            static const char base[] = "AAAAAAACEEEEIIIIDNOOOOO*OUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
            br_put((unsigned char)base[cp - 0xC0]);
        } else br_put('?');
    }
}
static u32 br_entity(const u8 *d, u32 n, u32 i, u32 *adv) {       /* d[i] == '&'; 0 if it is not an entity */
    u32 j = i + 1; char nm[10]; int l = 0;
    while (j < n && d[j] != ';' && l < 9 && d[j] > ' ') nm[l++] = (char)d[j++];
    if (j >= n || d[j] != ';' || !l) return 0;
    nm[l] = 0; *adv = j - i + 1;
    if (nm[0] == '#') {
        u32 v = 0;
        if (nm[1] == 'x' || nm[1] == 'X') { for (int k = 2; k < l; k++) { char c = nm[k]; v = v * 16 + (u32)(c <= '9' ? c - '0' : (c | 32) - 'a' + 10); } }
        else for (int k = 1; k < l; k++) v = v * 10 + (u32)(nm[k] - '0');
        return v ? v : '?';
    }
    static const struct { const char *n; u32 cp; } tab[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", 0xA0 }, { "copy", 0xA9 },
        { "mdash", 0x2014 }, { "ndash", 0x2013 }, { "hellip", 0x2026 }, { "laquo", 0xAB }, { "raquo", 0xBB },
        { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "ldquo", 0x201C }, { "rdquo", 0x201D }, { "bull", 0x2022 }, { "middot", 0xB7 },
    };
    for (unsigned k = 0; k < sizeof tab / sizeof tab[0]; k++) if (!kstrcmp(nm, tab[k].n)) return tab[k].cp;
    return '?';
}
static u32 br_utf8(const u8 *d, u32 n, u32 i, u32 *adv) {
    u8 c = d[i]; int l = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    u32 cp = l == 2 ? (u32)(c & 0x1F) : l == 3 ? (u32)(c & 0x0F) : l == 4 ? (u32)(c & 7) : c;
    if (l > 1 && i + (u32)l > n) l = 1;
    for (int k = 1; k < l; k++) { if ((d[i + (u32)k] & 0xC0) != 0x80) { l = 1; break; } cp = cp << 6 | (d[i + (u32)k] & 0x3F); }
    *adv = (u32)l;
    return l == 1 ? '?' : cp;
}
static int br_attr(const u8 *t, u32 len, const char *key, char *out, int max) {
#define WS(ch) ((ch) == ' ' || (ch) == '\t' || (ch) == '\n' || (ch) == '\r')
    u32 i = 0;
    while (i < len && !WS(t[i]) && t[i] != '/') i++;                       /* tag name */
    while (i < len) {
        while (i < len && (WS(t[i]) || t[i] == '/')) i++;
        u32 ks = i; while (i < len && t[i] != '=' && !WS(t[i]) && t[i] != '/') i++;
        u32 ke = i;
        while (i < len && WS(t[i])) i++;
        u32 vs = i, ve = i; int has = 0;
        if (i < len && t[i] == '=') {
            i++; while (i < len && WS(t[i])) i++;
            if (i < len && (t[i] == '"' || t[i] == '\'')) { u8 q = t[i++]; vs = i; while (i < len && t[i] != q) i++; ve = i; if (i < len) i++; }
            else { vs = i; while (i < len && !WS(t[i])) i++; ve = i; }
            has = 1;
        }
        int kl = slen(key);
        if (has && (int)(ke - ks) == kl) {
            int eq = 1; for (int k = 0; k < kl; k++) if (klower((char)t[ks + (u32)k]) != key[k]) eq = 0;
            if (eq) { int l = 0; for (u32 k = vs; k < ve && l < max - 1; k++) out[l++] = (char)t[k]; out[l] = 0; return 1; }
        }
    }
    return 0;
#undef WS
}

/* ------------- page model: elements, scripts and the JavaScript hooks ------------- */
#define BR_ELS 1500
#define BR_BLK 48
#define BR_RES 10
#define BR_NEW 64
#define BR_RESBUF 196608
#define BR_CREATED 100000                                     /* element numbers from here on are created by document.createElement */
struct brel {
    char tag[10], id[20], cls[40], jstyle[80];
    u32 ostart, oend, ibeg, iend;                             /* open tag [ostart, oend], content [ibeg, iend) in the page source */
    short parent; u16 enext;                                  /* parent element, index of the first element after this subtree */
    u32 jsclick, jcls, ov, ovapp, value;                      /* js heap strings: onclick code, class override, new content, appended content, input value */
    u8 ovmode, has_fn; struct jv fn;
};
static struct brel br_el[BR_ELS]; static int br_nel;
struct brblk { u8 kind; u32 at, off, len; int res; };            /* kind: 0 inline CSS, 1 external CSS, 2 inline JS, 3 external JS */
static struct brblk br_blk[BR_BLK]; static int br_nblk;
struct brres { char url[200]; u32 off, len; u8 state; };     /* state: 0 waiting, 1 loaded, 2 failed */
static struct brres br_res[BR_RES]; static int br_nres;
static u8 br_resbuf[BR_RESBUF]; static u32 br_resused;
static u8 br_page[HTTP_MAX + 1]; static u32 br_page_n; static int br_page_html;
static u32 br_swrite[BR_BLK], br_late;                       /* document.write output per script, and written after loading */
static char br_wbuf[8192]; static int br_wn;
struct brnew { char tag[12], id[20], jstyle[80]; u32 html, jcls; };
static struct brnew br_new[BR_NEW]; static int br_nnew;
static int br_ecount, br_cur_ei = -1, br_pending_ov = -1, br_noelem;
static int br_js_on, br_js_dirty, br_loadq_n; static struct jv br_loadq[8];
static char br_page_url[330]; static int br_swrite_after_load, br_res_cur, br_trunc, br_click_prevent;
static char br_jserr[160], br_jstitle[80], br_done_status[80], br_alert[100];
static int kmemcmp(const void *a, const void *b, size_t n) { const u8 *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }
static void br_js_click(int ei);
static int br_viewh(void);
static void br_go(const char *in, int push);
static char br_nav[330];                                      /* location.href was set: go there after the script finished */
static void br_frag(const char *html, int n);
static int br_is_void(const char *nm);
static int br_is_block(const char *nm) {
    static const char *const names[] = { "div", "p", "ul", "ol", "li", "pre", "blockquote", "section", "article", "header", "footer", "nav", "main",
        "aside", "form", "table", "tr", "td", "th", "dl", "dt", "dd", "address", "figure", "figcaption", "details", "summary", "center",
        "body", "html", "fieldset", "h1", "h2", "h3", "h4", "h5", "h6", "hr", "br" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (!kstrcmp(nm, names[i])) return 1;
    return 0;
}
static int br_is_void(const char *nm) {
    static const char *const names[] = { "br", "hr", "img", "input", "meta", "link", "area", "base", "col", "embed", "param", "source", "track", "wbr" };
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++) if (!kstrcmp(nm, names[i])) return 1;
    return 0;
}
/* copy the CSS of the element on top of the stack into the layout state */
static void br_apply_state(void) {
    static const struct cstyle none = { .fg = CSS_NONE, .bg = CSS_NONE };
    const struct cstyle *s = br_sd > 0 ? &br_stk[br_sd - 1].st : &none;
    br_fgc = s->fg; br_big = s->big; br_align = s->align; br_cind = s->cind; br_hide = s->hidden; br_xform = s->xform;
    br_deco = s->deco; br_nolist = s->nolist; br_sbold = s->bold; br_pre = br_pretag || s->pre;
    br_bgc = CSS_NONE;
    for (int i = br_sd - 1; i >= 0; i--) if (br_stk[i].st.bg != CSS_NONE) { br_bgc = br_stk[i].st.bg; break; }
}
static void br_tn(const char *nm, char *out) {            /* tag name as stored in the CSS stack (9 characters at most) */
    int i = 0; for (; nm[i] && i < 9; i++) out[i] = nm[i];
    out[i] = 0;
}
/* the structural effects of a tag (rows, lists, links...) - the part that does not depend on CSS */
static void br_unent(char *dst, const char *src, int max) {      /* &quot; &amp; &lt; &gt; &#39; in attribute text */
    int o = 0;
    for (int i = 0; src[i] && o < max - 1; i++) {
        if (src[i] == '&') {
            if (n_starts(src + i, "&quot;")) { dst[o++] = '"'; i += 5; continue; }
            if (n_starts(src + i, "&amp;")) { dst[o++] = '&'; i += 4; continue; }
            if (n_starts(src + i, "&lt;")) { dst[o++] = '<'; i += 3; continue; }
            if (n_starts(src + i, "&gt;")) { dst[o++] = '>'; i += 3; continue; }
            if (n_starts(src + i, "&#39;") || n_starts(src + i, "&apos;")) { dst[o++] = '\''; i += src[i + 2] == '3' ? 4 : 5; continue; }
        }
        dst[o++] = src[i];
    }
    dst[o] = 0;
}
static void br_pop_trailing(void) { while (br_n > br_rs && br_t[br_n - 1] == ' ') br_n--; }
static void br_legacy(const char *nm, int nl, int closing, const u8 *t, u32 len) {
#define IS(x) (!kstrcmp(nm, x))
    if (IS("br")) { if (br_n == br_rs) br_push(br_n, 0, br_bk, br_eind()); else br_endrow(); }
    else if (nl == 2 && nm[0] == 'h' && nm[1] >= '1' && nm[1] <= '6') {
        br_blank(); br_bk = closing ? BK_NORMAL : nm[1] == '1' ? BK_H1 : nm[1] <= '3' ? BK_H2 : BK_H3; br_bold = closing ? 0 : 1;
    }
    else if (IS("ul") || IS("ol")) {
        if (!closing) { if (br_depth < 4) { br_ol[br_depth] = IS("ol"); br_cnt[br_depth] = 0; br_depth++; br_ind += 2; } br_endrow(); }
        else { br_endrow(); if (br_depth > 0) { br_depth--; br_ind -= 2; } if (br_depth == 0) br_blank(); }
    }
    else if (IS("li")) {
        if (!closing) {
            br_endrow();
            char b[12]; int d = br_depth > 0 ? br_depth - 1 : 0;
            if (br_nolist) b[0] = 0;
            else if (br_depth && br_ol[d]) ksnprintf(b, sizeof b, "%d. ", ++br_cnt[d]); else kstrcpy(b, "* ", sizeof b);
            br_text(b);
        }
    }
    else if (IS("blockquote")) { br_blank(); br_ind += closing ? -4 : 4; if (br_ind < 0) br_ind = 0; if (br_ind > 24) br_ind = 24; }
    else if (IS("p") || IS("dl") || IS("form") || IS("center") || IS("table")) br_blank();
    else if (IS("div") || IS("section") || IS("article") || IS("header") || IS("footer") || IS("nav") || IS("main") || IS("aside") ||
             IS("address") || IS("figure") || IS("figcaption") || IS("details") || IS("summary") || IS("dt") || IS("dd")) br_endrow();
    else if (IS("tr")) br_endrow();
    else if (IS("td") || IS("th")) { if (!closing) { if (br_n > br_rs) br_text(" | "); if (IS("th")) br_bold = 1; } else if (IS("th")) br_bold = 0; }
    else if (IS("pre")) { br_blank(); br_pretag = !closing; br_bk = closing ? BK_NORMAL : BK_PRE; }
    else if (IS("hr")) { br_blank(); br_push(br_n, 0, BK_HR, 0); }
    else if (IS("b") || IS("strong")) { br_bold += closing ? -1 : 1; if (br_bold < 0) br_bold = 0; }
    else if (IS("title")) br_intitle = !closing;
    else if (IS("a")) {
        if (closing) br_cur_link = 0;
        else {
            char h[200];
            br_cur_link = 0;
            if (br_attr(t, len, "href", h, sizeof h) && h[0] && h[0] != '#' && !n_starts(h, "mailto:") && br_nlinks < BR_LINKS - 1) {
                if (n_starts(h, "javascript:")) {
                    if (br_js_on) { kstrcpy(br_links[br_nlinks + 1], "js!", 4); br_unent(br_links[br_nlinks + 1] + 3, h + 11, (int)sizeof br_links[0] - 3); br_cur_link = ++br_nlinks; }
                } else {
                    url_join(br_base, h, br_links[br_nlinks + 1], sizeof br_links[0]);
                    br_cur_link = ++br_nlinks;
                }
            }
        }
    }
    else if (IS("button")) { if (!closing) { br_put('['); br_put(' '); } else { br_pop_trailing(); br_put(' '); br_put(']'); } }
    else if (IS("input")) {
        char ty[16] = "text", val[60] = "";
        br_attr(t, len, "type", ty, sizeof ty); br_attr(t, len, "value", val, sizeof val);
        if (br_cur_ei >= 0 && br_cur_ei < br_nel && br_el[br_cur_ei].value) kstrcpy(val, js_heap + br_el[br_cur_ei].value, sizeof val);
        for (char *p = ty; *p; p++) *p = klower(*p);
        if (!kstrcmp(ty, "hidden")) { }
        else if (!kstrcmp(ty, "button") || !kstrcmp(ty, "submit") || !kstrcmp(ty, "reset")) { br_put('['); br_put(' '); br_text(val[0] ? val : !kstrcmp(ty, "reset") ? "Reset" : "Submit"); br_put(' '); br_put(']'); }
        else if (!kstrcmp(ty, "checkbox") || !kstrcmp(ty, "radio")) { char ck[4]; int on = br_attr(t, len, "checked", ck, sizeof ck); br_text(!kstrcmp(ty, "radio") ? (on ? "(o)" : "( )") : (on ? "[x]" : "[ ]")); }
        else { br_put('['); if (val[0]) br_text(val); else for (int k = 0; k < 12; k++) br_put('_'); br_put(']'); }
    }
    else if (IS("img")) {
        char alt[60];
        if (!br_attr(t, len, "alt", alt, sizeof alt) || !alt[0]) kstrcpy(alt, "image", sizeof alt);
        br_put('['); br_text(alt); br_put(']');
    }
#undef IS
}
/* old-style attributes become inline CSS: bgcolor, text, color (font), align */
static void br_legacy_css(const char *nm, const u8 *t, u32 len, char *out, int max) {
    char v[40]; int o = 0; out[0] = 0;
    static const struct { const char *tag, *attr, *prop; } map[] = {
        { "body", "bgcolor", "background-color" }, { "body", "text", "color" }, { "font", "color", "color" },
        { "table", "bgcolor", "background-color" }, { "tr", "bgcolor", "background-color" },
        { "td", "bgcolor", "background-color" }, { "th", "bgcolor", "background-color" },
    };
    for (unsigned i = 0; i < sizeof map / sizeof map[0]; i++) {
        if (kstrcmp(nm, map[i].tag) || !br_attr(t, len, map[i].attr, v, sizeof v) || !v[0]) continue;
        int hex = slen(v) == 6; for (int k = 0; hex && k < 6; k++) if (css_hex((unsigned char)v[k]) < 0) hex = 0;
        o += ksnprintf(out + o, max - o, "%s:%s%s;", map[i].prop, hex ? "#" : "", v);
    }
    if (br_attr(t, len, "align", v, sizeof v) && (!kstrcmp(v, "center") || !kstrcmp(v, "right") || !kstrcmp(v, "left")) && !br_is_void(nm))
        o += ksnprintf(out + o, max - o, "text-align:%s;", v);
}
static struct brel *br_el_of(int ei) { return ei >= 0 && ei < br_nel ? &br_el[ei] : NULL; }
static void br_tag(const u8 *t, u32 len) {
    int closing = 0; u32 i = 0;
    if (len && t[0] == '/') { closing = 1; i = 1; }
    char nm[12]; int nl = 0;
    while (i < len && nl < 11 && ((t[i] >= 'a' && t[i] <= 'z') || (t[i] >= 'A' && t[i] <= 'Z') || (t[i] >= '0' && t[i] <= '9'))) nm[nl++] = klower((char)t[i++]);
    nm[nl] = 0;
    if (!nl) return;
    char tn[10]; br_tn(nm, tn);
    int blockish = br_is_block(nm);
    int ei = closing ? -1 : br_cur_ei;
    struct brel *E = br_el_of(ei);
    if (closing) {
        int idx = -1;
        for (int k = br_sd - 1; k >= 0; k--) if (!kstrcmp(br_stk[k].tag, tn)) { idx = k; break; }
        if (idx < 0) { if (!br_hide || br_intitle) br_legacy(nm, nl, 1, t, len); return; }
        const struct cstyle st = br_stk[idx].st;
        struct brel *PE = br_el_of(br_stk[idx].ei);
        if (PE && PE->ovapp && !br_hide) br_frag(js_heap + PE->ovapp, js_len(js_heap + PE->ovapp));      /* things added with appendChild */
        if (!br_hide || br_intitle) {
            int skip = st.disp == 2 && blockish && kstrcmp(nm, "li") && kstrcmp(nm, "td") && kstrcmp(nm, "th");
            if (!skip) br_legacy(nm, nl, 1, t, len);
            if (st.vbot && blockish) br_blank();
            if (st.disp == 1 && !blockish) br_endrow();
        }
        for (int k = br_sd - 1; k >= idx; k--) if (br_stk[k].jslink) br_cur_link = 0;
        br_sd = idx; br_apply_state();
        return;
    }
    if (br_is_void(nm)) {                                           /* no style stack, but img/br/hr/input still need their effects */
        if (!br_hide) {
            int own = 0;
            if (E && (E->jsclick || E->has_fn) && !br_cur_link && br_nlinks < BR_LINKS - 1) { ksnprintf(br_links[br_nlinks + 1], sizeof br_links[0], "js:%d", ei); br_cur_link = ++br_nlinks; own = 1; }
            br_legacy(nm, nl, 0, t, len);
            if (own) br_cur_link = 0;
        }
        return;
    }
    /* open tags that close an earlier open tag of their kind */
    if (br_sd > 0) {
        const char *top = br_stk[br_sd - 1].tag;
        int same = !kstrcmp(top, tn) && (!kstrcmp(nm, "p") || !kstrcmp(nm, "li") || !kstrcmp(nm, "dt") || !kstrcmp(nm, "dd") || !kstrcmp(nm, "option"));
        int cell = (!kstrcmp(top, "td") || !kstrcmp(top, "th")) && (!kstrcmp(nm, "td") || !kstrcmp(nm, "th") || !kstrcmp(nm, "tr"));
        if (same || cell) { br_sd--; if (cell && !kstrcmp(nm, "tr") && br_sd > 0 && !kstrcmp(br_stk[br_sd - 1].tag, "tr")) br_sd--; br_apply_state(); }
        else if (!kstrcmp(nm, "tr") && !kstrcmp(top, "tr")) { br_sd--; br_apply_state(); }
    }
    /* the style of this element */
    char id[24] = "", cls[60] = "", sty[200] = "", inl[300];
    br_attr(t, len, "id", id, sizeof id); br_attr(t, len, "class", cls, sizeof cls); br_attr(t, len, "style", sty, sizeof sty);
    if (E && E->jcls) kstrcpy(cls, js_heap + E->jcls, sizeof cls);
    br_legacy_css(nm, t, len, inl, sizeof inl);
    int il = slen(inl); kstrcpy(inl + il, sty, (int)sizeof inl - il); il = slen(inl);
    if (E && E->jstyle[0]) { if (il && inl[il - 1] != ';') inl[il++] = ';'; kstrcpy(inl + il, E->jstyle, (int)sizeof inl - il); il = slen(inl); }
    struct cstyle st;
    if (br_sd < CSS_MAXDEPTH) {
        struct cel *e = &br_stk[br_sd];
        css_el_init(e, nm, nl, id, slen(id), cls, slen(cls));
        e->ei = (short)ei;
        css_compute(&st, br_sd > 0 ? &br_stk[br_sd - 1].st : NULL, br_stk, br_sd, inl, il);
        if (!kstrcmp(nm, "body") || !kstrcmp(nm, "html")) { if (st.bg != CSS_NONE) br_pagebg = st.bg; st.bg = CSS_NONE; }
        e->st = st;
    } else memset(&st, 0, sizeof st), st.fg = st.bg = CSS_NONE;
    if (!st.hidden || kstrcmp(nm, "title") == 0) {
        int plain = st.disp == 2 && blockish && kstrcmp(nm, "li") && kstrcmp(nm, "td") && kstrcmp(nm, "th");
        if (st.vtop && blockish) br_blank();
        if (st.disp == 1 && !blockish) br_endrow();
        br_nolist = st.nolist;                                   /* a list item takes its own list-style */
        if (!plain) br_legacy(nm, nl, 0, t, len);
        if (E && (E->jsclick || E->has_fn) && br_sd < CSS_MAXDEPTH && kstrcmp(nm, "a") && !br_cur_link && br_nlinks < BR_LINKS - 1) {
            ksnprintf(br_links[br_nlinks + 1], sizeof br_links[0], "js:%d", ei); br_cur_link = ++br_nlinks; br_stk[br_sd].jslink = 1;
        } else if (E && (E->jsclick || E->has_fn) && !kstrcmp(nm, "a") && br_cur_link && br_sd < CSS_MAXDEPTH) {
            ksnprintf(br_links[br_cur_link], sizeof br_links[0], "js:%d", ei);                /* an onclick on a link: the handler runs first */
        }
        if (E && E->ovmode && br_sd < CSS_MAXDEPTH) br_pending_ov = ei;
    } else if (!kstrcmp(nm, "a")) br_cur_link = 0;
    if (br_sd < CSS_MAXDEPTH) br_sd++;
    br_apply_state();
}
static void br_html(const u8 *d, u32 n) {
    u32 i = 0;
    while (i < n && !br_full) {
        u8 c = d[i];
        if (c == '<' && i + 1 < n && (d[i + 1] == '!' || d[i + 1] == '/' || d[i + 1] == '?' || ((d[i + 1] | 32) >= 'a' && (d[i + 1] | 32) <= 'z'))) {
            if (d[i + 1] == '!' && i + 3 < n && d[i + 2] == '-' && d[i + 3] == '-') {          /* comment */
                i += 4; while (i + 2 < n && !(d[i] == '-' && d[i + 1] == '-' && d[i + 2] == '>')) i++;
                i += 3; continue;
            }
            u32 j = i + 1; u8 q = 0;
            while (j < n) { if (q) { if (d[j] == q) q = 0; } else if (d[j] == '"' || d[j] == '\'') q = d[j]; else if (d[j] == '>') break; j++; }
            if (d[i + 1] != '!' && d[i + 1] != '?') {
                int closing = d[i + 1] == '/';
                br_cur_ei = (!closing && !br_noelem) ? br_ecount : -1;
                int my_ei = br_cur_ei;
                if (!closing && !br_noelem) br_ecount++;
                br_pending_ov = -1;
                br_tag(d + i + 1, j > i + 1 ? j - i - 1 : 0);
                br_cur_ei = -1;
                int sc = n_starts((const char *)d + i + 1, "script"), st = n_starts((const char *)d + i + 1, "style");
                if (sc || st) {                                                              /* skip the code */
                    const char *end = sc ? "</script" : "</style";
                    u32 k = j + 1;
                    while (k < n && !(d[k] == '<' && n_starts((const char *)d + k, end))) k++;
                    while (k < n && d[k] != '>') k++;
                    if (sc && !br_noelem) {                                                  /* what document.write put here */
                        int idx = 0, found = -1;
                        for (int b = 0; b < br_nblk; b++) if (br_blk[b].kind >= 2) { if (br_blk[b].at == i) { found = b; break; } idx++; }
                        (void)idx;
                        if (found >= 0 && br_swrite[found]) br_frag(js_heap + br_swrite[found], js_len(js_heap + br_swrite[found]));
                    }
                    i = k + 1; continue;
                }
                if (br_pending_ov >= 0 && my_ei >= 0) {                                      /* content replaced by a script */
                    struct brel *E = &br_el[my_ei];
                    br_pending_ov = -1;
                    br_frag(js_heap + E->ov, js_len(js_heap + E->ov));
                    br_ecount = E->enext;                                                    /* the skipped elements still count */
                    i = E->iend > j + 1 ? E->iend : j + 1; continue;
                }
            }
            i = j + 1; continue;
        }
        if (c == '&') { u32 adv = 0, cp = br_entity(d, n, i, &adv); if (cp) { br_cp(cp); i += adv; continue; } }
        if (c >= 0x80) { u32 adv = 1, cp = br_utf8(d, n, i, &adv); br_cp(cp); i += adv; continue; }
        br_put(c); i++;
    }
}
/* lay out a piece of HTML that did not come from the page source (document.write, innerHTML, appendChild) */
static void br_frag(const char *html, int n) {
    int saved = br_noelem; br_noelem = 1;
    br_html((const u8 *)html, (u32)n);
    br_noelem = saved;
}
static void br_reset_page(void) {
    br_n = br_rs = 0; br_nrows = 0; br_col = 0; br_lastsp = -1; br_full = 0; br_bk = BK_NORMAL; br_ind = 0; br_pre = 0; br_bold = 0;
    br_cur_link = 0; br_intitle = 0; br_depth = 0; br_nlinks = 0; br_title[0] = 0; br_scroll = 0;
    br_sd = 0; br_pagebg = CSS_NONE; br_pretag = 0; br_apply_state();
    br_txt_lim = BR_TXT - 64; br_row_lim = BR_ROWS - 4;
}
static void br_notice(const char *msg) {          /* a line after the page, even when the page filled the buffers */
    br_endrow(); br_txt_lim = BR_TXT - 2; br_row_lim = BR_ROWS; br_full = 0;
    br_blank(); br_text(msg); br_endrow();
}
static void br_set_title(void) {
    if (br_title[0]) ksnprintf(br_wtitle, sizeof br_wtitle, "%s - Browser", br_title); else kstrcpy(br_wtitle, "Browser", sizeof br_wtitle);
    wins[A_BROWSER].title = br_wtitle;
}
/* ---------------------------- scanning the page --------------------------- */
static int br_is_letter(u8 c) { return (c | 32) >= 'a' && (c | 32) <= 'z'; }
/* one pass over the source: element table, <style>/<script> blocks and external files to fetch (same tokenizing as br_html) */
static void br_scan(void) {
    const u8 *d = br_page; u32 n = br_page_n, i = 0; int stk[64], sp = 0;
    br_nel = 0; br_nblk = 0; br_nres = 0; br_ecount = 0;
    while (i < n) {
        if (d[i] != '<') { i++; continue; }
        if (!(i + 1 < n && (d[i + 1] == '!' || d[i + 1] == '/' || d[i + 1] == '?' || br_is_letter(d[i + 1])))) { i++; continue; }
        if (d[i + 1] == '!' && i + 3 < n && d[i + 2] == '-' && d[i + 3] == '-') {
            i += 4; while (i + 2 < n && !(d[i] == '-' && d[i + 1] == '-' && d[i + 2] == '>')) i++;
            i += 3; continue;
        }
        u32 j = i + 1; u8 q = 0;
        while (j < n) { if (q) { if (d[j] == q) q = 0; } else if (d[j] == '"' || d[j] == '\'') q = d[j]; else if (d[j] == '>') break; j++; }
        if (d[i + 1] == '!' || d[i + 1] == '?') { i = j + 1; continue; }
        int closing = d[i + 1] == '/';
        char nm[12]; int nl = 0; u32 k = i + 1 + (u32)closing;
        while (k < n && nl < 11 && ((d[k] >= 'a' && d[k] <= 'z') || (d[k] >= 'A' && d[k] <= 'Z') || (d[k] >= '0' && d[k] <= '9'))) nm[nl++] = klower((char)d[k++]);
        nm[nl] = 0;
        if (closing) {
            char tn[10]; br_tn(nm, tn);
            for (int m = sp - 1; m >= 0; m--) if (!kstrcmp(br_el[stk[m]].tag, tn)) {
                for (int p = sp - 1; p >= m; p--) { br_el[stk[p]].iend = i; br_el[stk[p]].enext = (u16)br_ecount; }
                sp = m; break;
            }
            i = j + 1; continue;
        }
        const u8 *tg = d + i + 1; u32 tl = j > i + 1 ? j - i - 1 : 0;
        int ei = br_ecount++;
        struct brel *E = ei < BR_ELS ? &br_el[ei] : NULL;
        if (E) {
            memset(E, 0, sizeof *E);
            br_tn(nm, E->tag); br_attr(tg, tl, "id", E->id, sizeof E->id); br_attr(tg, tl, "class", E->cls, sizeof E->cls);
            E->ostart = i; E->oend = j; E->ibeg = E->iend = j + 1; E->parent = (short)(sp ? stk[sp - 1] : -1); E->enext = (u16)(ei + 1);
            char code[400];
            if (br_attr(tg, tl, "onclick", code, sizeof code)) { char dec[400]; br_unent(dec, code, sizeof dec); E->jsclick = js_newstr(dec, slen(dec)); }
            br_nel = ei + 1;
        }
        int sc = n_starts((const char *)tg, "script"), st = n_starts((const char *)tg, "style");
        if (sc || st) {
            const char *end = sc ? "</script" : "</style";
            u32 body = j + 1, e = body;
            while (e < n && !(d[e] == '<' && n_starts((const char *)d + e, end))) e++;
            u32 after = e; while (after < n && d[after] != '>') after++;
            if (E) { E->iend = e; E->enext = (u16)br_ecount; }
            char ty[40] = "", src[200] = "", media[40] = "";
            br_attr(tg, tl, "type", ty, sizeof ty); br_attr(tg, tl, "src", src, sizeof src); br_attr(tg, tl, "media", media, sizeof media);
            if (br_nblk < BR_BLK) {
                struct brblk *b = &br_blk[br_nblk];
                b->at = i; b->off = body; b->len = e - body; b->res = -1;
                if (st) {
                    if (!(media[0] && n_starts(media, "print") && !n_starts(media, "print and screen"))) { b->kind = 0; br_nblk++; }
                } else {
                    int ok = !ty[0] || n_starts(ty, "text/javascript") || n_starts(ty, "application/javascript") || n_starts(ty, "text/ecmascript");
                    if (ok && src[0] && br_nres < BR_RES) {
                        url_join(br_page_url, src, br_res[br_nres].url, sizeof br_res[0].url); br_res[br_nres].state = 0; b->kind = 3; b->res = br_nres++; br_nblk++;
                    } else if (ok && !src[0]) { b->kind = 2; br_nblk++; }
                }
            }
            i = after + 1; continue;
        }
        if (!kstrcmp(nm, "link") && br_nblk < BR_BLK && br_nres < BR_RES) {
            char rel[40] = "", href[200] = "";
            br_attr(tg, tl, "rel", rel, sizeof rel); br_attr(tg, tl, "href", href, sizeof href);
            for (char *p = rel; *p; p++) *p = klower(*p);
            if (href[0] && kstrcmp(rel, "") && (n_starts(rel, "stylesheet") || slen(rel) > 10)) {
                int is_css = 0; for (int m = 0; rel[m]; m++) if (!kmemcmp(rel + m, "stylesheet", 10)) is_css = 1;
                if (is_css) {
                    struct brblk *b = &br_blk[br_nblk++]; b->at = i; b->off = 0; b->len = 0; b->kind = 1; b->res = br_nres;
                    url_join(br_page_url, href, br_res[br_nres].url, sizeof br_res[0].url); br_res[br_nres].state = 0; br_nres++;
                }
            }
        }
        int selfclose = j > i + 1 && d[j - 1] == '/';
        if (E && !br_is_void(nm) && !selfclose && sp < 64) stk[sp++] = ei;
        i = j + 1;
    }
    for (int m = 0; m < sp; m++) { br_el[stk[m]].iend = n; br_el[stk[m]].enext = (u16)br_ecount; }
}

/* ------------------------------- the DOM for JavaScript ------------------------------- */
static int br_find_id(const char *id) {
    if (!id[0]) return -1;
    for (int k = 0; k < br_nel; k++) if (!kstrcmp(br_el[k].id, id)) return k;
    return -1;
}
static void br_jv_str(struct jv *out, const char *s, int n) { *out = js_mk(JT_STR, js_newstr(s, n)); }
static void br_escape_html(char *dst, int max, const char *src) {
    int o = 0;
    for (int i = 0; src[i] && o < max - 6; i++) {
        char c = src[i];
        if (c == '&') { memcpy(dst + o, "&amp;", 5); o += 5; } else if (c == '<') { memcpy(dst + o, "&lt;", 4); o += 4; }
        else if (c == '>') { memcpy(dst + o, "&gt;", 4); o += 4; } else dst[o++] = c;
    }
    dst[o] = 0;
}
static void br_strip_tags(char *dst, int max, const char *src, int n) {
    int o = 0, intag = 0;
    for (int i = 0; i < n && o < max - 1; i++) {
        if (src[i] == '<') { intag = 1; continue; }
        if (src[i] == '>' && intag) { intag = 0; continue; }
        if (!intag) dst[o++] = src[i];
    }
    dst[o] = 0;
    char tmp[2048]; br_unent(tmp, dst, sizeof tmp); kstrcpy(dst, tmp, max);
}
static char br_cssbuf[2200];
static const char *br_el_html(int idx, int *n) {                       /* inner HTML of an element (original text, or what a script put there) */
    static char buf[6000]; int o = 0;
    if (idx >= BR_CREATED) { struct brnew *w = &br_new[idx - BR_CREATED]; *n = w->html ? slen(js_heap + w->html) : 0; return js_heap + w->html; }
    struct brel *E = &br_el[idx];
    if (E->ovmode) { const char *p = js_heap + E->ov; o = slen(p); if (o > 5000) o = 5000; memcpy(buf, p, (size_t)o); }
    else { o = (int)(E->iend - E->ibeg); if (o > 5000) o = 5000; memcpy(buf, br_page + E->ibeg, (size_t)o); }
    if (E->ovapp) { const char *p = js_heap + E->ovapp; int l = slen(p); if (o + l > 5900) l = 5900 - o; memcpy(buf + o, p, (size_t)l); o += l; }
    buf[o] = 0; *n = o; return buf;
}
static void br_attr_of(int idx, const char *key, char *out, int max) {
    out[0] = 0;
    if (idx >= BR_CREATED) return;
    struct brel *E = &br_el[idx];
    br_attr(br_page + E->ostart + 1, E->oend - E->ostart - 1, key, out, max);
}
static char *br_jstyle_of(int idx, int *cap) {
    if (idx >= BR_CREATED) { *cap = sizeof br_new[0].jstyle; return br_new[idx - BR_CREATED].jstyle; }
    *cap = sizeof br_el[0].jstyle; return br_el[idx].jstyle;
}
/* set one property in a "prop:value;" list, replacing an old value; the oldest entries make room when it is full */
static void br_jstyle_set(char *list, int cap, const char *prop, const char *val) {
    char out[96]; int o = 0, pl = slen(prop);
    for (const char *p = list; *p;) {
        const char *e = p; while (*e && *e != ';') e++;
        int l = (int)(e - p);
        if (!(l > pl && !kmemcmp(p, prop, (size_t)pl) && p[pl] == ':') && o + l + 1 < (int)sizeof out) { memcpy(out + o, p, (size_t)l); o += l; out[o++] = ';'; }
        p = *e ? e + 1 : e;
    }
    out[o] = 0;
    if (val[0]) {
        char add[96]; int al = ksnprintf(add, sizeof add, "%s:%s;", prop, val);
        while (o + al >= cap && o > 0) { char *semi = out; while (*semi && *semi != ';') semi++; if (!*semi) { o = 0; break; } semi++; memmove(out, semi, (size_t)(o - (int)(semi - out)) + 1); o -= (int)(semi - out); }
        if (o + al < cap && al < (int)sizeof add) { memcpy(out + o, add, (size_t)al); o += al; out[o] = 0; }
    }
    kstrcpy(list, out, cap);
}
static void br_camel_to_css(char *dst, int max, const char *src) {
    int o = 0;
    for (int i = 0; src[i] && o < max - 2; i++) {
        if (src[i] >= 'A' && src[i] <= 'Z') { dst[o++] = '-'; dst[o++] = (char)(src[i] + 32); } else dst[o++] = src[i];
    }
    dst[o] = 0;
}
static void br_class_edit(int idx, const char *cls, int mode, int *has) {      /* mode 0 add, 1 remove, 2 toggle, 3 test */
    char cur[200], out[200]; int o = 0, found = 0;
    if (idx >= BR_CREATED) { struct brnew *w = &br_new[idx - BR_CREATED]; kstrcpy(cur, w->jcls ? js_heap + w->jcls : "", sizeof cur); }
    else if (br_el[idx].jcls) kstrcpy(cur, js_heap + br_el[idx].jcls, sizeof cur);
    else br_attr_of(idx, "class", cur, sizeof cur);
    int cl = slen(cls);
    for (const char *p = cur; *p;) {
        while (*p == ' ') p++;
        const char *e = p; while (*e && *e != ' ') e++;
        int l = (int)(e - p); if (!l) break;
        if (l == cl && !kmemcmp(p, cls, (size_t)l)) { found = 1; if (mode == 1 || mode == 2) { p = e; continue; } }
        if (o + l + 1 < (int)sizeof out) { memcpy(out + o, p, (size_t)l); o += l; out[o++] = ' '; }
        p = e;
    }
    if (!found && (mode == 0 || mode == 2) && o + cl + 1 < (int)sizeof out) { memcpy(out + o, cls, (size_t)cl); o += cl; out[o++] = ' '; }
    while (o && out[o - 1] == ' ') o--;
    out[o] = 0; *has = found;
    if (mode == 3) return;
    u32 v = js_newstr(out, o); if (!v) v = 0;
    if (idx >= BR_CREATED) br_new[idx - BR_CREATED].jcls = v; else br_el[idx].jcls = v;
    br_js_dirty = 1;
}
static const char *br_tag_of(int idx) { return idx >= BR_CREATED ? br_new[idx - BR_CREATED].tag : br_el[idx].tag; }
/* HTML text of an element created with createElement, for appendChild */
static void br_serialize(int idx, char *out, int max) {
    if (idx >= BR_CREATED) {
        struct brnew *w = &br_new[idx - BR_CREATED];
        if (!kstrcmp(w->tag, "#text")) { kstrcpy(out, w->html ? js_heap + w->html : "", max); return; }
        ksnprintf(out, max, "<%s%s%s%s%s%s%s>%s</%s>", w->tag, w->id[0] ? " id=\"" : "", w->id, w->id[0] ? "\"" : "", w->jcls ? " class=\"" : "", w->jcls ? js_heap + w->jcls : "",
                  w->jcls ? "\"" : "", w->html ? js_heap + w->html : "", w->tag);
        if (w->jstyle[0]) { char t[400]; ksnprintf(t, sizeof t, "<%s style=\"%s\"%s%s%s>%s</%s>", w->tag, w->jstyle, w->jcls ? " class=\"" : "", w->jcls ? js_heap + w->jcls : "", w->jcls ? "\"" : "", w->html ? js_heap + w->html : "", w->tag); kstrcpy(out, t, max); }
    } else { int n; const char *h = br_el_html(idx, &n); ksnprintf(out, max, "<%s>%s</%s>", br_el[idx].tag, h, br_el[idx].tag); }
}
static void br_append_html(int idx, const char *html) {
    int l = slen(html);
    if (idx >= BR_CREATED) {
        struct brnew *w = &br_new[idx - BR_CREATED]; int ol = w->html ? slen(js_heap + w->html) : 0;
        char *tmp = (char *)&br_cssbuf; if (ol + l >= (int)sizeof br_cssbuf) return;
        if (ol) memcpy(tmp, js_heap + w->html, (size_t)ol);
        memcpy(tmp + ol, html, (size_t)l); w->html = js_newstr(tmp, ol + l);
    } else {
        struct brel *E = &br_el[idx]; int ol = E->ovapp ? slen(js_heap + E->ovapp) : 0;
        if (ol + l >= (int)sizeof br_cssbuf) return;
        char *tmp = (char *)&br_cssbuf; if (ol) memcpy(tmp, js_heap + E->ovapp, (size_t)ol);
        memcpy(tmp + ol, html, (size_t)l); E->ovapp = js_newstr(tmp, ol + l);
    }
    br_js_dirty = 1;
}
static void br_set_content(int idx, const char *html) {
    if (idx >= BR_CREATED) { br_new[idx - BR_CREATED].html = js_newstr(html, slen(html)); return; }
    br_el[idx].ov = js_newstr(html, slen(html)); br_el[idx].ovmode = 1; br_el[idx].ovapp = 0; br_js_dirty = 1;
}
static struct jv br_elem(int idx) { return idx < 0 ? js_mk(JT_NULL, 0) : js_mk(JT_ELEM, idx); }
/* simple selectors: "#id", ".class", "tag", "tag.class" and chains of them; comma lists */
static int br_match_sel(int ei, const char *sel, int sl) {
    struct cel stack[CSS_MAXDEPTH]; int chain[CSS_MAXDEPTH], nc = 0;
    for (int k = ei; k >= 0 && nc < CSS_MAXDEPTH; k = br_el[k].parent) chain[nc++] = k;
    for (int k = 0; k < nc; k++) {
        struct brel *E = &br_el[chain[nc - 1 - k]]; char cls[60];
        br_attr(br_page + E->ostart + 1, E->oend - E->ostart - 1, "class", cls, sizeof cls);
        if (E->jcls) kstrcpy(cls, js_heap + E->jcls, sizeof cls);
        css_el_init(&stack[k], E->tag, slen(E->tag), E->id, slen(E->id), cls, slen(cls));
    }
    int i = 0;
    while (i <= sl) {
        int st = i; while (i < sl && sel[i] != ',') i++;
        struct csssel r;
        if (css_parse_selector(sel + st, i - st, &r) && css_sel_match(&r, stack, nc - 1)) return 1;
        i++;
    }
    return 0;
}
static int br_in_subtree(int root, int k) { return root < 0 || (k > root && k < (int)br_el[root].enext); }
static struct jv br_query_all(int root, const char *sel, int first) {
    struct jv arr = first ? js_undef : js_new_arr(8);
    int sl = slen(sel);
    for (int k = 0; k < br_nel; k++) {
        if (!br_in_subtree(root, k) || !br_match_sel(k, sel, sl)) continue;
        if (first) return br_elem(k);
        js_arr_push(arr, br_elem(k));
    }
    return first ? js_mk(JT_NULL, 0) : arr;
}
static struct jv br_by_class_or_tag(int root, const char *name, int by_class) {
    struct jv arr = js_new_arr(8);
    for (int k = 0; k < br_nel; k++) {
        if (!br_in_subtree(root, k)) continue;
        int ok;
        if (by_class) { int has; br_class_edit(k, name, 3, &has); ok = has; }
        else { ok = !kstrcmp(name, "*"); char tn[10]; br_tn(name, tn); for (char *p = tn; *p; p++) *p = klower(*p); if (!kstrcmp(tn, br_el[k].tag)) ok = 1; }
        if (ok) js_arr_push(arr, br_elem(k));
    }
    return arr;
}
static void br_nav_to(const char *u) { kstrcpy(br_nav, u, sizeof br_nav); }
static int br_js_get(struct jv o, const char *p, struct jv *out) {
    int idx = (int)o.n; char tmp[400];
    if (o.t == JT_ELEM) {
        if (idx < 0 || (idx < BR_CREATED && idx >= br_nel) || (idx >= BR_CREATED && idx - BR_CREATED >= br_nnew)) return 0;
        int created = idx >= BR_CREATED;
        if (!kstrcmp(p, "id")) { br_jv_str(out, created ? br_new[idx - BR_CREATED].id : br_el[idx].id, -1 + 1 + slen(created ? br_new[idx - BR_CREATED].id : br_el[idx].id)); return 1; }
        if (!kstrcmp(p, "tagName") || !kstrcmp(p, "nodeName")) { char t[12]; kstrcpy(t, br_tag_of(idx), sizeof t); for (char *c = t; *c; c++) if (*c >= 'a' && *c <= 'z') *c = (char)(*c - 32); br_jv_str(out, t, slen(t)); return 1; }
        if (!kstrcmp(p, "innerHTML")) { int n; const char *h = br_el_html(idx, &n); br_jv_str(out, h, n); return 1; }
        if (!kstrcmp(p, "textContent") || !kstrcmp(p, "innerText")) { int n; const char *h = br_el_html(idx, &n); static char tb[2048]; br_strip_tags(tb, sizeof tb, h, n); br_jv_str(out, tb, slen(tb)); return 1; }
        if (!kstrcmp(p, "className")) {
            if (created) { struct brnew *w = &br_new[idx - BR_CREATED]; br_jv_str(out, w->jcls ? js_heap + w->jcls : "", w->jcls ? slen(js_heap + w->jcls) : 0); }
            else if (br_el[idx].jcls) br_jv_str(out, js_heap + br_el[idx].jcls, slen(js_heap + br_el[idx].jcls));
            else { br_attr_of(idx, "class", tmp, sizeof tmp); br_jv_str(out, tmp, slen(tmp)); }
            return 1;
        }
        if (!kstrcmp(p, "value")) {
            if (!created && br_el[idx].value) { br_jv_str(out, js_heap + br_el[idx].value, slen(js_heap + br_el[idx].value)); return 1; }
            br_attr_of(idx, "value", tmp, sizeof tmp); br_jv_str(out, tmp, slen(tmp)); return 1;
        }
        if (!kstrcmp(p, "style")) { *out = js_mk(JT_STYLE, idx); return 1; }
        if (!kstrcmp(p, "classList")) { *out = js_mk(JT_STYLE, ((js_s64)1 << 24) | idx); return 1; }
        if (!kstrcmp(p, "onclick")) { *out = !created && br_el[idx].has_fn ? br_el[idx].fn : js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(p, "parentNode") || !kstrcmp(p, "parentElement")) { *out = br_elem(created ? -1 : br_el[idx].parent); return 1; }
        if (!kstrcmp(p, "checked")) { br_attr_of(idx, "checked", tmp, sizeof tmp); char t2[8]; *out = js_bool(!created && br_attr(br_page + br_el[idx].ostart + 1, br_el[idx].oend - br_el[idx].ostart - 1, "checked", t2, sizeof t2)); return 1; }
        if (!kstrcmp(p, "children") || !kstrcmp(p, "childNodes")) {
            struct jv arr = js_new_arr(8);
            if (!created) for (int k = idx + 1; k < (int)br_el[idx].enext && k < br_nel; k = (int)br_el[k].enext) js_arr_push(arr, br_elem(k));
            *out = arr; return 1;
        }
        if (!created && (!kstrcmp(p, "href") || !kstrcmp(p, "src") || !kstrcmp(p, "title") || !kstrcmp(p, "type") || !kstrcmp(p, "name") || !kstrcmp(p, "placeholder") || !kstrcmp(p, "alt"))) {
            br_attr_of(idx, p, tmp, sizeof tmp); br_jv_str(out, tmp, slen(tmp)); return 1;
        }
        if (!kstrcmp(p, "offsetWidth") || !kstrcmp(p, "clientWidth") || !kstrcmp(p, "offsetHeight") || !kstrcmp(p, "clientHeight")) { *out = js_num_i(0); return 1; }
        return 0;
    }
    if (o.t == JT_STYLE) {
        int kind = (int)(o.n >> 24), id2 = (int)(o.n & 0xFFFFFF);
        if (kind) { if (!kstrcmp(p, "length")) { *out = js_num_i(0); return 1; } return 0; }
        int cap; char *list = br_jstyle_of(id2, &cap); char prop[48]; br_camel_to_css(prop, sizeof prop, p);
        int pl = slen(prop);
        for (const char *q = list; *q;) { const char *e = q; while (*e && *e != ';') e++; if ((int)(e - q) > pl && !kmemcmp(q, prop, (size_t)pl) && q[pl] == ':') { br_jv_str(out, q + pl + 1, (int)(e - q) - pl - 1); return 1; } q = *e ? e + 1 : e; }
        br_jv_str(out, "", 0); return 1;
    }
    if (o.t == JT_DOC) {
        if (!kstrcmp(p, "title")) { br_jv_str(out, br_title, slen(br_title)); return 1; }
        if (!kstrcmp(p, "body")) { for (int k = 0; k < br_nel; k++) if (!kstrcmp(br_el[k].tag, "body")) { *out = br_elem(k); return 1; } *out = js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(p, "documentElement")) { for (int k = 0; k < br_nel; k++) if (!kstrcmp(br_el[k].tag, "html")) { *out = br_elem(k); return 1; } *out = js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(p, "head")) { for (int k = 0; k < br_nel; k++) if (!kstrcmp(br_el[k].tag, "head")) { *out = br_elem(k); return 1; } *out = js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(p, "readyState")) { br_jv_str(out, "complete", 8); return 1; }
        if (!kstrcmp(p, "cookie") || !kstrcmp(p, "referrer")) { br_jv_str(out, "", 0); return 1; }
        if (!kstrcmp(p, "URL") || !kstrcmp(p, "documentURI")) { br_jv_str(out, br_page_url, slen(br_page_url)); return 1; }
        if (!kstrcmp(p, "location")) { *out = js_mk(JT_LOC, 0); return 1; }
        return 0;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(p, "innerWidth") || !kstrcmp(p, "outerWidth")) { *out = js_num_i(CW(A_BROWSER) - 14); return 1; }
        if (!kstrcmp(p, "innerHeight") || !kstrcmp(p, "outerHeight")) { *out = js_num_i(br_viewh()); return 1; }
        if (!kstrcmp(p, "location")) { *out = js_mk(JT_LOC, 0); return 1; }
        if (!kstrcmp(p, "document")) { *out = js_mk(JT_DOC, 0); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        const char *u = br_page_url; int https = n_starts(u, "https://"); const char *h = u + (https ? 8 : n_starts(u, "http://") ? 7 : 0);
        int hl = 0; while (h[hl] && h[hl] != '/' && h[hl] != '?' && h[hl] != '#') hl++;
        const char *pa = h + hl; int pl = 0; while (pa[pl] && pa[pl] != '?' && pa[pl] != '#') pl++;
        const char *se = pa + pl; int sl = 0; while (se[sl] && se[sl] != '#') sl++;
        if (!kstrcmp(p, "href")) { br_jv_str(out, u, slen(u)); return 1; }
        if (!kstrcmp(p, "host") || !kstrcmp(p, "hostname")) { int l = hl; if (!kstrcmp(p, "hostname")) for (int k = 0; k < hl; k++) if (h[k] == ':') { l = k; break; } br_jv_str(out, h, l); return 1; }
        if (!kstrcmp(p, "pathname")) { if (pl) br_jv_str(out, pa, pl); else br_jv_str(out, "/", 1); return 1; }
        if (!kstrcmp(p, "search")) { br_jv_str(out, se, sl); return 1; }
        if (!kstrcmp(p, "protocol")) { br_jv_str(out, https ? "https:" : "http:", https ? 6 : 5); return 1; }
        if (!kstrcmp(p, "origin")) { ksnprintf(tmp, sizeof tmp, "%s//%.*s", https ? "https:" : "http:", hl, h); br_jv_str(out, tmp, slen(tmp)); return 1; }
        return 0;
    }
    return 0;
}
static int br_js_set(struct jv o, const char *p, struct jv v) {
    int idx = (int)o.n; char tmp[1200];
    if (o.t == JT_ELEM) {
        if (idx < 0 || (idx < BR_CREATED && idx >= br_nel) || (idx >= BR_CREATED && idx - BR_CREATED >= br_nnew)) return 0;
        int created = idx >= BR_CREATED;
        struct jv sv = (v.t == JT_STR) ? v : js_tostr(v);
        if (!kstrcmp(p, "innerHTML")) { br_set_content(idx, js_cs(sv)); return 1; }
        if (!kstrcmp(p, "textContent") || !kstrcmp(p, "innerText")) { br_escape_html(tmp, sizeof tmp, js_cs(sv)); br_set_content(idx, tmp); return 1; }
        if (!kstrcmp(p, "className")) { u32 s = js_newstr(js_cs(sv), slen(js_cs(sv))); if (created) br_new[idx - BR_CREATED].jcls = s; else br_el[idx].jcls = s; br_js_dirty = 1; return 1; }
        if (!kstrcmp(p, "value")) { if (!created) br_el[idx].value = js_newstr(js_cs(sv), slen(js_cs(sv))); br_js_dirty = 1; return 1; }
        if (!kstrcmp(p, "id")) { kstrcpy(created ? br_new[idx - BR_CREATED].id : br_el[idx].id, js_cs(sv), 20); return 1; }
        if (!kstrcmp(p, "onclick")) { if (!created) { if (js_is_fn(v)) { br_el[idx].fn = v; br_el[idx].has_fn = 1; } else br_el[idx].has_fn = 0; br_js_dirty = 1; } return 1; }
        if (!kstrcmp(p, "style")) { int cap; char *l = br_jstyle_of(idx, &cap); kstrcpy(l, js_cs(sv), cap); br_js_dirty = 1; return 1; }
        if (!kstrcmp(p, "hidden")) { int cap; char *l = br_jstyle_of(idx, &cap); br_jstyle_set(l, cap, "display", js_truthy(v) ? "none" : ""); br_js_dirty = 1; return 1; }
        return 1;                                           /* other properties are accepted and ignored */
    }
    if (o.t == JT_STYLE) {
        int kind = (int)(o.n >> 24), id2 = (int)(o.n & 0xFFFFFF);
        if (kind) return 1;
        int cap; char *list = br_jstyle_of(id2, &cap); struct jv sv = (v.t == JT_STR) ? v : js_tostr(v);
        if (!kstrcmp(p, "cssText")) { kstrcpy(list, js_cs(sv), cap); br_js_dirty = 1; return 1; }
        char prop[48]; br_camel_to_css(prop, sizeof prop, p);
        br_jstyle_set(list, cap, prop, js_cs(sv)); br_js_dirty = 1; return 1;
    }
    if (o.t == JT_DOC) {
        if (!kstrcmp(p, "title")) { struct jv sv = js_tostr(v); kstrcpy(br_title, js_cs(sv), sizeof br_title); kstrcpy(br_jstitle, js_cs(sv), sizeof br_jstitle); br_js_dirty = 1; return 1; }
        return 1;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(p, "onload")) { if (js_is_fn(v) && br_loadq_n < 8) br_loadq[br_loadq_n++] = v; return 1; }
        if (!kstrcmp(p, "location")) { struct jv sv = js_tostr(v); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        if (!kstrcmp(p, "href") || !kstrcmp(p, "pathname") || !kstrcmp(p, "search")) { struct jv sv = js_tostr(v); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); }
        return 1;
    }
    return 0;
}
static int br_js_call(struct jv o, const char *m, struct jv *a, int n, struct jv *res) {
    char tmp[1200]; *res = js_undef;
    if (o.t == JT_DOC) {
        if (!kstrcmp(m, "getElementById") && n) { struct jv sv = js_tostr(a[0]); *res = br_elem(br_find_id(js_cs(sv))); return 1; }
        if (!kstrcmp(m, "querySelector") && n) { struct jv sv = js_tostr(a[0]); *res = br_query_all(-1, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "querySelectorAll") && n) { struct jv sv = js_tostr(a[0]); *res = br_query_all(-1, js_cs(sv), 0); return 1; }
        if (!kstrcmp(m, "getElementsByClassName") && n) { struct jv sv = js_tostr(a[0]); *res = br_by_class_or_tag(-1, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "getElementsByTagName") && n) { struct jv sv = js_tostr(a[0]); *res = br_by_class_or_tag(-1, js_cs(sv), 0); return 1; }
        if (!kstrcmp(m, "createElement") || !kstrcmp(m, "createTextNode")) {
            if (br_nnew >= BR_NEW) { js_throw_err("RangeError", "too many created elements"); return 1; }
            struct brnew *w = &br_new[br_nnew]; memset(w, 0, sizeof *w);
            struct jv sv = n ? js_tostr(a[0]) : js_s("div");
            if (m[6] == 'T') { kstrcpy(w->tag, "#text", sizeof w->tag); br_escape_html(tmp, sizeof tmp, js_cs(sv)); w->html = js_newstr(tmp, slen(tmp)); }
            else { kstrcpy(w->tag, js_cs(sv), sizeof w->tag); for (char *c = w->tag; *c; c++) *c = klower(*c); }
            *res = js_mk(JT_ELEM, BR_CREATED + br_nnew++); return 1;
        }
        if (!kstrcmp(m, "write") || !kstrcmp(m, "writeln")) {
            for (int i = 0; i < n; i++) { struct jv sv = js_tostr(a[i]); int l = slen(js_cs(sv)); if (br_wn + l + 2 < (int)sizeof br_wbuf) { memcpy(br_wbuf + br_wn, js_cs(sv), (size_t)l); br_wn += l; } }
            if (m[5] == 'l' && br_wn + 1 < (int)sizeof br_wbuf) br_wbuf[br_wn++] = '\n';
            if (br_swrite_after_load) { br_late = js_newstr(br_wbuf, br_wn); br_js_dirty = 1; }
            return 1;
        }
        if (!kstrcmp(m, "addEventListener") && n > 1) {
            struct jv t = js_tostr(a[0]);
            if ((!kstrcmp(js_cs(t), "DOMContentLoaded") || !kstrcmp(js_cs(t), "load")) && js_is_fn(a[1]) && br_loadq_n < 8) br_loadq[br_loadq_n++] = a[1];
            return 1;
        }
        if (!kstrcmp(m, "removeEventListener") || !kstrcmp(m, "hasFocus")) return 1;
        return 0;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(m, "addEventListener") && n > 1) {
            struct jv t = js_tostr(a[0]);
            if ((!kstrcmp(js_cs(t), "DOMContentLoaded") || !kstrcmp(js_cs(t), "load")) && js_is_fn(a[1]) && br_loadq_n < 8) br_loadq[br_loadq_n++] = a[1];
            return 1;
        }
        if (!kstrcmp(m, "removeEventListener") || !kstrcmp(m, "scrollTo") || !kstrcmp(m, "focus") || !kstrcmp(m, "blur") || !kstrcmp(m, "close")) return 1;
        if (!kstrcmp(m, "open") && n) { struct jv sv = js_tostr(a[0]); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        if (!kstrcmp(m, "reload")) { br_nav_to(br_page_url); return 1; }
        if ((!kstrcmp(m, "assign") || !kstrcmp(m, "replace")) && n) { struct jv sv = js_tostr(a[0]); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_STYLE && (o.n >> 24) == 1) {                      /* element.classList */
        int idx = (int)(o.n & 0xFFFFFF), has = 0;
        if (n < 1) return 1;
        struct jv sv = js_tostr(a[0]);
        if (!kstrcmp(m, "add")) { br_class_edit(idx, js_cs(sv), 0, &has); return 1; }
        if (!kstrcmp(m, "remove")) { br_class_edit(idx, js_cs(sv), 1, &has); return 1; }
        if (!kstrcmp(m, "toggle")) { br_class_edit(idx, js_cs(sv), 2, &has); *res = js_bool(!has); return 1; }
        if (!kstrcmp(m, "contains")) { br_class_edit(idx, js_cs(sv), 3, &has); *res = js_bool(has); return 1; }
        return 0;
    }
    if (o.t == JT_ELEM) {
        int idx = (int)o.n; int created = idx >= BR_CREATED;
        if (idx < 0 || (!created && idx >= br_nel) || (created && idx - BR_CREATED >= br_nnew)) return 0;
        if (!kstrcmp(m, "getAttribute") && n) { struct jv sv = js_tostr(a[0]); br_attr_of(idx, js_cs(sv), tmp, sizeof tmp); if (!tmp[0] && !kstrcmp(js_cs(sv), "class") && !created && br_el[idx].jcls) kstrcpy(tmp, js_heap + br_el[idx].jcls, sizeof tmp); *res = tmp[0] ? js_str(tmp) : js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(m, "hasAttribute") && n) { struct jv sv = js_tostr(a[0]); br_attr_of(idx, js_cs(sv), tmp, sizeof tmp); *res = js_bool(tmp[0] != 0); return 1; }
        if (!kstrcmp(m, "setAttribute") && n > 1) {
            struct jv k = js_tostr(a[0]), v = js_tostr(a[1]);
            br_js_set(o, !kstrcmp(js_cs(k), "class") ? "className" : js_cs(k), v); return 1;
        }
        if (!kstrcmp(m, "removeAttribute")) return 1;
        if (!kstrcmp(m, "addEventListener") && n > 1) {
            struct jv t = js_tostr(a[0]);
            if (!kstrcmp(js_cs(t), "click") && js_is_fn(a[1]) && !created) { br_el[idx].fn = a[1]; br_el[idx].has_fn = 1; br_js_dirty = 1; }
            return 1;
        }
        if (!kstrcmp(m, "removeEventListener")) return 1;
        if (!kstrcmp(m, "appendChild") || !kstrcmp(m, "append") || !kstrcmp(m, "prepend") || !kstrcmp(m, "insertBefore")) {
            for (int i = 0; i < (kstrcmp(m, "insertBefore") ? n : (n ? 1 : 0)); i++) {
                if (a[i].t == JT_ELEM) { br_serialize((int)a[i].n, tmp, sizeof tmp); br_append_html(idx, tmp); }
                else if (a[i].t == JT_STR) { char e[1200]; br_escape_html(e, sizeof e, js_cs(a[i])); br_append_html(idx, e); }
            }
            if (n) *res = a[0];
            return 1;
        }
        if (!kstrcmp(m, "remove") || !kstrcmp(m, "removeChild")) {
            int tgt = !kstrcmp(m, "remove") ? idx : (n && a[0].t == JT_ELEM ? (int)a[0].n : -1);
            if (tgt >= 0 && tgt < BR_CREATED) { int cap; char *l = br_jstyle_of(tgt, &cap); br_jstyle_set(l, cap, "display", "none"); br_js_dirty = 1; }
            if (n && !kstrcmp(m, "removeChild")) *res = a[0];
            return 1;
        }
        if (!kstrcmp(m, "click")) { if (!created) br_js_click(idx); return 1; }
        if (!kstrcmp(m, "focus") || !kstrcmp(m, "blur") || !kstrcmp(m, "scrollIntoView") || !kstrcmp(m, "select")) return 1;
        if (!kstrcmp(m, "querySelector") && n && !created) { struct jv sv = js_tostr(a[0]); *res = br_query_all(idx, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "querySelectorAll") && n && !created) { struct jv sv = js_tostr(a[0]); *res = br_query_all(idx, js_cs(sv), 0); return 1; }
        if (!kstrcmp(m, "getElementsByClassName") && n && !created) { struct jv sv = js_tostr(a[0]); *res = br_by_class_or_tag(idx, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "getElementsByTagName") && n && !created) { struct jv sv = js_tostr(a[0]); *res = br_by_class_or_tag(idx, js_cs(sv), 0); return 1; }
        return 0;
    }
    return 0;
}
static void br_clamp_scroll(void);
/* put the style sheets of the page (inline blocks and loaded files) in document order */
static void br_apply_sheets(void) {
    css_reset();
    for (int b = 0; b < br_nblk; b++) {
        if (br_blk[b].kind == 0) css_add_sheet((const char *)br_page + br_blk[b].off, (int)br_blk[b].len);
        else if (br_blk[b].kind == 1 && br_blk[b].res >= 0 && br_res[br_blk[b].res].state == 1)
            css_add_sheet((const char *)br_resbuf + br_res[br_blk[b].res].off, (int)br_res[br_blk[b].res].len);
    }
}
static void br_layout(const u8 *d, u32 n, int html, const char *base) {
    br_reset_page();
    if (html) br_apply_sheets(); else css_reset();
    br_cols = (CW(A_BROWSER) - 16 - 8) / 8;
    kstrcpy(br_base, base, sizeof br_base);
    br_ecount = 0; br_cur_ei = -1; br_pending_ov = -1; br_noelem = 0;
    if (html) {
        br_html(d, n);
        if (br_late && !br_full) { br_endrow(); br_frag(js_heap + br_late, js_len(js_heap + br_late)); }
    } else { br_pretag = 1; br_pre = 1; br_bk = BK_PRE; for (u32 i = 0; i < n && !br_full; i++) br_put(d[i]); }
    br_endrow(); br_pretag = 0; br_pre = 0; br_bk = BK_NORMAL;
    if (!br_nrows) { br_push(br_n, 0, 0, 0); }
    if (br_trunc || br_full) br_notice("[Page cut off - too big]");
    if (br_jstitle[0]) kstrcpy(br_title, br_jstitle, sizeof br_title);
    br_set_title();
}
/* ---- running the page's JavaScript ---- */
static void br_jserror(void) {
    kstrcpy(br_jserr, js_errmsg, sizeof br_jserr);
    tputs("[js] "); tputs(js_errmsg); tputs("\n");
}
static void br_h_console(const char *s) { tputs(s); tputs("\n"); }
static void br_h_alert(const char *s) { kstrcpy(br_alert, s, sizeof br_alert); tputs("[alert] "); tputs(s); tputs("\n"); ksnprintf(br_status, sizeof br_status, "Alert: %s", s); }
static u32 br_h_now(void) { return ticks * 10u; }
static u32 br_h_rnd(void) { return net_rand(); }
static int br_h_date(int *f) {
    struct rtc t; rtc_read(&t);
    static const int tb[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int y = t.y; if (t.mo < 3) y--;
    f[0] = t.y; f[1] = t.mo; f[2] = t.d; f[3] = t.h; f[4] = t.m; f[5] = t.s;
    f[6] = (y + y / 4 - y / 100 + y / 400 + tb[(t.mo >= 1 && t.mo <= 12 ? t.mo : 1) - 1] + t.d) % 7;
    return 1;
}
static struct jshost br_host = { br_js_get, br_js_set, br_js_call, br_h_console, br_h_alert, br_h_now, br_h_rnd, br_h_date };
static void br_relayout(void) {
    int sc = br_scroll; br_js_dirty = 0;
    char keep[80]; kstrcpy(keep, br_status, sizeof keep);
    br_layout(br_page, br_page_n, 1, br_page_url);
    br_scroll = sc; br_clamp_scroll();
    kstrcpy(br_status, keep, sizeof br_status);
}
/* after any script ran: follow location changes, redraw if the page changed */
static void br_js_after(void) {
    if (br_nav[0]) { char u[330]; kstrcpy(u, br_nav, sizeof u); br_nav[0] = 0; br_js_on = 0; br_go(u, 1); return; }
    if (br_js_dirty) br_relayout();
}
static void br_js_click(int ei) {
    br_click_prevent = 0;
    if (!br_js_on || ei < 0 || ei >= br_nel) return;
    struct brel *E = &br_el[ei]; struct jv self = br_elem(ei);
    if (E->jsclick) {
        if (js_run_handler_code(js_heap + E->jsclick, js_len(js_heap + E->jsclick), self)) br_jserror();
        if (js_prevent) br_click_prevent = 1;
        br_js_dirty = 1;
    }
    if (E->has_fn) {
        struct jv ev = js_new_obj(); js_obj_set(ev, js_intern_c("target"), self); js_obj_set(ev, js_intern_c("type"), js_s("click"));
        struct jv args[1]; args[0] = ev;
        if (js_call_handler(E->fn, self, args, 1)) br_jserror();
        if (js_prevent) br_click_prevent = 1;
        br_js_dirty = 1;
    }
}
static void br_js_link(int ei) {
    br_js_click(ei);
    if (!br_click_prevent && ei >= 0 && ei < br_nel && !kstrcmp(br_el[ei].tag, "a") && !br_nav[0]) {
        char h[200]; br_attr_of(ei, "href", h, sizeof h);
        if (h[0] && h[0] != '#' && !n_starts(h, "javascript:")) { char u[330]; url_join(br_page_url, h, u, sizeof u); br_nav_to(u); }
    }
    br_js_after();
}
static void br_js_code_link(const char *code) {
    if (!br_js_on) return;
    if (js_run_handler_code(code, slen(code), js_mk(JT_WIN, 0))) br_jserror();
    br_js_dirty = 1; br_js_after();
}
/* all resources are in: run the scripts, then show the page */
static void br_page_finish(void) {
    br_jserr[0] = 0; br_nav[0] = 0; br_js_dirty = 0;
    if (br_js_on) {
        br_wn = 0; br_swrite_after_load = 0;
        for (int b = 0; b < br_nblk && !br_nav[0]; b++) {
            struct brblk *B = &br_blk[b];
            if (B->kind < 2) continue;
            const char *src; int len;
            if (B->kind == 2) { src = (const char *)br_page + B->off; len = (int)B->len; }
            else if (B->res >= 0 && br_res[B->res].state == 1) { src = (const char *)br_resbuf + br_res[B->res].off; len = (int)br_res[B->res].len; }
            else { kstrcpy(br_jserr, "could not load a script", sizeof br_jserr); continue; }
            int w0 = br_wn;
            if (js_run(src, len)) br_jserror();
            if (br_wn > w0) br_swrite[b] = js_newstr(br_wbuf + w0, br_wn - w0);
        }
        br_swrite_after_load = 1; br_wn = 0;
        if (!br_nav[0]) for (int i = 0; i < br_loadq_n; i++) if (js_call_handler(br_loadq[i], js_mk(JT_WIN, 0), NULL, 0)) br_jserror();
    }
    if (br_nav[0]) { char u[330]; kstrcpy(u, br_nav, sizeof u); br_nav[0] = 0; br_js_on = 0; br_layout(br_page, br_page_n, 1, br_page_url); br_go(u, 1); return; }
    br_layout(br_page, br_page_n, 1, br_page_url);
    br_js_dirty = 0;
    kstrcpy(br_status, br_done_status, sizeof br_status);
    if (br_jserr[0]) ksnprintf(br_status, sizeof br_status, "Script error: %s", br_jserr);
}
static void br_res_next(void) {
    for (int i = 0; i < br_nres; i++) if (br_res[i].state == 0) {
        br_res_cur = i; http_start(br_res[i].url); br_wait = 2;
        ksnprintf(br_status, sizeof br_status, "Loading %s", br_res[i].url);
        return;
    }
    br_wait = 0; br_page_finish();
}
/* start showing an HTML page: scan it, fetch its style sheets and scripts, then lay it out */
static void br_load_page(const u8 *d, u32 n, const char *url, int use_js) {
    if (n > HTTP_MAX) n = HTTP_MAX;
    if (d != br_page) memcpy(br_page, d, n);
    br_page[n] = 0; br_page_n = n; br_page_html = 1;
    kstrcpy(br_page_url, url, sizeof br_page_url);
    memset(br_swrite, 0, sizeof br_swrite); br_late = 0; br_resused = 0; br_nnew = 0; br_loadq_n = 0; br_jstitle[0] = 0;
    br_wn = 0; br_swrite_after_load = 0;
    br_js_on = use_js;
    if (use_js) js_init(&br_host);
    br_scan();
    if (!use_js) { int k = 0; for (int b = 0; b < br_nblk; b++) if (br_blk[b].kind < 2) { if (br_blk[b].kind == 1) { br_blk[b].res = -1; } br_blk[k++] = br_blk[b]; } br_nblk = k; br_nres = 0; for (int b = 0; b < br_nblk; b++) if (br_blk[b].kind == 1) br_blk[b].kind = 9; }
    br_res_next();
}
static void br_show_html(const char *html, const char *url) {
    br_trunc = 0; br_done_status[0] = 0;
    br_load_page((const u8 *)html, (u32)slen(html), url, 0);
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
}
static void br_show_home(void) {
    static const char home[] =
        "<html><title>LeactedOS Browser</title><body><h1>LeactedOS Browser</h1>"
        "<p>Type an address above and press Enter. Words without a dot are searched for.</p>"
        "<p>Pages can use <b>CSS</b> (colours, sizes, alignment, hiding) and simple <b>JavaScript</b> (buttons, timers, DOM changes). No classes, regex or async yet.</p>"
        "<p><b>https:// works</b> (TLS 1.2 with a built-in list of trusted certificate authorities). "
        "Sites that only speak TLS 1.3 will not open yet.</p><hr><h2>Sites to try</h2><ul>"
        "<li><a href=\"https://example.com/\">example.com</a> (https)</li>"
        "<li><a href=\"http://example.com/\">example.com</a></li>"
        "<li><a href=\"http://neverssl.com/\">neverssl.com</a> - a site that never uses https</li>"
        "<li><a href=\"http://info.cern.ch/\">info.cern.ch</a> - the first website</li>"
        "<li><a href=\"http://frogfind.com/\">frogfind.com</a> - a search engine for simple browsers</li></ul>"
        "<h2>Keys</h2><pre>Up/Down/PgUp/PgDn  scroll\nBackspace          back\nEnter              go (in the address bar)\nCtrl+C / Esc       stop loading</pre>"
        "</body></html>";
    br_show_html(home, "about:home");
    kstrcpy(br_status, "Welcome", sizeof br_status);
}
static void br_show_message(const char *head, const char *msg, const char *url) {
    char tmp[600];
    ksnprintf(tmp, sizeof tmp, "<html><title>%s</title><body><h2>%s</h2><p>%s</p><p>%s</p></body></html>", head, head, msg, url);
    br_show_html(tmp, "about:error");
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
}
static int br_is_text_type(const char *ct) {
    return !ct[0] || n_starts(ct, "text/") || n_starts(ct, "application/xhtml") || n_starts(ct, "application/json") ||
           n_starts(ct, "application/xml") || n_starts(ct, "application/javascript");
}
static void br_show_http(void) {
    char url[320]; kstrcpy(url, http_url, sizeof url);
    http_body[http_len] = 0;
    if (!br_is_text_type(http_ctype)) {
        char nm[24], msg[100], page[400];
        dl_name(nm, sizeof nm, url, 0);
        dl_save(nm, msg, sizeof msg);
        ksnprintf(page, sizeof page, "<h2>Download</h2><p>This is not a web page (%s).</p><p>%s</p><p>Open it from the File Manager.</p>", http_ctype, msg);
        br_show_html(page, "about:download");
        kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
        kstrcpy(br_status, msg, sizeof br_status);
        return;
    }
    int html = n_starts(http_ctype, "text/html") || n_starts(http_ctype, "application/xhtml");
    if (!html && !n_starts(http_ctype, "text/plain") && http_ctype[0] == 0) {
        for (u32 i = 0; i < http_len && i < 512; i++) { if (http_body[i] == '<') { html = 1; break; } if (http_body[i] > ' ') break; }
    }
    br_trunc = http_trunc;
    if (http_code >= 400) ksnprintf(br_done_status, sizeof br_done_status, "Server says %d  (%u bytes)", http_code, http_len);
    else ksnprintf(br_done_status, sizeof br_done_status, "Done  (%u bytes)", http_len);
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
    if (html) br_load_page(http_body, http_len, url, 1);
    else { br_js_on = 0; br_nel = 0; br_nblk = 0; br_nres = 0; br_layout(http_body, http_len, 0, url); kstrcpy(br_status, br_done_status, sizeof br_status); }
}
static void br_search_url(char *out, int max, const char *q) {
    int o = 0; const char *pre = "http://frogfind.com/?q=";
    while (*pre && o < max - 1) out[o++] = *pre++;
    for (; *q && o < max - 4; q++) {
        char c = *q;
        if (c == ' ') out[o++] = '+';
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = c;
        else { out[o++] = '%'; out[o++] = "0123456789ABCDEF"[(u8)c >> 4]; out[o++] = "0123456789ABCDEF"[(u8)c & 15]; }
    }
    out[o] = 0;
}
static void br_go(const char *in, int push) {
    char url[330];
    while (*in == ' ') in++;
    if (!*in) return;
    if (!kstrcmp(in, "about:home")) { br_show_home(); br_focus = 1; br_sel = 1; return; }
    if (tjob || http_active()) { kstrcpy(br_status, "The network is busy - wait or press Esc", sizeof br_status); return; }
    if (!net_have_nic) { br_show_message("No network", "No network card was found. Start QEMU with:  -nic user,model=rtl8139", in); br_focus = 1; return; }
    int scheme = 0, dot = 0, sp = 0;
    for (const char *c = in; *c; c++) { if (c[0] == ':' && c[1] == '/' && c[2] == '/') scheme = 1; if (*c == '.' || *c == ':') dot = 1; if (*c == ' ') sp = 1; }
    if (scheme) kstrcpy(url, in, sizeof url);
    else if (sp || !dot) br_search_url(url, sizeof url, in);
    else { kstrcpy(url, "http://", sizeof url); kstrcpy(url + 7, in, (int)sizeof url - 7); }
    if (push && br_url[0] && br_nh < 12) kstrcpy(br_hist[br_nh++], br_url, sizeof br_hist[0]);
    else if (push && br_url[0]) { memmove(br_hist[0], br_hist[1], 11 * sizeof br_hist[0]); kstrcpy(br_hist[11], br_url, sizeof br_hist[0]); }
    kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
    http_start(url); br_wait = 1; br_focus = 0; br_sel = 0;
    kstrcpy(br_status, "Starting...", sizeof br_status);
}
static void br_back(void) {
    if (!br_nh) return;
    char u[320]; kstrcpy(u, br_hist[--br_nh], sizeof u);
    br_go(u, 0);
}
static void br_stop(void) {
    if (br_wait == 2) {
        http_cancel(); br_wait = 0;
        for (int i = 0; i < br_nres; i++) if (br_res[i].state == 0) br_res[i].state = 2;
        br_page_finish(); kstrcpy(br_status, "Stopped (some files were not loaded)", sizeof br_status);
        return;
    }
    if (br_wait) { http_cancel(); br_wait = 0; kstrcpy(br_status, "Stopped", sizeof br_status); }
}
static void br_check(void) {                    /* called every frame */
    if (br_wait == 2) {
        if (http_active()) return;
        struct brres *r = &br_res[br_res_cur];
        if (http_st == H_DONE && http_code < 400 && br_resused + http_len <= BR_RESBUF) {
            memcpy(br_resbuf + br_resused, http_body, http_len); r->off = br_resused; r->len = http_len; r->state = 1; br_resused += http_len;
        } else r->state = 2;
        br_wait = 0; br_res_next();
        return;
    }
    if (!br_wait) {
        if (br_js_on && js_timers_active() && js_poll()) br_js_after();
        return;
    }
    if (http_active()) return;
    br_wait = 0;
    if (http_st == H_DONE) br_show_http();
    else {
        char u[320]; kstrcpy(u, http_url, sizeof u);
        if (!kstrcmp(http_msg, "Stopped")) { kstrcpy(br_status, "Stopped", sizeof br_status); return; }
        br_show_message("Cannot open this page", http_msg, u);
        kstrcpy(br_status, http_msg, sizeof br_status);
    }
}
static void br_open(void) {
    br_nh = 0; br_wait = 0; br_url[0] = 0; br_focus = 1; br_sel = 1;
    br_show_home();
}
static int br_rowh(int r) { return br_rows[r].big ? 20 : 10; }
static int br_rowx(const struct brow *b, int vw) {              /* left edge of the text of a row (alignment and indentation) */
    int sc = b->big ? 2 : 1, left = 4 + b->indent * 8, w = b->len * 8 * sc, avail = vw - 8 - b->indent * 8;
    if (b->align == 2 && w < avail) return left + (avail - w) / 2;
    if (b->align == 3 && w < avail) return left + (avail - w);
    return left;
}
static int br_viewh(void) { return CH(A_BROWSER) - BR_TB - BR_SB - 2; }
static int br_maxscroll(void) {
    int vh = br_viewh(), s = br_nrows, used = 0;
    while (s > 0 && used + br_rowh(s - 1) <= vh) { used += br_rowh(s - 1); s--; }
    return s;
}
static void br_scrollby(int d) {
    br_scroll += d;
    int mx = br_maxscroll();
    if (br_scroll > mx) br_scroll = mx;
    if (br_scroll < 0) br_scroll = 0;
}
static void br_clamp_scroll(void) { br_scrollby(0); }
static void br_draw(int x, int y, int w, int h) {
    /* toolbar */
    button(x + 4, y + 4, 26, 22, "<", 0);
    int fx = x + 36, fw = w - 36 - 62;
    rect(fx, y + 4, fw, 22, C_LIGHT); frame(fx - 1, y + 3, fw + 2, 24, C_DARK);
    int maxc = (fw - 8) / 8;
    const char *shown = br_addr;
    if (br_alen > maxc) shown = br_addr + br_alen - maxc;
    int ex;
    if (br_focus && br_sel && br_alen) { rect(fx + 2, y + 7, br_alen * 8 + 4 > fw - 4 ? fw - 4 : br_alen * 8 + 4, 14, RGB(49, 106, 197)); ex = draw_str(fx + 4, y + 11, shown, C_LIGHT); }
    else { ex = draw_str(fx + 4, y + 11, shown, C_BLACK); if (br_focus && ((ticks / 50) & 1)) rect(ex, y + 9, 2, 12, C_BLACK); }
    button(x + w - 56, y + 4, 52, 22, br_wait ? "Stop" : "Go", 0);
    /* page */
    int vy = y + BR_TB, vh = br_viewh() + 2, vw = w - 14;
    int dark = br_pagebg != CSS_NONE && (((br_pagebg >> 16) & 255) * 3 + ((br_pagebg >> 8) & 255) * 6 + (br_pagebg & 255)) < 1100;
    u32 defcol = dark ? RGB(235, 235, 235) : C_BLACK;
    rect(x, vy, vw, vh, br_pagebg != CSS_NONE ? (u32)br_pagebg : C_LIGHT);
    int py = vy + 3;
    for (int r = br_scroll; r < br_nrows && py + br_rowh(r) <= vy + vh + 1; r++) {
        const struct brow *b = &br_rows[r];
        int sc = b->big ? 2 : 1, px = x + br_rowx(b, vw);
        if (b->kind == BK_HR) { rect(x + 8, py + 4, vw - 16, 1, C_DARK); py += 10; continue; }
        if (b->hasbg) rect(x + 1, py - 1, vw - 2, br_rowh(r), (u32)b->bg);
        else if (b->kind == BK_PRE && !dark) rect(x + 2, py - 1, vw - 4, 10, RGB(240, 240, 236));
        for (int i = 0; i < b->len; i++) {
            u32 o = b->off + (u32)i; int cx = px + i * 8 * sc;
            if (cx > x + vw) break;
            u32 col = br_fg[o] != CSS_NONE ? (u32)br_fg[o] : br_lk[o] ? RGB(0, 0, 220) : dark ? defcol : b->kind == BK_H1 ? RGB(0, 40, 130) : b->kind <= BK_H3 && b->kind != BK_NORMAL ? RGB(20, 50, 120) : b->kind == BK_PRE ? RGB(60, 60, 60) : C_BLACK;
            draw_char_s(cx, py, br_t[o], col, sc);
            if ((br_bd[o] & 1) && sc == 1) draw_char_s(cx + 1, py, br_t[o], col, 1);
            if ((br_lk[o] && !(br_bd[o] & 2)) || (br_bd[o] & 4)) rect(cx, py + 9 * sc - (sc > 1 ? 2 : 0), 8 * sc, 1, col);
        }
        py += br_rowh(r);
    }
    /* scrollbar */
    int sx = x + vw;
    rect(sx, vy, 14, vh, RGB(220, 220, 214)); frame(sx, vy, 14, vh, C_DARK);
    int mx = br_maxscroll();
    if (br_nrows > 0) {
        int th = mx > 0 ? vh * (vh / 10) / (br_nrows > 1 ? br_nrows : 1) : vh - 4;
        if (th < 14) th = 14;
        if (th > vh - 4) th = vh - 4;
        int ty = vy + 2 + (mx > 0 ? (vh - 4 - th) * br_scroll / mx : 0);
        bevel(sx + 1, ty, 12, th, 0);
    }
    /* status */
    int sy = y + h - BR_SB;
    rect(x, sy, w, BR_SB, C_FACE); rect(x, sy, w, 1, C_DARK);
    char st[100];
    if (br_wait) ksnprintf(st, sizeof st, "%s  %u KB", http_msg, http_len / 1024); else kstrcpy(st, br_status, sizeof st);
    draw_str(x + 6, sy + 5, st, C_BLACK);
    if (tjob) draw_str(x + w - 140, sy + 5, "(terminal busy)", RGB(160, 60, 0));
}
static void br_key(int k) {
    if (k == K_ESC || k == 3) {
        if (br_wait) { br_stop(); return; }
        if (br_focus) { br_focus = 0; return; }
    }
    if (br_focus) {
        if (k >= 32 && k < 127) { if (br_sel) { br_alen = 0; br_addr[0] = 0; br_sel = 0; } if (br_alen < 300) { br_addr[br_alen++] = (char)k; br_addr[br_alen] = 0; } }
        else if (k == '\b') { if (br_sel) { br_alen = 0; br_addr[0] = 0; br_sel = 0; } else if (br_alen) br_addr[--br_alen] = 0; }
        else if (k == '\n') { char u[320]; kstrcpy(u, br_addr, sizeof u); br_go(u, 1); }
        else if (k == K_PGUP) br_scrollby(-(br_viewh() / 10 - 1));
        else if (k == K_PGDN) br_scrollby(br_viewh() / 10 - 1);
        else if (k == K_UP) br_scrollby(-1);
        else if (k == K_DOWN) br_scrollby(1);
        return;
    }
    int page = br_viewh() / 10 - 1;
    if (k == K_UP) br_scrollby(-1);
    else if (k == K_DOWN) br_scrollby(1);
    else if (k == K_PGUP) br_scrollby(-page);
    else if (k == K_PGDN || k == ' ') br_scrollby(page);
    else if (k == K_HOME) br_scrollby(-100000);
    else if (k == K_END) br_scrollby(100000);
    else if (k == '\b') br_back();
    else if (k == 12 || k == '/' || k == '\n') { br_focus = 1; br_sel = 1; }
}
static void br_click(int rx, int ry) {
    int w = CW(A_BROWSER);
    if (ry < BR_TB) {
        if (inrect(rx, ry, 4, 4, 26, 22)) br_back();
        else if (inrect(rx, ry, w - 56, 4, 52, 22)) { if (br_wait) br_stop(); else { char u[320]; kstrcpy(u, br_addr, sizeof u); br_go(u, 1); } }
        else if (inrect(rx, ry, 36, 4, w - 36 - 62, 22)) { if (!br_focus) br_sel = 1; br_focus = 1; }
        return;
    }
    br_focus = 0;
    int vh = br_viewh() + 2, vw = w - 14;
    if (rx >= vw) {                                              /* scrollbar: click above/below the thumb */
        if (ry < BR_TB + vh / 2) br_scrollby(-(br_viewh() / 10 - 1)); else br_scrollby(br_viewh() / 10 - 1);
        return;
    }
    int y = BR_TB + 3;
    for (int r = br_scroll; r < br_nrows && y < BR_TB + vh; r++) {
        int rh = br_rowh(r);
        if (ry >= y && ry < y + rh) {
            const struct brow *b = &br_rows[r];
            int sc = b->big ? 2 : 1, rowx = br_rowx(b, vw), col = (rx - rowx) / (8 * sc);
            if (rx >= rowx && col >= 0 && col < b->len) {
                int id = br_lk[b->off + (u32)col];
                if (id) {
                    char u[160]; kstrcpy(u, br_links[id], sizeof u);
                    if (u[0] == 'j' && u[1] == 's' && u[2] == ':') { int e = 0; for (const char *q = u + 3; *q >= '0' && *q <= '9'; q++) e = e * 10 + (*q - '0'); br_js_link(e); }
                    else if (u[0] == 'j' && u[1] == 's' && u[2] == '!') br_js_code_link(u + 3);
                    else br_go(u, 1);
                }
            }
            return;
        }
        y += rh;
    }
}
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
static void build_wallpaper(void) {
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
    int s = 0; while (s < N_EXT && xapp[s].used) s++;
    if (s == N_EXT) return "Too many apps running (4 at most)";
    err = lapp_load(file, &h, app_mem[s], (u32)(uintptr_t)app_mem[s]);
    if (err) return err;
    struct xapp *p = &xapp[s];
    memset(p, 0, sizeof *p);
    p->used = 1; p->mem = app_mem[s]; p->entry = h.entry_off; p->native = native;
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
#define SM_N (N_PIN + 3)
#define SM_H (SM_HEAD + SM_N * SM_ITEM + 6)

static void theme_apply(int id) {
    if (id < 0 || id >= N_THEMES) id = 0;
    th_id = id; th = &themes[id];
    if (id == TH_UNITY) { area_x0 = LAUNCH_W; area_y0 = UBAR_H; area_y1 = H; sm_x = LAUNCH_W; sm_y = UBAR_H; }
    else { area_x0 = 0; area_y0 = 0; area_y1 = H - TB_H; sm_x = 2; sm_y = H - TB_H - SM_H; }
    start_open = 0;
    build_wallpaper();
    for (int a = 0; a < N_APPS; a++) clamp_win(&wins[a]);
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
    if (k == 1) { if (ref <= 10) draw_icon(ref, x, y); else if (ref == A_SOUND) draw_icon(12, x, y); else draw_icon(7, x, y); }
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
        if (i <= N_PIN) { static const int acts[1] = { CA_TODESK }; ctx_show(x, y, acts, 1, i == N_PIN ? A_SOUND : i); }
        return;
    }
    start_open = 0;
    for (int i = nz - 1; i >= 0; i--) { struct win *w = &wins[zo[i]]; if (!w->min && inrect(x, y, w->x, w->y, w->w, w->h)) return; }
    if (th_id == TH_UNITY ? (y < UBAR_H || x < LAUNCH_W) : y >= H - TB_H) return;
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
static void draw_window(int a) {
    struct win *w = &wins[a];
    int focus = top_app() == a;
    rect(w->x, w->y, w->w, w->h, focus ? th->frame_a : th->frame_i);
    gradient_v(w->x + 3, w->y + 3, w->w - 6, TITLE_H, focus ? th->ta1 : th->ti1, focus ? th->ta2 : th->ti2);
    u32 tc = focus ? th->txt_a : th->txt_i;
    int bx, by, bw, bh;
    close_rect(a, &bx, &by, &bw, &bh);
    if (th_id == TH_UNITY) {
        draw_str(w->x + 54, w->y + 11, w->title, tc);
        fill_circle(bx + 8, by + 8, 7, focus ? RGB(221, 72, 20) : RGB(110, 108, 100));
        line(bx + 5, by + 5, bx + 11, by + 11, C_LIGHT); line(bx + 11, by + 5, bx + 5, by + 11, C_LIGHT);
        min_rect(a, &bx, &by, &bw, &bh);
        fill_circle(bx + 8, by + 8, 7, RGB(110, 108, 100));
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
    fill_circle(16, H - TB_H / 2, 10, C_LIGHT);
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
    fill_circle(25, UBAR_H + 26, 15, C_LIGHT);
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
static void draw_bar(void) {
    if (th_id == TH_UNITY) bar_unity();
    else if (th_id == TH_KDE) bar_kde();
    else bar_xp();
}

static void draw_startmenu(void) {
    rect(sm_x, sm_y, SM_W, SM_H, th->menu_bg); frame(sm_x, sm_y, SM_W, SM_H, th->menu_edge);
    gradient_v(sm_x + 1, sm_y + 1, SM_W - 2, SM_HEAD - 1, th->menu_h1, th->menu_h2);
    rect(sm_x + 6, sm_y + 3, 32, 24, C_LIGHT);
    blit_argb(sm_x + 8, sm_y + 4, logoflag_W, logoflag_H, logoflag);
    draw_str(sm_x + 46, sm_y + 11, th->menu_title, C_LIGHT);
    static const u32 bc[N_PIN] = { RGB(60, 60, 70), RGB(60, 110, 220), RGB(220, 60, 50), RGB(240, 200, 60), RGB(120, 120, 130),
                                    RGB(40, 100, 220), RGB(80, 160, 80), RGB(140, 146, 160), RGB(60, 170, 70), RGB(90, 100, 120), RGB(40, 110, 220) };
    for (int i = 0; i < SM_N; i++) {
        int iy = sm_y + SM_HEAD + i * SM_ITEM;
        const char *t = i < N_PIN ? app_names[i] : i == N_PIN ? "Sound" : i == N_PIN + 1 ? "Restart" : "Shut Down";
        if (i == N_PIN + 1) rect(sm_x + 8, iy - 1, SM_W - 16, 1, th->menu_edge);
        int hot = inrect(mx, my, sm_x, iy, SM_W, SM_ITEM);
        if (hot) rect(sm_x + 2, iy, SM_W - 4, SM_ITEM, th->menu_hl);
        if (i < N_PIN) { rect(sm_x + 10, iy + 7, 10, 10, bc[i]); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        else if (i == N_PIN) { rect(sm_x + 10, iy + 7, 10, 10, RGB(150, 70, 200)); frame(sm_x + 10, iy + 7, 10, 10, C_DARK); }
        draw_str(sm_x + 34, iy + 8, t, hot ? th->menu_hl_fg : th->menu_fg);
    }
}

/* mouse arrow */
static const char *cur_shape[16] = {
    "X          ", "XX         ", "X.X        ", "X..X       ", "X...X      ", "X....X     ", "X.....X    ", "X......X   ",
    "X.......X  ", "X....XXXXX ", "X..X..X    ", "X.X X..X   ", "XX  X..X   ", "X    X..X  ", "     X..X  ", "      XX   ",
};
static void draw_cursor(void) {
    for (int j = 0; j < 16; j++) for (int i = 0; cur_shape[j][i]; i++) {
        char c = cur_shape[j][i];
        if (c == 'X') pset(mx + i, my + j, C_BLACK); else if (c == '.') pset(mx + i, my + j, C_LIGHT);
    }
}

/* --------------------------- events -------------------------------- */
static int drag_app = -1, drag_dx, drag_dy, press_app = -1;

static void start_item(int i) {
    if (i < N_PIN) open_app(i);
    else if (i == N_PIN) open_app(A_SOUND);
    else if (i == N_PIN + 1) reboot_now();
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
            int tx = cx + i * 144, sel = i == setup_theme;
            if (sel) rect(tx - 4, cy - 4, 136, 100, RGB(49, 106, 197));
            theme_preview(tx + 20, cy + 4, i);
            draw_str_c(tx + 52, cy + 48, themes[i].name, sel ? C_LIGHT : C_TEXT);
            draw_str_c(tx + 52, cy + 64, themes[i].menu_title, sel ? RGB(220, 230, 250) : C_DARK);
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
    if (setup_page == 2) for (int i = 0; i < N_THEMES; i++) if (inrect(mx_, my_, cx + i * 144 - 4, cy - 4, 136, 100)) { setup_theme = i; th_id = i; theme_apply(i); }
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
    draw_desktop();
    for (int i = 0; i < nz; i++) if (!wins[zo[i]].min) draw_window(zo[i]);
    draw_bar();
    if (start_open) draw_startmenu();
    ctx_draw();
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
    draw_str_c(W / 2, 276, "Starting LeactedOS...", RGB(70, 70, 70));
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
    theme_apply(th_id);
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
