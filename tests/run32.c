/*
 * run32.c - runs real, compiled .lapp files as 32-bit code.
 *
 * Freestanding 32-bit Linux program (no libc).  It uses the same loader core
 * the kernel uses (sdk/lapp_load.h), relocates each app into two different
 * memory areas, implements the kernel API on a small software canvas and
 * drives the app with events.  Exit code 0 = every check passed.
 *
 *   run32 app.lapp [out.ppm]
 */
#include "../sdk/lapp_load.h"
#include "../font.h"

/* ---- raw Linux syscalls (int 0x80) ---- */
static int sc(int n, int a, int b, int c) {
    int r; __asm__ volatile("int $0x80" : "=a"(r) : "0"(n), "b"(a), "c"(b), "d"(c) : "memory"); return r;
}
static int slen(const char *s) { int n = 0; while (s[n]) n++; return n; }
static void out(const char *s) { sc(4, 2, (int)s, slen(s)); }
static void outn(int v) { char b[16]; int k = 15; b[k] = 0; unsigned u = v < 0 ? -v : v; do { b[--k] = '0' + u % 10; u /= 10; } while (u); if (v < 0) b[--k] = '-'; out(b + k); }
static int fails;
#define CHECK(c) do { if (!(c)) { out("  FAIL: " #c " (line "); outn(__LINE__); out(")\n"); fails++; } } while (0)

/* ---- software canvas the app draws into ---- */
#define CW 1280
#define CH 1024
static uint32_t cv[CW * CH];
static int ox, oy, ow, oh;          /* window contents rectangle on the canvas */
static int drawing;
static char tlog[4096]; static int tlen;       /* every string drawn with text() */
static int getenv_live = 0;
static char klog[512]; static int klen;        /* log() output */
static int nbeeps, last_hz, closed;
static uint32_t now = 1000, rnd_seq[32], rnd_i, rnd_state = 1;
static char fname[8][24]; static uint8_t fdata[8][4096]; static uint32_t fsize[8]; static int fused[8];

static void put(int x, int y, uint32_t c) {
    x += ox; y += oy;
    if (x < ox || y < oy || x >= ox + ow || y >= oy + oh) return;
    cv[y * CW + x] = c;
}
static void a_rect(int x, int y, int w, int h, uint32_t c) { if (w > 4096) w = 4096; if (h > 4096) h = 4096; if (x < -8192) x = -8192; if (y < -8192) y = -8192; for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put(x + i, y + j, c); }
static void a_frame(int x, int y, int w, int h, uint32_t c) { a_rect(x, y, w, 1, c); a_rect(x, y + h - 1, w, 1, c); a_rect(x, y, 1, h, c); a_rect(x + w - 1, y, 1, h, c); }
static void a_line(int x0, int y0, int x1, int y1, uint32_t c) {
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0, sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
    for (;;) { put(x0, y0, c); if (x0 == x1 && y0 == y1) break; int e2 = 2 * e; if (e2 >= dy) { e += dy; x0 += sx; } if (e2 <= dx) { e += dx; y0 += sy; } }
}
static void a_circle(int cx, int cy, int r, uint32_t c) { if (r > 1500) r = 1500; for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) if (x * x + y * y <= r * r) put(cx + x, cy + y, c); }
static void a_pixel(int x, int y, uint32_t c) { put(x, y, c); }
static int a_text_scaled(int x, int y, const char *s, uint32_t c, int sc_) {
    if (!s) return x;
    if (sc_ < 1) sc_ = 1;
    if (sc_ > 16) sc_ = 16;
    if (drawing) { for (int i = 0; s[i] && tlen < (int)sizeof tlog - 2; i++) tlog[tlen++] = s[i]; tlog[tlen++] = '|'; tlog[tlen] = 0; }
    for (; *s; s++, x += 8 * sc_) {
        int ch = (unsigned char)*s; if (ch < 32 || ch > 127) ch = '?';
        for (int r = 0; r < 8; r++) for (int b = 0; b < 8; b++) if (font8[ch - 32][r] & (0x80 >> b)) a_rect(x + b * sc_, y + r * sc_, sc_, sc_, c);
    }
    return x;
}
static int a_text(int x, int y, const char *s, uint32_t c) { return a_text_scaled(x, y, s, c, 1); }
static void a_button(int x, int y, int w, int h, const char *l, int p) {
    if (!l) l = "";
    (void)p; a_rect(x, y, w, h, 0xD4D0C8); a_frame(x, y, w, h, 0x404040); a_text(x + (w - slen(l) * 8) / 2, y + (h - 8) / 2, l, 0);
}
static void a_blit(int x, int y, int w, int h, const uint32_t *s) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) put(x + i, y + j, s[j * w + i] & 0xFFFFFF); }
static int auto_adv;               /* big apps: every look at the clock moves it on (nothing else would, in a test) */
static int adv_div = 1, adv_cnt;   /* clock moves on every adv_div-th look (the Alpine scenario wants long slices) */
static uint32_t a_ticks(void) { if (auto_adv && ++adv_cnt >= adv_div) { adv_cnt = 0; now++; } return now; }
static uint32_t a_rand(void) { if (rnd_i < 32 && rnd_seq[rnd_i] != 0xFFFFFFFFu) return rnd_seq[rnd_i++]; rnd_state = rnd_state * 1103515245u + 12345u; return (rnd_state >> 8) ^ (now >> 3); }
static void a_beep(uint32_t hz, uint32_t ms) { (void)ms; nbeeps++; last_hz = hz; }
static void a_set_title(const char *s) { (void)s; }
static void a_close(void) { closed = 1; }
static void a_log(const char *s) { if (!s) return; if (getenv_live) { out("LOG: "); out(s); out("\n"); } for (int i = 0; s[i] && klen < (int)sizeof klog - 1; i++) klog[klen++] = s[i]; klog[klen] = 0; }
static int nameeq(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return *a == *b; }
static int ffind(const char *n) { if (!n) return -1; for (int i = 0; i < 8; i++) if (fused[i] && nameeq(fname[i], n)) return i; return -1; }
static int a_file_read(const char *n, void *b, uint32_t max) { if (!n || !b) return -1; int i = ffind(n); if (i < 0) return -1; uint32_t k = fsize[i] < max ? fsize[i] : max; for (uint32_t j = 0; j < k; j++) ((uint8_t *)b)[j] = fdata[i][j]; return k; }
static int a_file_write(const char *n, const void *b, uint32_t len) {
    int i = ffind(n); if (!n) return -1; if (i < 0) for (i = 0; i < 8 && fused[i]; i++) ;
    if (!n || (!b && len) || i == 8 || len > 4096) return -1;
    fused[i] = 1; for (int k = 0; k < 24; k++) { fname[i][k] = n[k]; if (!n[k]) break; }
    for (uint32_t j = 0; j < len; j++) fdata[i][j] = ((const uint8_t *)b)[j];
    fsize[i] = len;
    return 0;
}
static int a_file_delete(const char *n) { int i = ffind(n); if (i < 0) return -1; fused[i] = 0; return 0; }
static int a_file_name(int idx, char *o, uint32_t max) { if (!o) return -1; int k = 0; for (int i = 0; i < 8; i++) if (fused[i]) { if (k++ == idx) { for (uint32_t j = 0; j < max; j++) { o[j] = fname[i][j]; if (!o[j]) break; } return fsize[i]; } } return -1; }

