/* asteroids.c - Asteroids. Left/Right turn, Up thrust, Space fire, N new game. Rocks split in two; clear them all for the next wave.
 * Integer maths only (positions are 1/256 pixel). Best score is kept in ASTEROID.SCR. */
#include "../leact_util.h"

#define W 400
#define H 300
#define NR 24
#define NB 6

static const struct leact_api *A;
static const int16_t sn[32] = { 0,50,98,142,181,213,237,251,256,251,237,213,181,142,98,50,0,-50,-98,-142,-181,-213,-237,-251,-256,-251,-237,-213,-181,-142,-98,-50 };
static int cs(int a) { return sn[(a + 8) & 31]; }
static int sin_(int a) { return sn[a & 31]; }
struct rock { int on, x, y, vx, vy, size, rot, spin; uint8_t rad[10]; };
static struct rock rocks[NR];
static struct { int on, x, y, vx, vy, life; } bul[NB];
static int sx, sy, svx, svy, ang, alive, inv, lives, score, best, wave, over, cool, respawn, turnt;

static void load_best(void) {
    char b[12] = { 0 }; int n = A->file_read("ASTEROID.SCR", b, 11), v = 0;
    for (int i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) v = v * 10 + b[i] - '0';
    best = v;
}
static void save_best(void) { char b[12]; lu_fmt(b, sizeof b, "%d", best); A->file_write("ASTEROID.SCR", b, lu_strlen(b)); }
static int radius(int size) { return size == 3 ? 28 : size == 2 ? 16 : 9; }
static void add_rock(int x, int y, int size) {
    for (int i = 0; i < NR; i++) if (!rocks[i].on) {
        struct rock *r = &rocks[i]; r->on = 1; r->x = x; r->y = y; r->size = size;
        int sp = 80 + (4 - size) * 60;
        r->vx = ((int)(A->rand() % (2 * sp + 1)) - sp); r->vy = ((int)(A->rand() % (2 * sp + 1)) - sp);
        if (!r->vx && !r->vy) r->vx = sp;
        r->rot = A->rand() & 31; r->spin = (int)(A->rand() % 3) - 1;
        for (int k = 0; k < 10; k++) r->rad[k] = (uint8_t)(190 + A->rand() % 66);
        return;
    }
}
static void new_wave(void) {
    wave++;
    for (int i = 0; i < wave + 2 && i < 8; i++) {
        int x, y; do { x = (int)(A->rand() % W); y = (int)(A->rand() % H); } while (x > W / 2 - 60 && x < W / 2 + 60 && y > H / 2 - 60 && y < H / 2 + 60);
        add_rock(x * 256, y * 256, 3);
    }
}
static void place_ship(void) { sx = W / 2 * 256; sy = H / 2 * 256; svx = svy = 0; ang = 24; alive = 1; inv = 100; respawn = 0; }
static void restart(void) {
    for (int i = 0; i < NR; i++) rocks[i].on = 0;
    for (int i = 0; i < NB; i++) bul[i].on = 0;
    score = 0; lives = 3; wave = 0; over = 0; cool = 0; place_ship(); new_wave();
}
static int wrap(int v, int m) { m *= 256; while (v < 0) v += m; while (v >= m) v -= m; return v; }
static int rock_count(void) { int n = 0; for (int i = 0; i < NR; i++) n += rocks[i].on; return n; }
static void shoot(void) {
    if (!alive || cool) return;
    for (int i = 0; i < NB; i++) if (!bul[i].on) {
        bul[i].on = 1; bul[i].x = sx + cs(ang) * 12; bul[i].y = sy + sin_(ang) * 12;
        bul[i].vx = svx + cs(ang) * 7 / 2; bul[i].vy = svy + sin_(ang) * 7 / 2; bul[i].life = 45; cool = 8; A->beep(900, 8); return;
    }
}
static void blow(struct rock *r) {
    int sz = r->size; r->on = 0; score += sz == 3 ? 20 : sz == 2 ? 50 : 100; A->beep(120 + 60 * sz, 40);
    if (sz > 1) { add_rock(r->x, r->y, sz - 1); add_rock(r->x, r->y, sz - 1); }
}
static void step(void) {
    if (over) return;
    if (cool) cool--;
    if (alive) {
        if (A->key_held(0x80 | 0x4B) || A->key_held(0x1E)) { if (++turnt >= 2) { ang--; turnt = 0; } }
        if (A->key_held(0x80 | 0x4D) || A->key_held(0x20)) { if (++turnt >= 2) { ang++; turnt = 0; } }
        if (A->key_held(0x80 | 0x48) || A->key_held(0x11)) { svx += cs(ang) / 14; svy += sin_(ang) / 14; }
        if (A->key_held(0x39)) shoot();
        svx = svx * 253 / 256; svy = svy * 253 / 256;
        sx = wrap(sx + svx, W); sy = wrap(sy + svy, H);
        if (inv) inv--;
    } else if (respawn && --respawn == 0) place_ship();
    for (int i = 0; i < NB; i++) if (bul[i].on) {
        bul[i].x = wrap(bul[i].x + bul[i].vx, W); bul[i].y = wrap(bul[i].y + bul[i].vy, H);
        if (--bul[i].life <= 0) bul[i].on = 0;
    }
    for (int i = 0; i < NR; i++) if (rocks[i].on) {
        struct rock *r = &rocks[i];
        r->x = wrap(r->x + r->vx, W); r->y = wrap(r->y + r->vy, H);
        if ((A->ticks() & 3) == 0) r->rot += r->spin;
        int rr = radius(r->size);
        for (int b = 0; b < NB; b++) if (bul[b].on) {
            int dx = (bul[b].x - r->x) / 256, dy = (bul[b].y - r->y) / 256;
            if (dx * dx + dy * dy < rr * rr) { bul[b].on = 0; blow(r); break; }
        }
        if (r->on && alive && !inv) {
            int dx = (sx - r->x) / 256, dy = (sy - r->y) / 256, q = rr + 5;
            if (dx * dx + dy * dy < q * q) {
                alive = 0; A->beep(90, 200);
                if (--lives <= 0) { over = 1; if (score > best) { best = score; save_best(); } } else respawn = 60;
            }
        }
    }
    if (!rock_count()) new_wave();
}
static void ln(int x0, int y0, int x1, int y1, uint32_t c) { if (A->version >= 7) A->line_aa(x0, y0, x1, y1, c); else A->line(x0, y0, x1, y1, c); }
static void draw_rock(const struct rock *r) {
    int rr = radius(r->size), px = 0, py = 0, fx = 0, fy = 0;
    for (int k = 0; k <= 10; k++) {
        int a = (k % 10) * 32 * 10 / 10 / 10 + r->rot * 0;                /* 10 corners spread round the circle */
        int ai = (k % 10) * 32 / 10 + r->rot;
        int rad = rr * r->rad[k % 10] / 256;
        (void)a;
        int x = r->x / 256 + cs(ai) * rad / 256, y = r->y / 256 + sin_(ai) * rad / 256;
        if (k == 0) { fx = x; fy = y; } else ln(px, py, x, y, RGB(210, 214, 226));
        px = x; py = y;
    }
    (void)fx; (void)fy;
}
static void draw(void) {
    A->rect(0, 0, W, H, RGB(6, 8, 18));
    for (int i = 0; i < NR; i++) if (rocks[i].on) draw_rock(&rocks[i]);
    for (int i = 0; i < NB; i++) if (bul[i].on) A->rect(bul[i].x / 256 - 1, bul[i].y / 256 - 1, 3, 3, RGB(255, 240, 120));
    if (alive && (!inv || (A->ticks() & 4))) {
        int x = sx / 256, y = sy / 256;
        int nx = x + cs(ang) * 11 / 256, ny = y + sin_(ang) * 11 / 256;
        int lx = x + cs(ang + 13) * 9 / 256, ly = y + sin_(ang + 13) * 9 / 256;
        int rx = x + cs(ang - 13) * 9 / 256, ry = y + sin_(ang - 13) * 9 / 256;
        ln(nx, ny, lx, ly, RGB(120, 220, 255)); ln(nx, ny, rx, ry, RGB(120, 220, 255)); ln(lx, ly, rx, ry, RGB(120, 220, 255));
        if (A->key_held(0x80 | 0x48) || A->key_held(0x11)) { int fx = x - cs(ang) * 12 / 256, fy = y - sin_(ang) * 12 / 256; ln((lx + rx) / 2, (ly + ry) / 2, fx, fy, RGB(255, 160, 60)); }
    }
    char b[64]; lu_fmt(b, sizeof b, "Score %d   Best %d   Ships %d   Wave %d", score, best, lives, wave);
    A->text(6, 6, b, RGB(210, 215, 235));
    if (over) { A->rect(110, 120, 180, 50, RGB(0, 0, 0)); A->frame(110, 120, 180, 50, RGB(255, 255, 255)); A->text(156, 132, "GAME OVER", RGB(255, 90, 90)); A->text(130, 150, "N = new game", RGB(255, 255, 255)); }
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: load_best(); restart(); break;
    case EV_TICK: step(); break;
    case EV_KEY: if (ev->key == 'n' || ev->key == 'N') restart(); break;
    case EV_DRAW: draw(); break;
    }
    return 0;
}
