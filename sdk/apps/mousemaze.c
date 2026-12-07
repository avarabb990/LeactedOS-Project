/* mousemaze.c - "Mousey Maze": a first-person ray-cast maze that shows off the API 3 mouse capture.
 *   Click inside the window to capture the mouse, then look around with it.
 *   W A S D / arrows move (hold Shift to run), the mouse wheel changes the field of view,
 *   Esc (or Ctrl+Alt) gives the mouse back.
 * Integer maths only. Angles are in quarter degrees (1440 = a full turn), world units are 1/1024 of a map cell. */
#include "../leact_util.h"

#define WIN_W 512
#define WIN_H 320
#define COLW 4                      /* each ray covers 4 pixels */
#define COLS (WIN_W / COLW)
#define MAPN 16
#define CELL 1024
#define STEP 32                     /* ray step = 1/32 of a cell */
#define MAXSTEPS (22 * 32)
#define TURN 1440

static const char *MAP[MAPN] = {
    "1111111111111111",
    "1..............1",
    "1.2222.1111.33.1",
    "1.2....1..1.3..1",
    "1.2.22.1..1.3.31",
    "1.2..2....1....1",
    "1.2222.11.1.11.1",
    "1......1..1....1",
    "1.1111.1.11.1111",
    "1.1....1....1..1",
    "1.1.3333.1111..1",
    "1.1......1.....1",
    "1.1.2222.1.1.1.1",
    "1.....2....1.1.1",
    "1.3333.2222.1..1",
    "1111111111111111",
};

static const struct leact_api *A;
static int sinT[TURN];
static int px = CELL * 3 / 2, py = CELL * 3 / 2, ang = 0, pitch = 0, fov = 64;
static int cap;

static int sinq(int a) { a %= TURN; if (a < 0) a += TURN; return sinT[a]; }
static int cosq(int a) { return sinq(a + TURN / 4); }

static void init_tables(void) {                       /* Bhaskara's sine approximation, x1024 */
    for (int i = 0; i < TURN; i++) {
        int q = i < TURN / 2 ? i : i - TURN / 2;
        int num = 4 * q * (TURN / 2 - q), den = (TURN / 2) * (TURN / 2) * 5 / 4 - q * (TURN / 2 - q);   /* 4q(720-q) / (648000 - q(720-q)) */
        int s = num * 1024 / den;
        sinT[i] = i < TURN / 2 ? s : -s;
    }
}

static int wall_at(int x, int y) {
    int cx = x / CELL, cy = y / CELL;
    if (x < 0 || y < 0 || cx >= MAPN || cy >= MAPN) return 1;
    return MAP[cy][cx] != '.' ? MAP[cy][cx] - '0' : 0;
}
static int blocked(int x, int y) {
    const int r = 190;
    return wall_at(x - r, y - r) || wall_at(x + r, y - r) || wall_at(x - r, y + r) || wall_at(x + r, y + r);
}