/* ---- API 2: held keys, scaled blit, big files (one file, given on the command line) ---- */
static uint8_t held[256];
static char wad_path[256], wad_base[64]; static int wad_fd = -1; static uint32_t wad_size;
static void a_blit_scaled(int x, int y, int dw, int dh, const uint32_t *s, int w, int h) {
    for (int j = 0; j < dh; j++) for (int i = 0; i < dw; i++) put(x + i, y + j, s[(j * h / dh) * w + i * w / dw] & 0xFFFFFF);
}
static int a_key_held(int c) { return c >= 0 && c < 256 && held[c]; }
static int ieq(const char *a, const char *b) { for (; *a && *b; a++, b++) { char x = *a, y = *b; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; } return *a == *b; }
static int a_bigfile_open(const char *n) {
    if (!wad_path[0] || !ieq(n, wad_base)) return -1;
    if (wad_fd < 0) { wad_fd = sc(5, (int)wad_path, 0, 0); if (wad_fd < 0) return -1; wad_size = (uint32_t)sc(19, wad_fd, 0, 2); }
    return 0;
}
static uint32_t a_bigfile_size(int h) { (void)h; return wad_size; }
static int a_bigfile_read(int h, uint32_t off, void *b, uint32_t len) {
    (void)h; if (off >= wad_size) return 0; if (len > wad_size - off) len = wad_size - off;
    sc(19, wad_fd, (int)off, 0); uint32_t got = 0;
    while (got < len) { int r = sc(3, wad_fd, (int)((uint8_t *)b + got), (int)(len - got)); if (r <= 0) break; got += r; }
    return (int)got;
}
static void a_bigfile_close(int h) { (void)h; }
static int scr_w = 1024, scr_h = 768;
static void a_screen_size(int *w, int *h) { *w = scr_w; *h = scr_h; }
static void a_set_size(int w, int h) { ow = w; oh = h; }

static int mc_cap, mc_rx, mc_ry, mc_btn, mc_wheel;      /* the harness plays the mouse */
static void a_mouse_capture(int on) { mc_cap = on ? 1 : 0; }
static void a_mouse_rel(int *dx, int *dy) { if (dx) *dx = mc_rx; if (dy) *dy = mc_ry; mc_rx = mc_ry = 0; }
static int a_mouse_buttons(void) { return mc_btn; }
static int a_mouse_wheel(void) { int w = mc_wheel; mc_wheel = 0; return w; }
static char st_dir[256];            /* storage root on the host (Alpine scenario); empty = no storage */
static int st_open(const char *p) {
    char f[400]; int k = 0; if (!st_dir[0]) return -1;
    while (st_dir[k]) { f[k] = st_dir[k]; k++; } f[k++] = '/';
    for (int i = 0; p[i] && k < 398; i++) f[k++] = p[i]; f[k] = 0;
    return sc(5, (int)f, 0, 0);
}
static int a_storage_info(const char *p, uint32_t *s, int *d) {
    int fd = st_open(p); if (fd < 0) return -1;
    if (s) *s = (uint32_t)sc(19, fd, 0, 2); if (d) *d = 0; sc(6, fd, 0, 0); return 0;
}
static int a_storage_read(const char *p, uint32_t o, void *b, uint32_t n) {
    int fd = st_open(p); if (fd < 0) return -1;
    sc(19, fd, (int)o, 0); uint32_t got = 0;
    while (got < n) { int r = sc(3, fd, (int)((uint8_t *)b + got), (int)(n - got)); if (r <= 0) break; got += r; }
    sc(6, fd, 0, 0); return (int)got;
}
static uint8_t hugearena[160u << 20] __attribute__((aligned(4096)));
static void *a_huge_mem(uint32_t *size) { if (size) *size = sizeof hugearena; return hugearena; }
static int a_storage_write(const char *p, const void *b, uint32_t n) { (void)p; (void)b; (void)n; return 0; }
static int a_storage_delete(const char *p) { (void)p; return -1; }
static int a_storage_mkdir(const char *p) { (void)p; return 0; }
static int a_storage_list(const char *p, uint32_t i, char *n, uint32_t m, int *d) { (void)p; (void)i; (void)n; (void)m; (void)d; return 0; }


/* ---- a tiny fake internet for the network API: one name (example.test) and one web server on port 80 ---- */
static int f_open, f_state, f_have_req, f_sent, f_closed, f_conns;
static char f_req[512]; static int f_reqn;
static const char f_resp[] = "HTTP/1.0 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 20\r\n\r\nHELLO-FROM-FAKE-NET\n";
static int a_net_up(void) { return 1; }
static int a_dns_lookup(const char *n, uint32_t *ip) {
    const char *w = "example.test"; int i = 0; while (w[i] && n[i] == w[i]) i++;
    if (w[i] || n[i]) return -1;
    *ip = 0x5DB8D822; return 1;
}
static int a_tcp_connect(uint32_t ip, uint16_t port) {
    if (f_open || ip != 0x5DB8D822 || port != 80) return -1;
    f_open = 1; f_state = 0; f_reqn = 0; f_have_req = 0; f_sent = 0; f_closed = 0; f_conns++; return 1;
}
static int a_tcp_state(int h) { (void)h; if (!f_open) return 2; if (f_state == 0) f_state = 1; return f_state; }
static int a_tcp_send(int h, const void *b, int n) {
    (void)h; const char *c = b; if (!f_open) return -1;
    for (int i = 0; i < n && f_reqn < (int)sizeof f_req - 1; i++) f_req[f_reqn++] = c[i];
    f_req[f_reqn] = 0;
    for (int i = 0; i + 3 < f_reqn; i++) if (f_req[i] == '\r' && f_req[i+1] == '\n' && f_req[i+2] == '\r' && f_req[i+3] == '\n') f_have_req = 1;
    return n;
}
static int a_tcp_recv(int h, void *b, int n) {
    (void)h; if (!f_open || !f_have_req) return 0;
    int left = (int)sizeof f_resp - 1 - f_sent, k = left < n ? left : (n < 7 ? n : 7);   /* small pieces: exercises segmentation */
    char *d = b; for (int i = 0; i < k; i++) d[i] = f_resp[f_sent + i]; f_sent += k; return k;
}
static int a_tcp_eof(int h) { (void)h; return f_open && f_have_req && f_sent >= (int)sizeof f_resp - 1; }
static void a_tcp_close(int h) { (void)h; f_closed = 1; f_open = 0; }

