/* connect4.c - Connect Four against the computer (you are red, you start).
 * Click a column, or press 1-7 (or Left/Right and Enter). N starts a new game. */
#include "../leact_util.h"

#define COLS 7
#define ROWS 6
#define CELL 46
#define TOP 40
#define DEPTH 5

enum { NONE, HUMAN, CPU };
static const struct leact_api *A;
static uint8_t g[ROWS][COLS];
static int turn, winner, over, sel = 3, pending, wl[4][2], wins_h, wins_c;

static int drop_row(int c) { for (int r = ROWS - 1; r >= 0; r--) if (!g[r][c]) return r; return -1; }
static int four(int p, int r, int c, int dr, int dc, int out[4][2]) {
    for (int i = 0; i < 4; i++) {
        int rr = r + dr * i, cc = c + dc * i;
        if (rr < 0 || rr >= ROWS || cc < 0 || cc >= COLS || g[rr][cc] != p) return 0;
        if (out) { out[i][0] = rr; out[i][1] = cc; }
    }
    return 1;
}
static int find_win(int out[4][2]) {
    static const int d[4][2] = { { 0, 1 }, { 1, 0 }, { 1, 1 }, { 1, -1 } };
    for (int p = HUMAN; p <= CPU; p++)
        for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) for (int k = 0; k < 4; k++)
            if (four(p, r, c, d[k][0], d[k][1], out)) return p;
    return 0;
}
static int full(void) { for (int c = 0; c < COLS; c++) if (!g[0][c]) return 0; return 1; }
static int score_window(int r, int c, int dr, int dc) {
    int me = 0, you = 0;
    for (int i = 0; i < 4; i++) {
        int rr = r + dr * i, cc = c + dc * i;
        if (rr < 0 || rr >= ROWS || cc < 0 || cc >= COLS) return 0;
        if (g[rr][cc] == CPU) me++; else if (g[rr][cc] == HUMAN) you++;
    }
    if (me && you) return 0;
    if (me) return me == 3 ? 50 : me == 2 ? 6 : 1;
    if (you) return you == 3 ? -60 : you == 2 ? -7 : -1;
    return 0;
}
static int eval(void) {
    static const int d[4][2] = { { 0, 1 }, { 1, 0 }, { 1, 1 }, { 1, -1 } };
    int s = 0;
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
        if (c == 3 && g[r][c] == CPU) s += 3;
        for (int k = 0; k < 4; k++) s += score_window(r, c, d[k][0], d[k][1]);
    }
    return s;
}
/* negamax with alpha-beta; side = who moves; returns the score for the CPU */
static int search(int depth, int alpha, int beta, int side) {
    int w = find_win(0);
    if (w == CPU) return 100000 + depth;
    if (w == HUMAN) return -100000 - depth;
    if (full()) return 0;
    if (depth == 0) return eval();
    static const int order[COLS] = { 3, 2, 4, 1, 5, 0, 6 };
    int best = side == CPU ? -1000000 : 1000000;
    for (int i = 0; i < COLS; i++) {
        int c = order[i], r = drop_row(c);
        if (r < 0) continue;
        g[r][c] = (uint8_t)side;
        int v = search(depth - 1, alpha, beta, side == CPU ? HUMAN : CPU);
        g[r][c] = 0;
        if (side == CPU) { if (v > best) best = v; if (best > alpha) alpha = best; }
        else { if (v < best) best = v; if (best < beta) beta = best; }
        if (alpha >= beta) break;
    }
    return best;
}
static void check_end(void) {
    winner = find_win(wl);
    if (winner || full()) { over = 1; if (winner == HUMAN) wins_h++; else if (winner == CPU) wins_c++; A->beep(winner == HUMAN ? 880 : 200, 200); }
}
static void play(int c) {
    if (over || turn != HUMAN || c < 0 || c >= COLS) return;
    int r = drop_row(c); if (r < 0) return;
    g[r][c] = HUMAN; A->beep(500, 20); check_end();
    if (!over) { turn = CPU; pending = 6; }                /* the computer moves a few frames later */
}
static void cpu_move(void) {
    static const int order[COLS] = { 3, 2, 4, 1, 5, 0, 6 };
    int bc = -1, bv = -2000000;
    for (int i = 0; i < COLS; i++) {
        int c = order[i], r = drop_row(c);
        if (r < 0) continue;
        g[r][c] = CPU;
        int v = search(DEPTH - 1, -1000000, 1000000, HUMAN);
        g[r][c] = 0;
        if (v > bv) { bv = v; bc = c; }
    }
    if (bc >= 0) { g[drop_row(bc)][bc] = CPU; A->beep(400, 20); }
    check_end(); turn = HUMAN;
}
static void reset(void) { for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) g[r][c] = 0; turn = HUMAN; winner = 0; over = 0; pending = 0; }
static void disc(int x, int y, int r, uint32_t c) { if (A->version >= 7) A->circle_aa(x, y, r, c); else A->circle(x, y, r, c); }
static void draw(void) {
    int w = COLS * CELL;
    A->rect(0, 0, w, TOP + ROWS * CELL + 4, RGB(24, 28, 44));
    char b[64]; lu_fmt(b, sizeof b, "You %d  -  Computer %d", wins_h, wins_c); A->text(8, 8, b, RGB(220, 224, 240));
    A->text(8, 22, over ? (winner == HUMAN ? "You win! N = new game" : winner == CPU ? "Computer wins. N = new game" : "Draw. N = new game") : turn == HUMAN ? "Your move (red)" : "Thinking...", RGB(255, 225, 120));
    A->rect(0, TOP, w, ROWS * CELL, RGB(30, 80, 190));
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) {
        uint32_t col = g[r][c] == HUMAN ? RGB(230, 60, 60) : g[r][c] == CPU ? RGB(245, 215, 60) : RGB(14, 18, 34);
        disc(c * CELL + CELL / 2, TOP + r * CELL + CELL / 2, CELL / 2 - 4, col);
    }
    if (winner) for (int i = 0; i < 4; i++) {
        int x = wl[i][1] * CELL + CELL / 2, y = TOP + wl[i][0] * CELL + CELL / 2;
        if (A->version >= 7) A->ring_aa(x, y, CELL / 2 - 4, 3, RGB(255, 255, 255)); else A->circle(x, y, 5, RGB(255, 255, 255));
    }
    if (!over && turn == HUMAN) disc(sel * CELL + CELL / 2, TOP - 8, 6, RGB(230, 60, 60));
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: reset(); break;
    case EV_TICK: if (pending && --pending == 0) cpu_move(); break;
    case EV_KEY:
        if (ev->key >= '1' && ev->key <= '7') play(ev->key - '1');
        else if (ev->key == LK_LEFT && sel > 0) sel--;
        else if (ev->key == LK_RIGHT && sel < COLS - 1) sel++;
        else if (ev->key == '\n' || ev->key == ' ') play(sel);
        else if (ev->key == 'n' || ev->key == 'N') reset();
        break;
    case EV_CLICK: if (ev->y >= TOP - 16) { sel = ev->x / CELL; if (sel >= COLS) sel = COLS - 1; play(sel); } break;
    case EV_DRAW: draw(); break;
    }
    return 0;
}