static void move(int dx, int dy) {                    /* slide along walls: x and y separately */
    if (!blocked(px + dx, py)) px += dx;
    if (!blocked(px, py + dy)) py += dy;
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static void tick(void) {
    int dx, dy;
    A->mouse_rel(&dx, &dy);                           /* always read, so old motion never piles up */
    int wheel = A->mouse_wheel();
    if (cap) {
        ang = (ang + dx + TURN * 8) % TURN;           /* 1 mouse count = a quarter of a degree */
        pitch = clampi(pitch - dy, -WIN_H / 3, WIN_H / 3);
        fov = clampi(fov - wheel * 4, 36, 110);
    }
    int fwd = 0, side = 0, turn = 0;
    if (A->key_held(0x11) || A->key_held(0x80 | 0x48)) fwd++;       /* W, Up */
    if (A->key_held(0x1F) || A->key_held(0x80 | 0x50)) fwd--;       /* S, Down */
    if (A->key_held(0x20)) side++;                                  /* D */
    if (A->key_held(0x1E)) side--;                                  /* A */
    if (A->key_held(0x80 | 0x4D)) turn++;                           /* Right */
    if (A->key_held(0x80 | 0x4B)) turn--;                           /* Left */
    ang = (ang + turn * 14 + TURN) % TURN;
    int sp = (A->key_held(0x2A) ? 100 : 55);
    int mx_ = (cosq(ang) * fwd - sinq(ang) * side) * sp / 1024;
    int my_ = (sinq(ang) * fwd + cosq(ang) * side) * sp / 1024;
    if (mx_ || my_) move(mx_, my_);
}

static uint32_t shade(int base, int dist, int dark) {          /* base 0xRRGGBB, dist in 1/1024 cells */
    int k = 256 - dist / 14; if (k < 40) k = 40;
    if (dark) k = k * 3 / 4;
    int r = ((base >> 16) & 255) * k / 256, g = ((base >> 8) & 255) * k / 256, b = (base & 255) * k / 256;
    return RGB(r, g, b);
}

static void draw_view(void) {
    int hz = WIN_H / 2 + pitch;                                 /* horizon */
    for (int i = 0; i < 8; i++) {                               /* sky and floor in bands */
        int y0 = i * hz / 8, y1 = (i + 1) * hz / 8;
        A->rect(0, y0, WIN_W, y1 - y0, RGB(30 + i * 9, 40 + i * 10, 90 + i * 12));
        int f0 = hz + i * (WIN_H - hz) / 8, f1 = hz + (i + 1) * (WIN_H - hz) / 8;
        A->rect(0, f0, WIN_W, f1 - f0, RGB(110 - i * 9, 90 - i * 8, 70 - i * 6));
    }
    static const int wallc[4] = { 0, 0xB04030, 0x4070B0, 0x40A060 };
    for (int c = 0; c < COLS; c++) {
        int off = (c - COLS / 2) * fov * 4 / COLS;              /* quarter degrees from the view direction */
        int a = ang + off;
        int dxs = cosq(a) / (1024 / STEP), dys = sinq(a) / (1024 / STEP);
        int x = px, y = py, hit = 0, side = 0, steps = 0;
        for (; steps < MAXSTEPS; steps++) {
            int ox = x / CELL;
            x += dxs; y += dys;
            hit = wall_at(x, y);
            if (hit) { side = (x / CELL) != ox; break; }
        }
        if (!hit) continue;
        int dist = steps * STEP * cosq(off) / 1024; if (dist < 40) dist = 40;
        int h = WIN_H * 820 / dist; if (h > WIN_H * 3) h = WIN_H * 3;
        int u = (side ? y : x) % CELL;
        int mortar = (u % 256) < 14;
        uint32_t col = shade(wallc[hit], dist, side || mortar);
        int y0 = hz - h / 2, y1 = hz + h / 2;
        if (y0 < 0) y0 = 0;
        if (y1 > WIN_H) y1 = WIN_H;
        A->rect(c * COLW, y0, COLW, y1 - y0, col);
    }
}

static void draw_hud(void) {
    char t[80];
    lu_fmt(t, sizeof t, "FOV %d", fov);
    A->text(6, 6, t, 0xFFFFFF);
    A->text(6, WIN_H - 14, cap ? "Mouse look ON  -  Esc or Ctrl+Alt to release" : "Click the window to capture the mouse", cap ? 0x80FF80 : 0xFFFF80);
    A->rect(WIN_W / 2 - 6, WIN_H / 2 + pitch - 1, 13, 1, 0xFFFFFF);          /* crosshair */
    A->rect(WIN_W / 2, WIN_H / 2 + pitch - 6, 1, 13, 0xFFFFFF);
    int mx = WIN_W - MAPN * 5 - 8, my = 8;                                     /* minimap */
    A->rect(mx - 2, my - 2, MAPN * 5 + 4, MAPN * 5 + 4, 0x000000);
    for (int j = 0; j < MAPN; j++) for (int i = 0; i < MAPN; i++)
        A->rect(mx + i * 5, my + j * 5, 5, 5, MAP[j][i] != '.' ? 0x909090 : 0x303030);
    int ppx = mx + px * 5 / CELL, ppy = my + py * 5 / CELL;
    A->rect(ppx - 1, ppy - 1, 3, 3, 0xFFE040);
    A->line(ppx, ppy, ppx + cosq(ang) * 8 / 1024, ppy + sinq(ang) * 8 / 1024, 0xFFE040);
}

LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: init_tables(); A->set_title("Mousey Maze"); break;
    case EV_TICK: tick(); break;
    case EV_CLICK: A->mouse_capture(1); cap = 1; A->mouse_rel(&(int){0}, &(int){0}); break;
    case EV_KEY: if (ev->key == LK_ESC) { A->mouse_capture(0); cap = 0; } break;
    case EV_CLOSE: A->mouse_capture(0); break;
    case EV_DRAW: draw_view(); draw_hud(); break;
    }
    return 0;
}