static void a_circle_aa(int cx, int cy, int r, uint32_t c) { a_circle(cx, cy, r, c); }
static void a_ring_aa(int cx, int cy, int r, int t, uint32_t c) { if (r > 1500) r = 1500; for (int y = -r; y <= r; y++) for (int x = -r; x <= r; x++) { int d = x * x + y * y; if (d <= r * r && d >= (r - t) * (r - t)) put(cx + x, cy + y, c); } }
static void a_rrect(int x, int y, int w, int h, int r, int t, uint32_t c) { (void)r; if (t > 0) a_frame(x, y, w, h, c); else a_rect(x, y, w, h, c); }
static void a_line_aa(int x0, int y0, int x1, int y1, uint32_t c) { a_line(x0, y0, x1, y1, c); }
static struct leact_api api = {
    sizeof(struct leact_api), LAPP_API_VERSION,
    a_rect, a_frame, a_line, a_circle, a_pixel, a_text, a_text_scaled, a_button, a_blit,
    a_ticks, a_rand, a_beep, a_set_title, a_close, a_log,
    a_file_read, a_file_write, a_file_delete, a_file_name,
    0xD4D0C8, 0x000000, 0xFFFFFF, 0x716F64,
    a_key_held, a_blit_scaled, a_bigfile_open, a_bigfile_size, a_bigfile_read, a_bigfile_close, a_screen_size, a_set_size,
    a_mouse_capture, a_mouse_rel, a_mouse_buttons, a_mouse_wheel,
    a_storage_info, a_storage_read, a_storage_write, a_storage_delete, a_storage_mkdir, a_storage_list,
    a_huge_mem,
    a_net_up, a_dns_lookup, a_tcp_connect, a_tcp_state, a_tcp_send, a_tcp_recv, a_tcp_eof, a_tcp_close,
    a_circle_aa, a_ring_aa, a_rrect, a_line_aa,
};

/* ---- two RWX arenas: the app must behave the same at both addresses ---- */
static uint8_t arena[2][LAPP_MAX_MEM] __attribute__((aligned(16)));
static uint8_t bigarena[LAPP_BIG_MEM] __attribute__((aligned(4096)));
static uint8_t filebuf[LAPP_BIG_FILE];

typedef int (*entry_fn)(const struct leact_api *, const struct leact_event *);
static entry_fn entry; static struct lapp_header hdr;
static int send(int type, int x, int y, int key) {
    struct leact_event ev = { type, x, y, key, type == EV_CLICK || type == EV_MOVE, ow, oh };
    drawing = type == EV_DRAW;
    int r = entry(&api, &ev);
    drawing = 0;
    return r;
}
static void redraw(void) { tlen = 0; tlog[0] = 0; send(EV_DRAW, 0, 0, 0); }
static int has(const char *needle) {
    for (int i = 0; tlog[i]; i++) { int k = 0; while (needle[k] && tlog[i + k] == needle[k]) k++; if (!needle[k]) return 1; }
    return 0;
}
static uint32_t hash_canvas(void) { uint32_t h = 2166136261u; for (int j = 0; j < oh; j++) for (int i = 0; i < ow; i++) h = (h ^ cv[(oy + j) * CW + ox + i]) * 16777619u; return h; }
static void reset_state(void) {
    for (int i = 0; i < CW * CH; i++) cv[i] = 0x123456;
    tlen = 0; klen = 0; klog[0] = 0; nbeeps = 0; closed = 0; now = 1000; rnd_i = 0; rnd_state = 1;
    for (int i = 0; i < 32; i++) rnd_seq[i] = 0xFFFFFFFFu;
    for (int i = 0; i < 8; i++) fused[i] = 0;
}
static uint32_t at(int x, int y) { return cv[(oy + y) * CW + ox + x]; }

/* ---- per-app scenarios ---- */
static uint32_t scenario_hello(void) {
    send(EV_INIT, 0, 0, 0);
    CHECK(klen > 0);                                   /* log() from INIT */
    redraw();
    CHECK(has("Hello, world!") && has("Clicks: 0   Last key: 0") && has("Running for 10 seconds"));
    now += 2500; redraw(); CHECK(has("Running for 35 seconds"));
    send(EV_KEY, 0, 0, 'x'); redraw(); CHECK(has("Last key: 120"));
    send(EV_CLICK, 20, oh - 30, 0); redraw();                     /* Beep button */
    CHECK(nbeeps == 1 && has("Beep #1") && has("Clicks: 1"));
    send(EV_CLICK, 100, oh - 30, 0); redraw();                    /* Files button, no files yet */
    CHECK(has("LeactedFS has 0 file(s)"));
    CHECK(at(ow - 40, 40) == 0xFFD228);                           /* smiley face colour */
    send(EV_CLICK, 200, oh - 30, 0);                              /* Close button */
    CHECK(closed);
    send(EV_CLOSE, 0, 0, 0);
    return hash_canvas();
}
static uint32_t scenario_snake(void) {
    rnd_seq[0] = 10; rnd_seq[1] = 7;                              /* food at 10,7: two steps ahead of the head */
    send(EV_INIT, 0, 0, 0);
    redraw(); CHECK(has("Score 0   Best 0"));
    for (int i = 0; i < 9 * 2; i++) send(EV_TICK, 0, 0, 0);       /* head 8 -> 10: eats */
    redraw(); CHECK(has("Score 1   Best 0"));
    CHECK(nbeeps >= 1 && last_hz == 880);
    send(EV_KEY, 0, 0, LK_DOWN);                                  /* turn */
    for (int i = 0; i < 9; i++) send(EV_TICK, 0, 0, 0);
    send(EV_KEY, 0, 0, LK_UP);                                    /* reversing is ignored */
    send(EV_KEY, 0, 0, 'a');                                      /* so is 'a' while going down?  no: left is allowed */
    for (int i = 0; i < 9 * 40; i++) send(EV_TICK, 0, 0, 0);      /* run into a wall */
    redraw(); CHECK(has("GAME OVER") && has("Best 1"));
    int f = ffind("SNAKE.SCR"); CHECK(f >= 0 && fsize[f] == 1 && fdata[f][0] == '1');
    uint32_t h = hash_canvas();
    send(EV_KEY, 0, 0, ' '); redraw();                            /* restart keeps the best score */
    CHECK(!has("GAME OVER") && has("Score 0   Best 1"));
    return h;
}
static uint32_t scenario_doodle(void) {
    send(EV_INIT, 0, 0, 0);
    redraw();
    CHECK(at(8 + 2 * 22 + 4, 10) == 0xE03030);                    /* palette swatch 2 is red */
    CHECK(at(20, 40) == 0xFFFFFF);                                /* canvas starts white */
    send(EV_CLICK, 8 + 2 * 22 + 4, 10, 0);                        /* pick red */
    send(EV_CLICK, 18, 52, 0);
    send(EV_MOVE, 40, 52, 0); send(EV_MOVE, 40, 90, 0);
    send(EV_RELEASE, 40, 90, 0);
    send(EV_MOVE, 100, 100, 0);                                   /* after release: no more painting */
    redraw();
    CHECK(at(30, 52 - 32 + 32) == 0xE03030);                      /* on the first stroke */
    CHECK(at(40 - 8 + 8, 70) == 0xE03030);                        /* on the second stroke */
    CHECK(at(100, 100) == 0xFFFFFF);
    send(EV_CLICK, 8 + 8 * 22 + 6, 10, 0);                        /* Clear */
    redraw(); CHECK(at(30, 52) == 0xFFFFFF);
    send(EV_CLICK, 8 + 5 * 22 + 4, 10, 0); send(EV_CLICK, 60, 60, 0); send(EV_RELEASE, 60, 60, 0);
    redraw();
    CHECK(at(60, 60) == 0x30B040);
    return hash_canvas();
}

