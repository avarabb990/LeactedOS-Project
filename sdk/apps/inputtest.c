/* inputtest.c - Input Test: shows the keys you press (character code and scan code), which keys are held, the mouse buttons,
 * the wheel and where you click. Handy for checking a keyboard or mouse in the emulator. Esc does not close it; use the window button. */
#include "../leact_util.h"

#define TRAIL 48
static const struct leact_api *A;
static int last_key, nkeys, nclick, wheel, lastx, lasty, down;
static int tx[TRAIL], ty[TRAIL], tn;
static int hist[6], nh;

static void key_name(int k, char *o, int m) {
    if (k == '\n') lu_fmt(o, m, "Enter");
    else if (k == '\b') lu_fmt(o, m, "Backspace");
    else if (k == '\t') lu_fmt(o, m, "Tab");
    else if (k == ' ') lu_fmt(o, m, "Space");
    else if (k == LK_ESC) lu_fmt(o, m, "Esc");
    else if (k == LK_UP) lu_fmt(o, m, "Up"); else if (k == LK_DOWN) lu_fmt(o, m, "Down");
    else if (k == LK_LEFT) lu_fmt(o, m, "Left"); else if (k == LK_RIGHT) lu_fmt(o, m, "Right");
    else if (k == LK_DEL) lu_fmt(o, m, "Delete"); else if (k == LK_HOME) lu_fmt(o, m, "Home"); else if (k == LK_END) lu_fmt(o, m, "End");
    else if (k == LK_PGUP) lu_fmt(o, m, "PageUp"); else if (k == LK_PGDN) lu_fmt(o, m, "PageDown");
    else if (k > 32 && k < 127) lu_fmt(o, m, "'%c'", k);
    else lu_fmt(o, m, "?");
}
static void trail(int x, int y) { if (tn < TRAIL) { tx[tn] = x; ty[tn] = y; tn++; } else { for (int i = 1; i < TRAIL; i++) { tx[i - 1] = tx[i]; ty[i - 1] = ty[i]; } tx[TRAIL - 1] = x; ty[TRAIL - 1] = y; } }
static void draw(const struct leact_event *ev) {
    A->rect(0, 0, 400, 300, A->c_face);
    char b[96], n[24];
    A->text(8, 8, "Press keys, use the mouse and the wheel", A->c_text);
    key_name(last_key, n, sizeof n);
    lu_fmt(b, sizeof b, "Last key: %d  %s   (total %d)", last_key, n, nkeys); A->text(8, 28, b, A->c_text);
    A->text(8, 44, "History:", A->c_dark);
    for (int i = 0; i < nh && i < 6; i++) { key_name(hist[i], n, sizeof n); lu_fmt(b, sizeof b, "%s", n); A->text(72 + i * 52, 44, b, A->c_text); }
    A->text(8, 66, "Held (scan codes):", A->c_dark);
    int x = 8, shown = 0;
    for (int c = 1; c < 256 && shown < 14; c++) if (A->key_held(c)) { lu_fmt(b, sizeof b, "%02x", c); A->text(x, 80, b, RGB(0, 120, 0)); x += 26; shown++; }
    if (!shown) A->text(8, 80, "(none)", A->c_dark);
    int mb = A->mouse_buttons(); wheel += A->mouse_wheel();
    lu_fmt(b, sizeof b, "Buttons: %s %s %s  Wheel: %d  Clicks: %d", mb & 1 ? "LEFT" : "-", mb & 4 ? "MID" : "-", mb & 2 ? "RIGHT" : "-", wheel, nclick);
    A->text(8, 100, b, A->c_text);
    lu_fmt(b, sizeof b, "Last click: %d, %d   window %dx%d", lastx, lasty, ev->w, ev->h); A->text(8, 116, b, A->c_text);
    A->rect(8, 136, 384, 156, RGB(250, 250, 252)); A->frame(8, 136, 384, 156, A->c_dark);
    A->text(14, 142, "Click or drag here", RGB(150, 150, 160));
    for (int i = 0; i < tn; i++) { int r = 2 + i * 5 / TRAIL; if (A->version >= 7) A->circle_aa(tx[i], ty[i], r, RGB(60, 120, 220)); else A->circle(tx[i], ty[i], r, RGB(60, 120, 220)); }
    if (down) A->frame(lastx - 8, lasty - 8, 16, 16, RGB(220, 60, 60));
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_KEY: last_key = ev->key; nkeys++; for (int i = 5; i > 0; i--) hist[i] = hist[i - 1]; hist[0] = ev->key; if (nh < 6) nh++; break;
    case EV_CLICK: nclick++; lastx = ev->x; lasty = ev->y; down = 1; if (ev->y >= 136) trail(ev->x, ev->y); break;
    case EV_MOVE: lastx = ev->x; lasty = ev->y; if (ev->y >= 136) trail(ev->x, ev->y); break;
    case EV_RELEASE: down = 0; break;
    case EV_DRAW: draw(ev); break;
    }
    return 0;
}
