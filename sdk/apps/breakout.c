/* breakout.c - Breakout. Left/Right (or A/D) move the paddle, or click/drag the mouse. Space launches the ball, N restarts.
 * 3 lives, the ball gets faster every level. Best score is kept in BREAKOUT.SCR. */
#include "../leact_util.h"

#define W 320
#define H 300
#define COLS 10
#define ROWS 6
#define BW 30
#define BH 12
#define TOPY 40
#define PADY 274
#define PH 8
#define BALL 6

enum { READY, PLAY, OVER };
static const struct leact_api *A;
static uint8_t brick[ROWS][COLS];
static int px, pw = 56, bx, by, vx, vy, score, best, lives, level, state, left;
static const uint32_t rowc[ROWS] = { 0xE04040, 0xE08A30, 0xE0D040, 0x50C050, 0x40A0E0, 0x9060E0 };

static void load_best(void) {
    char b[12] = { 0 }; int n = A->file_read("BREAKOUT.SCR", b, 11), v = 0;
    for (int i = 0; i < n && b[i] >= '0' && b[i] <= '9'; i++) v = v * 10 + b[i] - '0';
    best = v;
}
static void save_best(void) { char b[12]; lu_fmt(b, sizeof b, "%d", best); A->file_write("BREAKOUT.SCR", b, lu_strlen(b)); }
static void fill_bricks(void) {
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) brick[r][c] = 1;
    left = ROWS * COLS;
}
static void to_paddle(void) { bx = (px + pw / 2 - BALL / 2) * 256; by = (PADY - BALL) * 256; vx = vy = 0; state = READY; }
static void restart(void) { score = 0; lives = 3; level = 1; px = (W - pw) / 2; fill_bricks(); to_paddle(); }
static int hit(int x, int y) {
    if (x < 0 || y < TOPY) return 0;
    int c = x / BW, r = (y - TOPY) / BH;
    if (c >= COLS || r >= ROWS || !brick[r][c]) return 0;
    brick[r][c] = 0; left--; score += 10 * (ROWS - r); A->beep(500 + 80 * (ROWS - r), 15);
    return 1;
}
static int hit_box(int x, int y) { return hit(x, y) | hit(x + BALL - 1, y) | hit(x, y + BALL - 1) | hit(x + BALL - 1, y + BALL - 1); }
static void launch(void) {
    if (state != READY) return;
    int sp = 3 * 256 + level * 40; if (sp > 6 * 256) sp = 6 * 256;
    vx = ((A->rand() & 1) ? 1 : -1) * sp / 2; vy = -sp * 9 / 10; state = PLAY;
}
static void lose_ball(void) {
    A->beep(150, 150);
    if (--lives <= 0) { state = OVER; if (score > best) { best = score; save_best(); } }
    else to_paddle();
}
static void step(void) {
    if (A->key_held(0x80 | 0x4B) || A->key_held(0x1E)) px -= 6;
    if (A->key_held(0x80 | 0x4D) || A->key_held(0x20)) px += 6;
    if (px < 0) px = 0;
    if (px > W - pw) px = W - pw;
    if (state == READY) { bx = (px + pw / 2 - BALL / 2) * 256; return; }
    if (state != PLAY) return;
    int nx = bx + vx;
    if (nx < 0) { nx = 0; vx = -vx; A->beep(300, 8); }
    if (nx > (W - BALL) * 256) { nx = (W - BALL) * 256; vx = -vx; A->beep(300, 8); }
    if (hit_box(nx / 256, by / 256)) vx = -vx; else bx = nx;
    int ny = by + vy;
    if (ny < 0) { ny = 0; vy = -vy; A->beep(300, 8); }
    if (hit_box(bx / 256, ny / 256)) vy = -vy; else by = ny;
    int y = by / 256, x = bx / 256;
    if (vy > 0 && y + BALL >= PADY && y + BALL <= PADY + PH + 4 && x + BALL > px && x < px + pw) {
        int off = (x + BALL / 2) - (px + pw / 2);                 /* -pw/2 .. pw/2 */
        int sp = (vx < 0 ? -vx : vx) + (vy < 0 ? -vy : vy);
        vx = off * sp / (pw * 2 / 3 + 1); if (vx > sp * 3 / 4) vx = sp * 3 / 4; if (vx < -sp * 3 / 4) vx = -sp * 3 / 4;
        vy = -(sp - (vx < 0 ? -vx : vx)); if (vy > -256) vy = -256;
        by = (PADY - BALL) * 256; A->beep(440, 12);
    }
    if (y > H) lose_ball();
    if (left == 0) {
        level++; if (score > best) { best = score; save_best(); }
        fill_bricks(); to_paddle(); A->beep(880, 120);
    }
}
static void draw(void) {
    A->rect(0, 0, W, H, RGB(14, 16, 30));
    char b[48]; lu_fmt(b, sizeof b, "Score %d  Best %d", score, best); A->text(6, 6, b, RGB(230, 230, 240));
    lu_fmt(b, sizeof b, "Level %d  Lives %d", level, lives); A->text(6, 20, b, RGB(150, 160, 190));
    for (int r = 0; r < ROWS; r++) for (int c = 0; c < COLS; c++) if (brick[r][c]) {
        if (A->version >= 7) A->rrect(c * BW + 1, TOPY + r * BH + 1, BW - 2, BH - 2, 3, 0, rowc[r]);
        else A->rect(c * BW + 1, TOPY + r * BH + 1, BW - 2, BH - 2, rowc[r]);
    }
    if (A->version >= 7) A->rrect(px, PADY, pw, PH, 4, 0, RGB(230, 232, 240)); else A->rect(px, PADY, pw, PH, RGB(230, 232, 240));
    if (A->version >= 7) A->circle_aa(bx / 256 + BALL / 2, by / 256 + BALL / 2, BALL / 2, RGB(255, 255, 255));
    else A->circle(bx / 256 + BALL / 2, by / 256 + BALL / 2, BALL / 2, RGB(255, 255, 255));
    if (state == READY) A->text(70, 230, "Space or click: launch", RGB(255, 230, 120));
    if (state == OVER) {
        A->rect(50, 120, 220, 56, RGB(0, 0, 0)); A->frame(50, 120, 220, 56, RGB(255, 255, 255));
        A->text(118, 134, "GAME OVER", RGB(255, 90, 90)); A->text(78, 154, "Press N for a new game", RGB(255, 255, 255));
    }
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: load_best(); restart(); break;
    case EV_TICK: step(); break;
    case EV_KEY: if (ev->key == ' ') launch(); else if (ev->key == 'n' || ev->key == 'N') restart(); break;
    case EV_CLICK: px = ev->x - pw / 2; if (state == READY) launch(); break;
    case EV_MOVE: px = ev->x - pw / 2; break;
    case EV_DRAW: draw(); break;
    }
    return 0;
}