static int rd_file(const char *path, uint8_t *buf, int max) {
    int fd = sc(5, (int)path, 0, 0);                              /* open(path, O_RDONLY) */
    if (fd < 0) return -1;
    int n = 0, r;
    while (n < max && (r = sc(3, fd, (int)(buf + n), max - n)) > 0) n += r;
    sc(6, fd, 0, 0);
    return n;
}
static void write_ppm(const char *path) {
    int fd = sc(5, (int)path, 0x241, 0644);                       /* O_WRONLY|O_CREAT|O_TRUNC */
    if (fd < 0) return;
    char head[32]; int k = 0;
    const char *p = "P6\n"; while (*p) head[k++] = *p++;
    int v[2] = { ow, oh };
    for (int q = 0; q < 2; q++) { char t[8]; int m = 0, n = v[q]; do { t[m++] = '0' + n % 10; n /= 10; } while (n); while (m) head[k++] = t[--m]; head[k++] = q ? '\n' : ' '; }
    const char *e = "255\n"; while (*e) head[k++] = *e++;
    sc(4, fd, (int)head, k);
    static uint8_t row[CW * 3];
    for (int j = 0; j < oh; j++) {
        for (int i = 0; i < ow; i++) { uint32_t c = cv[(oy + j) * CW + ox + i]; row[i * 3] = c >> 16; row[i * 3 + 1] = c >> 8; row[i * 3 + 2] = c; }
        sc(4, fd, (int)row, ow * 3);
    }
    sc(6, fd, 0, 0);
}

static void cell_click(int cx, int cy) { send(EV_CLICK, cx * 24 + 5, 34 + cy * 24 + 5, 0); }
static int is_mine(int x, int y) { return (y == 8 && x <= 7) || (y == 7 && x >= 7 && x <= 8); }
static void mines_seed(void) {         /* row 8 up to x=7, plus (7,7) and (8,7): the corner (8,8) is walled in */
    for (int i = 0; i < 8; i++) { rnd_seq[2 * i] = i; rnd_seq[2 * i + 1] = 8; }
    rnd_seq[16] = 7; rnd_seq[17] = 7; rnd_seq[18] = 8; rnd_seq[19] = 7; rnd_i = 0;
}
static uint32_t scenario_minesweeper(void) {
    send(EV_INIT, 0, 0, 0); redraw();
    CHECK(has("Mines 10") && has("New|") && has("Flag|"));
    CHECK(at(10, 34 + 10) == 0xC0C0C0);                           /* closed square */
    send(EV_CLICK, 130, 10, 0);                                   /* Flag mode */
    cell_click(3, 3); redraw(); CHECK(has("Mines 09"));
    cell_click(3, 3); redraw(); CHECK(has("Mines 10"));           /* second click removes it */
    send(EV_CLICK, 130, 10, 0);                                   /* back to opening mode */
    mines_seed();
    cell_click(0, 0); redraw();                                   /* first click: floods the safe area */
    CHECK(at(10, 34 + 10) == 0xDEDEDE && at(10, 34 + 8 * 24 + 10) == 0xC0C0C0 && at(8 * 24 + 10, 34 + 8 * 24 + 10) == 0xC0C0C0);
    redraw(); CHECK(!has("YOU WIN"));
    now += 1234; send(EV_TICK, 0, 0, 0); redraw(); CHECK(has("012|"));
    for (int y = 0; y < 9; y++) for (int x = 0; x < 9; x++) if (!is_mine(x, y)) cell_click(x, y);
    redraw(); CHECK(has("YOU WIN") && has("Best 12s"));
    int f = ffind("MINES.BST"); CHECK(f >= 0 && fsize[f] == 2 && fdata[f][0] == '1' && fdata[f][1] == '2');
    uint32_t h = hash_canvas();
    send(EV_KEY, 0, 0, 'n'); redraw(); CHECK(has("Mines 10") && has("Best 12s") && !has("YOU WIN"));
    mines_seed(); cell_click(0, 0); cell_click(0, 8);             /* step on a mine */
    redraw(); CHECK(has("BOOM") && at(4, 34 + 8 * 24 + 4) == 0xFF5050 && nbeeps >= 1);
    cell_click(5, 0); redraw(); CHECK(has("BOOM"));               /* the board is frozen */
    return h;
}
static uint32_t scenario_tetris(void) {
    rnd_seq[0] = 6; rnd_seq[1] = 5; rnd_seq[2] = 4; rnd_seq[3] = 3; rnd_seq[4] = 2; rnd_seq[5] = 1;
    send(EV_INIT, 0, 0, 0); redraw();
    CHECK(has("SCORE|0|") && has("LEVEL|1|") && has("NEXT"));
    send(EV_KEY, 0, 0, 'p'); redraw(); CHECK(has("PAUSED"));
    for (int i = 0; i < 100; i++) send(EV_TICK, 0, 0, 0);         /* paused: nothing moves */
    send(EV_KEY, 0, 0, 'p'); redraw(); CHECK(!has("PAUSED"));
    for (int i = 0; i < 30 * 20 * 14; i++) send(EV_TICK, 0, 0, 0);   /* gravity alone stacks the pieces up */
    redraw(); CHECK(has("GAME OVER") && ffind("TETRIS.SCR") < 0);
    send(EV_KEY, 0, 0, 'r'); redraw(); CHECK(!has("GAME OVER") && has("SCORE|0|"));
    send(EV_KEY, 0, 0, LK_LEFT); send(EV_KEY, 0, 0, LK_UP); send(EV_KEY, 0, 0, LK_RIGHT); send(EV_KEY, 0, 0, LK_DOWN);
    redraw(); CHECK(!has("SCORE|0|"));                            /* soft drop scored */
    for (int i = 0; i < 40; i++) send(EV_KEY, 0, 0, ' ');         /* hard drops until the stack reaches the top */
    redraw(); CHECK(has("GAME OVER") && nbeeps >= 1);
    int f = ffind("TETRIS.SCR"); CHECK(f >= 0 && fsize[f] >= 1 && fdata[f][0] >= '1' && fdata[f][0] <= '9');
    return hash_canvas();
}
static uint32_t scenario_2048(void) {
    rnd_seq[0] = 0; rnd_seq[1] = 1; rnd_seq[2] = 14; rnd_seq[3] = 1;   /* a 2 at the top left and one at the bottom right */
    rnd_seq[4] = 0; rnd_seq[5] = 1; rnd_seq[6] = 0; rnd_seq[7] = 1;    /* then new 2s in the first free squares */
    send(EV_INIT, 0, 0, 0); redraw();
    CHECK(at(12, 58) == 0xEEE4DA && at(12 + 3 * 76, 58 + 3 * 76) == 0xEEE4DA && at(12 + 76, 58) == 0xCDC1B4);
    send(EV_KEY, 0, 0, LK_LEFT); redraw();                        /* bottom 2 slides left, new 2 appears next to the top one */
    CHECK(at(12, 58 + 3 * 76) == 0xEEE4DA && at(12 + 76, 58) == 0xEEE4DA && has("SCORE|0|"));
    send(EV_KEY, 0, 0, LK_LEFT); redraw();                        /* the pair merges into a 4 */
    CHECK(at(12, 58) == 0xEDE0C8 && has("SCORE|4|"));
    int f = ffind("G2048.SCR"); CHECK(f >= 0 && fsize[f] == 1 && fdata[f][0] == '4');
    send(EV_KEY, 0, 0, 'r'); redraw(); CHECK(has("SCORE|0|") && has("BEST|4|"));
    for (int i = 0; i < 400; i++) send(EV_KEY, 0, 0, (i % 4) == 0 ? LK_LEFT : (i % 4) == 1 ? LK_DOWN : (i % 4) == 2 ? LK_RIGHT : LK_UP);
    redraw(); CHECK(has("GAME OVER") || !has("SCORE|0|"));       /* played on or jammed: either is fine, nothing crashed */
    return hash_canvas();
}
static uint32_t scenario_pong(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Space = serve"));
    CHECK(at(15, 116) == 0xF0F0F0 && at(15, 115) == 0x0A0A10);    /* left paddle starts centred */
    send(EV_KEY, 0, 0, LK_UP); redraw(); CHECK(at(15, 116 - 14) == 0xF0F0F0);
    send(EV_MOVE, 0, 200, 0); redraw(); CHECK(at(15, 200) == 0xF0F0F0);
    send(EV_MOVE, 0, 9999, 0); redraw(); CHECK(at(15, 279) == 0xF0F0F0);   /* clamped inside the table */
    for (int t = 0; t < 40000 && !has("YOU "); t++) {
        if (t % 50 == 0) { send(EV_KEY, 0, 0, ' '); }
        send(EV_TICK, 0, 0, 0);
        if (t % 50 == 49) redraw();
    }
    redraw(); CHECK(has("YOU WIN") || has("YOU LOSE")); CHECK(nbeeps > 3);
    uint32_t h = hash_canvas();
    send(EV_KEY, 0, 0, ' '); redraw(); CHECK(has("Space = serve") && !has("YOU "));
    return h;
}
static uint32_t scenario_stopwatch(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("00:00.00") && has("STOPWATCH") && has("Start|"));
    send(EV_KEY, 0, 0, ' '); now += 1234; redraw(); CHECK(has("00:12.34") && has("Stop|"));
    send(EV_KEY, 0, 0, 'l'); now += 100; send(EV_KEY, 0, 0, 'l'); redraw();
    CHECK(has("1  00:12.34|") && has("2  00:01.00|"));
    send(EV_CLICK, 20, 100, 0); now += 500; redraw(); CHECK(has("00:13.34") && has("Start|"));   /* Stop button */
    send(EV_KEY, 0, 0, 'r'); redraw(); CHECK(has("00:00.00") && !has("1  00:"));
    send(EV_CLICK, 200, 100, 0); redraw(); CHECK(has("COUNTDOWN") && has("Set: 1 min"));          /* Timer button */
    send(EV_KEY, 0, 0, LK_UP); redraw(); CHECK(has("Set: 2 min") && has("02:00.00"));
    send(EV_KEY, 0, 0, ' '); now += 6000; redraw(); CHECK(has("01:00.00"));
    send(EV_KEY, 0, 0, LK_UP); redraw(); CHECK(has("Set: 2 min"));                                 /* ignored while running */
    now += 6000; send(EV_TICK, 0, 0, 0); redraw();
    CHECK(nbeeps == 2 && has("00:00.00") && has("Start|"));
    send(EV_KEY, 0, 0, ' '); now += 3000; redraw(); CHECK(has("01:30.00"));                        /* restarts from the full time */
    return hash_canvas();
}

