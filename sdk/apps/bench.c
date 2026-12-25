/* bench.c - Benchmark: frame rate, integer speed, memory speed and drawing speed of this machine (or emulator).
 * Click Run (or press R). Each test takes one second; the numbers are only for comparing runs with each other. */
#include "../leact_util.h"

#define BUF 8192
enum { IDLE, T_CPU, T_MEM, T_DRAW, DONE };
static const struct leact_api *A;
static uint32_t buf[BUF];
static int state, fps;
static uint32_t t0, acc, cpu_score, mem_score, draw_score, rects, last_fps_t, fcount;

static void begin(int s) { state = s; t0 = A->ticks(); acc = 0; }
static void work(void) {
    uint32_t now = A->ticks();
    if (state == T_CPU) {                       /* integer loop: multiply, xor, shifts */
        uint32_t x = 12345;
        for (int i = 0; i < 40000; i++) { x = x * 1664525u + 1013904223u; x ^= x >> 13; acc++; }
        if (x == 7) acc++;
        if (now - t0 >= 100) { cpu_score = acc * 100 / (now - t0) / 1000; begin(T_MEM); }
    } else if (state == T_MEM) {                /* fill and copy a 32 KB buffer */
        for (int r = 0; r < 8; r++) {
            for (int i = 0; i < BUF; i++) buf[i] = (uint32_t)i * 2654435761u;
            uint32_t s = 0; for (int i = 0; i < BUF; i++) s += buf[i]; if (s == 7) acc++;
            acc += BUF * 8 / 1024;                 /* KB handled per round: fill 32 + read 32 ~ 64 KB, counted as 64 */
        }
        if (now - t0 >= 100) { mem_score = acc * 100 / (now - t0) / 1024; begin(T_DRAW); rects = 0; }
    } else if (state == T_DRAW) {               /* the draw test happens in EV_DRAW: count how many frames get drawn */
        if (now - t0 >= 100) { draw_score = rects * 100 / (now - t0); state = DONE; }
    }
}
static void bar(int y, const char *name, uint32_t v, uint32_t unit_max, uint32_t col, const char *unit) {
    char b[64]; lu_fmt(b, sizeof b, "%s", name); A->text(8, y, b, A->c_text);
    A->rect(110, y - 2, 200, 12, RGB(255, 255, 255)); A->frame(110, y - 2, 200, 12, A->c_dark);
    uint32_t w = unit_max ? v * 198 / unit_max : 0; if (w > 198) w = 198;
    A->rect(111, y - 1, (int)w, 10, col);
    lu_fmt(b, sizeof b, "%u %s", v, unit); A->text(318, y, b, A->c_text);
}
static void draw(const struct leact_event *ev) {
    (void)ev;
    A->rect(0, 0, 420, 250, A->c_face);
    char b[64];
    lu_fmt(b, sizeof b, "Frame rate: %d frames per second", fps); A->text(8, 10, b, A->c_text);
    A->text(8, 26, state == IDLE ? "Click Run to start the tests." : state == DONE ? "Done. Click Run to repeat." : "Testing... please wait", A->c_dark);
    bar(56, "Integer", cpu_score, 400, RGB(70, 130, 220), "M ops/s");
    bar(80, "Memory", mem_score, 400, RGB(80, 180, 90), "MB/s");
    bar(104, "Drawing", draw_score, 4000, RGB(220, 140, 50), "rects/s");
    A->button(8, 150, 80, 24, state == IDLE || state == DONE ? "Run" : "...", 0);
    if (state == T_DRAW) {                       /* the drawing test: as many rects as we can in this one frame */
        for (int i = 0; i < 60; i++) A->rect((i * 7) % 380, 190 + (i * 3) % 50, 30, 8, RGB(i * 4, 255 - i * 4, 128));
        rects += 60;
    }
    A->text(100, 156, "Only compare runs on the same setup.", A->c_dark);
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT: last_fps_t = A->ticks(); break;
    case EV_TICK: {
        fcount++;
        uint32_t now = A->ticks();
        if (now - last_fps_t >= 100) { fps = (int)(fcount * 100 / (now - last_fps_t)); fcount = 0; last_fps_t = now; }
        if (state >= T_CPU && state < DONE) work();
        break; }
    case EV_KEY: if ((ev->key == 'r' || ev->key == 'R') && (state == IDLE || state == DONE)) begin(T_CPU); break;
    case EV_CLICK: if (ev->x >= 8 && ev->x < 88 && ev->y >= 150 && ev->y < 174 && (state == IDLE || state == DONE)) begin(T_CPU); break;
    case EV_DRAW: draw(ev); break;
    }
    return 0;
}
