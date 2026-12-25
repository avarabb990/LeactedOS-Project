/* memory.c - Memory match: turn two cards, find all 8 pairs in as few moves as you can. Click the cards. N shuffles again.
 * Your best (fewest moves) is kept in MEMORY.SCR. */
#include "../leact_util.h"

#define N 4
#define CW 66
#define TOP 38

static const struct leact_api *A;
static uint8_t card[N * N], up[N * N], done[N * N];
static int first = -1, second = -1, wait, moves, pairs, best;
static const uint32_t col[8] = { 0xE04848, 0xE8A030, 0xE8D848, 0x58C058, 0x40B0E0, 0x6070E8, 0xB060D8, 0xE070B0 };
static const char sym[8] = { 'A', 'K', 'M', 'S', 'X', 'Z', 'Q', 'W' };

static void load_best(void) {
    char b[12] = { 0 }; int n = A->file_read("MEMORY.SCR", b, 11), v = 0;
    for (int i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) v = v * 10 + b[i] - '0';
    best = v;
}
static void save_best(void) { char b[12]; lu_fmt(b, sizeof b, "%d", best); A->file_write("MEMORY.SCR", b, lu_strlen(b)); }
static void shuffle(void) {
    for (int i = 0; i < N * N; i++) { card[i] = (uint8_t)(i / 2); up[i] = done[i] = 0; }
    for (int i = N * N - 1; i > 0; i--) { int j = A->rand() % (i + 1); uint8_t t = card[i]; card[i] = card[j]; card[j] = t; }
    first = second = -1; wait = 0; moves = 0; pairs = 0;
}
static void pick(int i) {
    if (wait || i < 0 || i >= N * N || up[i] || done[i]) return;
    up[i] = 1; A->beep(600, 10);
    if (first < 0) { first = i; return; }
    second = i; moves++;
    if (card[first] == card[second]) {
        done[first] = done[second] = 1; first = second = -1; pairs++; A->beep(880, 60);
        if (pairs == 8 && (best == 0 || moves < best)) { best = moves; save_best(); }
    } else wait = 40;
}
static void draw(void) {
    A->rect(0, 0, N * CW + 8, TOP + N * CW + 8, RGB(30, 34, 52));
    char b[48]; lu_fmt(b, sizeof b, "Moves %d   Best %d", moves, best); A->text(8, 8, b, RGB(225, 228, 240));
    A->text(8, 22, pairs == 8 ? "All pairs found! N = again" : "Find the matching pairs", RGB(255, 225, 120));
    for (int i = 0; i < N * N; i++) {
        int x = 4 + (i % N) * CW, y = TOP + (i / N) * CW;
        int show = up[i] || done[i];
        uint32_t base = !show ? RGB(70, 90, 160) : done[i] ? RGB(60, 90, 70) : RGB(245, 245, 250);
        if (A->version >= 7) A->rrect(x + 2, y + 2, CW - 4, CW - 4, 8, 0, base); else A->rect(x + 2, y + 2, CW - 4, CW - 4, base);
        if (show) {
            char s[2] = { sym[card[i]], 0 };
            if (A->version >= 7) A->circle_aa(x + CW / 2, y + CW / 2, 18, col[card[i]]); else A->circle(x + CW / 2, y + CW / 2, 18, col[card[i]]);
            A->text_scaled(x + CW / 2 - 8, y + CW / 2 - 8, s, RGB(255, 255, 255), 2);
        } else A->text_scaled(x + CW / 2 - 8, y + CW / 2 - 8, "?", RGB(160, 180, 235), 2);
    }
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: load_best(); shuffle(); break;
    case EV_TICK: if (wait && --wait == 0) { up[first] = up[second] = 0; first = second = -1; } break;
    case EV_KEY: if (ev->key == 'n' || ev->key == 'N') shuffle(); break;
    case EV_CLICK: {
        int cx = (ev->x - 4) / CW, cy = (ev->y - TOP) / CW;
        if (ev->x >= 4 && ev->y >= TOP && cx < N && cy < N) pick(cy * N + cx);
        break; }
    case EV_DRAW: draw(); break;
    }
    return 0;
}