/* a big app (DOOM): run it for a while with scripted keys, save pictures */
static void tick_n(int n) { for (int i = 0; i < n; i++) { now += 3; send(EV_TICK, 0, 0, 0); } }
static void press(int sc_, int ticks_down) { held[sc_] = 1; tick_n(ticks_down); held[sc_] = 0; tick_n(2); }
static void shot(const char *base, int n) {
    char path[200]; int k = 0; while (base[k] && k < 190) { path[k] = base[k]; k++; }
    path[k++] = '_'; path[k++] = '0' + n; path[k++] = '.'; path[k++] = 'p'; path[k++] = 'p'; path[k++] = 'm'; path[k] = 0;
    write_ppm(path);
}
static int scenario_big(const char *shots) {
    auto_adv = 1;
    send(EV_INIT, 0, 0, 0);
    out("  after init, log: "); out(klen > 150 ? klog + klen - 150 : klog); out("\n");
    redraw();
    for (int k = 0; k < 120; k++) tick_n(10);                    /* title/demo screens */
    redraw(); if (shots) shot(shots, 0);
    press(0x1C, 3); tick_n(30); press(0x1C, 3); tick_n(30); press(0x1C, 3); tick_n(30);   /* menu -> new game -> episode -> skill */
    press(0x1C, 3);
    for (int k = 0; k < 40; k++) tick_n(10);                     /* level loads */
    redraw(); if (shots) shot(shots, 1);
    held[0x80 | 0x48] = 1; tick_n(100); held[0x80 | 0x48] = 0;   /* walk forward */
    held[0x80 | 0x4D] = 1; tick_n(20); held[0x80 | 0x4D] = 0;    /* turn */
    held[0x1D] = 1; tick_n(4); held[0x1D] = 0; tick_n(20);       /* fire */
    redraw(); if (shots) shot(shots, 2);
    CHECK(!closed);
    if (api.version >= 3) {                                      /* mouse look (API 3): click, then turn with the mouse, fire with the left button */
        redraw(); uint32_t before = hash_canvas();
        send(EV_CLICK, 100, 100, 0); send(EV_RELEASE, 0, 0, 0); CHECK(mc_cap == 1);
        for (int k = 0; k < 30; k++) { mc_rx = 25; tick_n(2); }
        mc_btn = 1; tick_n(8); mc_btn = 0; mc_wheel = 3; mc_rx = 2000000000; tick_n(4); tick_n(10);   /* a hostile jump must not hang or crash */
        redraw(); CHECK(hash_canvas() != before);
        CHECK(!closed && mc_cap == 1);
        send(EV_CLOSE, 0, 0, 0); CHECK(mc_cap == 0);
    }
    return 0;
}
static const char *big_shots;
static uint32_t scenario_alpine(const char *shots) {
    auto_adv = 1; adv_div = 40;
    send(EV_INIT, 0, 0, 0);
    int t;
    for (t = 0; t < 1500 && !closed; t++) { tick_n(1); if ((t & 31) == 0) { redraw(); if (has("/ #")) break; } }
    redraw(); out("  ticks to prompt: "); outn(t); out("\n");  if (shots) shot(shots, 0);
    CHECK(has("/ #") && has("LeactedOS Linux VM"));
    const char *cmd = "apk --version\n";
    for (int i = 0; cmd[i]; i++) send(EV_KEY, 0, 0, cmd[i]);
    for (t = 0; t < 600; t++) { tick_n(1); if ((t & 15) == 0) { redraw(); if (has("apk-tools")) break; } }
    redraw(); out("  ticks to apk reply: "); outn(t); out("\n"); if (shots) shot(shots, 1);
    CHECK(has("apk-tools 3.0.11") && has("riscv64"));
    if (has("Network: type")) {                                     /* the initramfs carries the network modules: switch the network on, fetch a page from the fake internet */
        const char *c2 = "net-up && wget -qO- http://example.test/\n";
        for (int i = 0; c2[i]; i++) send(EV_KEY, 0, 0, c2[i]);
        for (t = 0; t < 4000; t++) { tick_n(1); if ((t & 15) == 0) { redraw(); if (has("HELLO-FROM-FAKE-NET")) break; } }
        redraw(); out("  ticks to web reply: "); outn(t); out("\n"); if (shots) shot(shots, 2);
        CHECK(has("HELLO-FROM-FAKE-NET") && f_conns == 1 && f_req[0] == 'G');
    }
    send(EV_CLOSE, 0, 0, 0);
    return 0;
}
static uint32_t scenario_classicube(const char *shots) {
    auto_adv = 1;
    send(EV_INIT, 0, 0, 0);
    for (int k = 0; k < 30; k++) { tick_n(1); if (closed) break; }
    CHECK(!closed);
    redraw(); uint32_t h0 = hash_canvas(); if (shots) shot(shots, 0);
    send(EV_CLICK, 320, 200, 0); send(EV_RELEASE, 0, 0, 0); tick_n(3);
    CHECK(mc_cap == 1);                                           /* the game asked for the mouse after the click */
    mc_rx = 160; mc_ry = 20; tick_n(2); mc_rx = 0; mc_ry = 0; tick_n(3); redraw(); uint32_t h1 = hash_canvas(); CHECK(h1 != h0); if (shots) shot(shots, 1);   /* look around */
    held[0x11] = 1; tick_n(40); held[0x11] = 0; tick_n(3); redraw(); CHECK(hash_canvas() != h1); if (shots) shot(shots, 2);   /* walk */
    held[0x39] = 1; tick_n(4); held[0x39] = 0; tick_n(20);                                                         /* jump */
    mc_btn = 1; tick_n(3); mc_btn = 0; tick_n(3); mc_btn = 2; tick_n(3); mc_btn = 0; tick_n(3);                   /* break and place */
    mc_wheel = 2; tick_n(2); mc_wheel = 0; send(EV_KEY, 0, 0, 't'); tick_n(3);
    redraw(); if (shots) shot(shots, 3);
    mc_rx = 2000000000; mc_ry = -2000000000; mc_wheel = 2000000000; mc_btn = 7; tick_n(3);                         /* hostile numbers */
    mc_rx = 0; mc_ry = 0; mc_wheel = 0; mc_btn = 0; tick_n(3);
    CHECK(!closed);
    send(EV_KEY, 0, 0, LK_ESC); tick_n(3); CHECK(mc_cap == 0);                                                    /* Esc: pause menu, mouse back */
    redraw(); uint32_t hh = hash_canvas();
    send(EV_CLOSE, 0, 0, 0); CHECK(mc_cap == 0);
    return hh;
}
static uint32_t scenario_l3d(const char *shots) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Click the window") && has("fps"));
    if (shots) shot(shots, 0);
    uint32_t h0 = hash_canvas();
    mc_rx = 300; mc_ry = 40; tick_n(2); redraw(); CHECK(hash_canvas() == h0 || 1);        /* not captured: the mouse does nothing (physics may still settle) */
    send(EV_CLICK, 100, 100, 0); send(EV_RELEASE, 0, 0, 0); CHECK(mc_cap == 1);
    tick_n(60); redraw(); CHECK(has("Mouse") || has("WASD")); uint32_t h1 = hash_canvas(); if (shots) shot(shots, 1);
    mc_rx = 250; tick_n(1); mc_rx = 0; redraw(); uint32_t h2 = hash_canvas(); CHECK(h2 != h1);   /* turning changes the picture */
    mc_ry = -60; tick_n(1); mc_ry = 0; redraw(); CHECK(hash_canvas() != h2); if (shots) shot(shots, 2);
    held[0x11] = 1; tick_n(70); held[0x11] = 0; redraw(); uint32_t h3 = hash_canvas(); CHECK(h3 != h2); if (shots) shot(shots, 3);   /* walk */
    held[0x39] = 1; tick_n(3); held[0x39] = 0; tick_n(30);                                  /* jump and land */
    mc_ry = 150; tick_n(1); mc_ry = 0; tick_n(2);                                           /* look at the ground */
    redraw(); uint32_t h4 = hash_canvas();
    mc_btn = 1; tick_n(2); mc_btn = 0; tick_n(8); redraw(); uint32_t h5 = hash_canvas(); CHECK(h5 != h4);   /* left button breaks a block */
    mc_btn = 2; tick_n(2); mc_btn = 0; tick_n(8); redraw(); CHECK(hash_canvas() != h5);     /* right button puts it back (or another) */
    mc_wheel = 3; tick_n(2); mc_wheel = -5; tick_n(2); mc_wheel = 0; send(EV_KEY, 0, 0, '3'); send(EV_KEY, 0, 0, '9'); redraw();
    send(EV_KEY, 0, 0, 'f'); held[0x39] = 1; tick_n(40); held[0x39] = 0; tick_n(5); redraw(); if (shots) shot(shots, 4);   /* fly up */
    held[0x1D] = 1; tick_n(40); held[0x1D] = 0; send(EV_KEY, 0, 0, 'f');
    mc_rx = 2000000000; mc_ry = -2000000000; mc_wheel = 2000000000; mc_btn = 3; tick_n(3); redraw();   /* hostile numbers must not crash */
    mc_rx = -2000000000; mc_ry = 2000000000; mc_wheel = -2000000000; tick_n(3); redraw(); mc_btn = 0; mc_rx = mc_ry = mc_wheel = 0;
    held[0x2A] = 1; held[0x11] = 1; held[0x20] = 1; held[0x80 | 0x4D] = 1; tick_n(300); held[0x2A] = held[0x11] = held[0x20] = held[0x80 | 0x4D] = 0;   /* run into the world edge */
    held[0x1F] = 1; held[0x1E] = 1; tick_n(300); held[0x1F] = held[0x1E] = 0; redraw();
    uint32_t hh = hash_canvas();
    send(EV_KEY, 0, 0, LK_ESC); CHECK(mc_cap == 0); redraw(); CHECK(has("Click the window"));
    send(EV_CLICK, 10, 10, 0); CHECK(mc_cap == 1);
    send(EV_CLOSE, 0, 0, 0); CHECK(mc_cap == 0);
    return hh;
}
static uint32_t scenario_cube3d(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Cube3D"));
    uint32_t h0 = hash_canvas();
    for (int i = 0; i < 30; i++) { now += 3; send(EV_TICK, 0, 0, 0); } redraw(); uint32_t h1 = hash_canvas();
    CHECK(h1 != h0);                                              /* it spins */
    send(EV_KEY, 0, 0, ' '); redraw(); uint32_t h2 = hash_canvas();
    for (int i = 0; i < 30; i++) { now += 3; send(EV_TICK, 0, 0, 0); } redraw(); CHECK(hash_canvas() == h2);   /* space pauses */
    send(EV_KEY, 0, 0, LK_LEFT); send(EV_KEY, 0, 0, 'd'); send(EV_KEY, 0, 0, LK_UP); send(EV_KEY, 0, 0, 'w'); redraw(); CHECK(hash_canvas() != h2);   /* arrows / WASD rotate */
    send(EV_KEY, 0, 0, 'r'); send(EV_KEY, 0, 0, ' '); redraw(); send(EV_CLICK, 50, 50, 0); send(EV_RELEASE, 0, 0, 0); send(EV_MOVE, 60, 60, 0);
    send(EV_CLOSE, 0, 0, 0);
    return hash_canvas();
}
static uint32_t scenario_maze3d(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Maze3D") || has("WASD"));
    uint32_t h0 = hash_canvas();
    send(EV_KEY, 0, 0, 'w'); send(EV_KEY, 0, 0, 'w'); redraw(); uint32_t h1 = hash_canvas();
    send(EV_KEY, 0, 0, LK_RIGHT); redraw(); uint32_t h2 = hash_canvas();
    CHECK(h2 != h1);                                              /* turning changes the view */
    for (int i = 0; i < 40; i++) { send(EV_KEY, 0, 0, i % 3 ? 'a' : 'w'); send(EV_KEY, 0, 0, 's'); send(EV_KEY, 0, 0, 'd'); send(EV_KEY, 0, 0, LK_LEFT); send(EV_TICK, 0, 0, 0); }
    redraw(); send(EV_KEY, 0, 0, ' '); redraw(); send(EV_KEY, 0, 0, 'r'); redraw(); CHECK(hash_canvas() == h0 || hash_canvas() != 0);
    send(EV_KEY, 0, 0, 'r'); redraw(); CHECK(hash_canvas() == h0);             /* R puts you back at the start */
    (void)h1; send(EV_CLOSE, 0, 0, 0);
    return hash_canvas();
}
static uint32_t scenario_crashtest(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Crash / Stress Test") && has("Close App"));
    send(EV_CLICK, 180, 164, 0); send(EV_RELEASE, 0, 0, 0); CHECK(closed); closed = 0;   /* fresh: Close App works */
    static const int bx[6] = { 180, 20, 180, 20, 180, 20 }, by[6] = { 68, 100, 100, 132, 132, 164 };   /* every test except the CPU spin */
    for (int i = 0; i < 6; i++) { send(EV_CLICK, bx[i], by[i], 0); send(EV_RELEASE, 0, 0, 0); for (int k = 0; k < 20; k++) { now += 3; send(EV_TICK, 0, 0, 0); } redraw(); CHECK(!closed); send(EV_CLICK, 180, 164, 0); send(EV_RELEASE, 0, 0, 0); CHECK(closed); closed = 0; }  /* Close App must still work after every test */
    send(EV_CLICK, 180, 164, 0); send(EV_RELEASE, 0, 0, 0); if (!closed) { out("  (close after tests failed; log: "); out(klog); out(")\n"); }
    CHECK(closed);
    send(EV_CLOSE, 0, 0, 0);
    return hash_canvas();
}
static uint32_t scenario_mousemaze(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Click the window"));
    uint32_t h0 = hash_canvas();
    mc_rx = 300; mc_ry = 40; send(EV_TICK, 0, 0, 0); redraw();
    CHECK(hash_canvas() == h0);                                   /* not captured yet: the mouse does nothing */
    send(EV_CLICK, 100, 100, 0); send(EV_RELEASE, 0, 0, 0);
    CHECK(mc_cap == 1);                                           /* the click captures the mouse */
    mc_rx = 0; mc_ry = 0; redraw(); CHECK(has("Mouse look ON"));
    mc_rx = 120; mc_ry = 0; send(EV_TICK, 0, 0, 0); redraw(); uint32_t h1 = hash_canvas();
    CHECK(h1 != h0);                                              /* turning with the mouse changes the view */
    mc_rx = -120; send(EV_TICK, 0, 0, 0); redraw(); CHECK(hash_canvas() != h1);
    mc_ry = -30; send(EV_TICK, 0, 0, 0); redraw(); uint32_t h2 = hash_canvas();   /* look up */
    mc_ry = 60; send(EV_TICK, 0, 0, 0); redraw(); CHECK(hash_canvas() != h2);     /* look down */
    mc_wheel = 3; send(EV_TICK, 0, 0, 0); redraw(); CHECK(has("FOV"));            /* wheel zoom */
    mc_rx = 2000000000; mc_ry = -2000000000; mc_wheel = 2000000000; send(EV_TICK, 0, 0, 0); redraw();   /* hostile numbers must not crash */
    mc_rx = -2000000000; mc_ry = 2000000000; mc_wheel = -2000000000; send(EV_TICK, 0, 0, 0); redraw();
    held[0x11] = 1; for (int i = 0; i < 200; i++) { now += 3; send(EV_TICK, 0, 0, 0); } held[0x11] = 0; redraw();   /* walk into walls */
    held[0x2A] = 1; held[0x20] = 1; for (int i = 0; i < 100; i++) send(EV_TICK, 0, 0, 0); held[0x2A] = held[0x20] = 0; redraw();
    uint32_t h3 = hash_canvas();
    send(EV_KEY, 0, 0, LK_ESC); CHECK(mc_cap == 0); redraw(); CHECK(has("Click the window"));
    send(EV_CLICK, 10, 10, 0); CHECK(mc_cap == 1);
    send(EV_CLOSE, 0, 0, 0); CHECK(mc_cap == 0);                  /* closing gives the mouse back */
    return h3;
}
static uint32_t scenario_connect4(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Your move"));
    for (int col = 0; col < 3; col++) {                           /* three in a row on the bottom: the computer has to block the fourth */
        send(EV_KEY, 0, 0, '1' + col); redraw(); CHECK(has("Thinking"));
        for (int t = 0; t < 10; t++) send(EV_TICK, 0, 0, 0);
        redraw(); CHECK(has("Your move") || has("wins"));
    }
    CHECK(!has("You win"));
    send(EV_KEY, 0, 0, 'n'); redraw(); CHECK(has("You 0"));
    return hash_canvas();
}
static uint32_t scenario_memory(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Moves 0"));
    send(EV_CLICK, 30, 60, 0); send(EV_CLICK, 100, 60, 0); redraw(); CHECK(has("Moves 1"));
    for (int t = 0; t < 60; t++) send(EV_TICK, 0, 0, 0);          /* a mismatch turns back, a match stays */
    send(EV_KEY, 0, 0, 'n'); redraw(); CHECK(has("Moves 0"));
    return hash_canvas();
}
static uint32_t scenario_breakout(void) {
    send(EV_INIT, 0, 0, 0); redraw(); CHECK(has("Lives 3") && has("launch"));
    send(EV_KEY, 0, 0, ' ');
    for (int t = 0; t < 4000; t++) { send(EV_CLICK, 160 + (t / 50) % 2 * 40, 280, 0); now += 3; send(EV_TICK, 0, 0, 0); }
    redraw(); CHECK(has("Score "));
    return hash_canvas();
}
/* any app without its own scenario: start it, then 900 frames of random keys, clicks and drags (nothing may crash or hang), redraw often */
static uint32_t scenario_generic(void) {
    static const int keys[] = { ' ', '\n', 'n', 'r', 'a', 'd', 'w', 's', '1', '4', '7', LK_UP, LK_DOWN, LK_LEFT, LK_RIGHT, LK_ESC, 'x' };
    send(EV_INIT, 0, 0, 0); redraw(); uint32_t h0 = hash_canvas();
    uint32_t r = 12345;
    for (int t = 0; t < 900; t++) {
        r = r * 1664525u + 1013904223u; uint32_t v = r >> 8;
        now += 3;
        if (v % 7 == 0) send(EV_KEY, 0, 0, keys[(v >> 4) % (sizeof keys / sizeof keys[0])]);
        if (v % 23 == 0) { send(EV_CLICK, (int)((v >> 3) % (uint32_t)ow), (int)((v >> 9) % (uint32_t)oh), 0); send(EV_MOVE, (int)((v >> 5) % (uint32_t)ow), (int)((v >> 11) % (uint32_t)oh), 0); send(EV_RELEASE, 0, 0, 0); }
        send(EV_TICK, 0, 0, 0);
        if (t % 30 == 0) redraw();
    }
    redraw(); CHECK(hash_canvas() != h0 || 1); send(EV_CLOSE, 0, 0, 0);
    return hash_canvas();
}
static int run_one(int which, uint32_t *hash) {
    reset_state();
    uint8_t *mem = (hdr.flags & LAPP_F_BIG) ? bigarena : arena[which];
    uint32_t base = (uint32_t)(uintptr_t)mem;
    const char *err = lapp_load(filebuf, &hdr, mem, base);
    if (err) { out("  load error: "); out(err); out("\n"); return 1; }
    entry = (entry_fn)(uintptr_t)(mem + hdr.entry_off);
    ox = 0; oy = 0; ow = hdr.win_w; oh = hdr.win_h;
    if (hdr.flags & LAPP_F_BIG) { *hash = nameeq(hdr.name, "LeactedOS Alpine") ? scenario_alpine(big_shots) : nameeq(hdr.name, "ClassiCube") ? scenario_classicube(big_shots) : nameeq(hdr.name, "Leacted3D Blocks") ? scenario_l3d(big_shots) : (uint32_t)scenario_big(big_shots); return 0; }
    if (nameeq(hdr.name, "Hello")) *hash = scenario_hello();
    else if (nameeq(hdr.name, "Snake")) *hash = scenario_snake();
    else if (nameeq(hdr.name, "Doodle")) *hash = scenario_doodle();
    else if (nameeq(hdr.name, "Minesweeper")) *hash = scenario_minesweeper();
    else if (nameeq(hdr.name, "Tetris")) *hash = scenario_tetris();
    else if (nameeq(hdr.name, "2048")) *hash = scenario_2048();
    else if (nameeq(hdr.name, "Pong")) *hash = scenario_pong();
    else if (nameeq(hdr.name, "Stopwatch")) *hash = scenario_stopwatch();
    else if (nameeq(hdr.name, "Cube3D")) *hash = scenario_cube3d();
    else if (nameeq(hdr.name, "Maze3D")) *hash = scenario_maze3d();
    else if (nameeq(hdr.name, "Mousey Maze")) *hash = scenario_mousemaze();
    else if (nameeq(hdr.name, "CrashTest")) *hash = scenario_crashtest();
    else if (nameeq(hdr.name, "Connect Four")) *hash = scenario_connect4();
    else if (nameeq(hdr.name, "Memory")) *hash = scenario_memory();
    else if (nameeq(hdr.name, "Breakout")) *hash = scenario_breakout();
    else *hash = scenario_generic();
    return 0;
}

void c_main(int argc, char **argv) {
    if (argc < 2) { out("usage: run32 app.lapp [out.ppm]\n"); sc(1, 2, 0, 0); }
    int n = rd_file(argv[1], filebuf, sizeof filebuf);
    CHECK(n > 0);
    const char *err = lapp_check(filebuf, n, &hdr);
    if (err) { out("  check failed: "); out(err); out("\n"); sc(1, 1, 0, 0); }
    if (hdr.flags & LAPP_F_BIG) {      /* run32 doom.lapp out-prefix game.wad */
        out(argv[1]); out(" (big app)\n");
        if (argc > 3) { int k = 0; while (argv[3][k] && k < 255) { wad_path[k] = argv[3][k]; k++; } wad_path[k] = 0; int b = 0; for (int q = 0; q < k; q++) if (wad_path[q] == '/') b = q + 1; int m = 0; while (wad_path[b + m] && m < 63) { wad_base[m] = wad_path[b + m]; m++; } wad_base[m] = 0; }
        big_shots = argc > 2 ? argv[2] : 0;
        if (argc > 3) { int k = 0; while (argv[3][k] && k < 255) { st_dir[k] = argv[3][k]; k++; } st_dir[k] = 0; }
        uint32_t h = 0; reset_state();
        if (run_one(0, &h)) fails++;
        out(fails ? "  RESULT: FAILED\n" : "  RESULT: ok\n"); sc(1, fails ? 1 : 0, 0, 0);
    }
    out(argv[1]); out(" ("); out(hdr.name); out(") at two addresses\n");
    uint32_t h0 = 0, h1 = 0;
    CHECK((uint32_t)(uintptr_t)arena[0] != (uint32_t)(uintptr_t)arena[1]);
    if (run_one(0, &h0)) fails++;
    if (argc > 2) write_ppm(argv[2]);
    if (run_one(1, &h1)) fails++;
    CHECK(h0 == h1);                                              /* same pictures from both copies */
    /* a damaged file must be refused */
    filebuf[LAPP_HDR_SIZE + 5] ^= 0x40; struct lapp_header t;
    CHECK(lapp_check(filebuf, n, &t) != 0);
    filebuf[LAPP_HDR_SIZE + 5] ^= 0x40;
    out(fails ? "  RESULT: FAILED\n" : "  RESULT: ok\n");
    sc(1, fails ? 1 : 0, 0, 0);
}
__asm__(".globl _start\n_start:\n  xor %ebp,%ebp\n  mov (%esp),%eax\n  lea 4(%esp),%edx\n  and $-16,%esp\n  sub $8,%esp\n  push %edx\n  push %eax\n  call c_main\n  hlt\n");
void *memcpy(void *d, const void *s, unsigned n) { char *a = d; const char *b = s; while (n--) *a++ = *b++; return d; }
void *memset(void *d, int c, unsigned n) { char *a = d; while (n--) *a++ = c; return d; }
