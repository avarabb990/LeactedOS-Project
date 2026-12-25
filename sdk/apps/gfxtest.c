/* gfxtest.c - Display Test: colour bars, gradients, dead-pixel colours, text sizes and a gallery of the smooth shapes.
 * Space / Right = next page, Left = previous page (or click the right / left half). */
#include "../leact_util.h"

#define PAGES 8
static const struct leact_api *A;
static int page, sw, sh;

static uint32_t mixc(uint32_t a, uint32_t b, int t, int m) {
    int r = ((a >> 16) & 255) + ((int)((b >> 16) & 255) - (int)((a >> 16) & 255)) * t / m;
    int g = ((a >> 8) & 255) + ((int)((b >> 8) & 255) - (int)((a >> 8) & 255)) * t / m;
    int bl = (a & 255) + ((int)(b & 255) - (int)(a & 255)) * t / m;
    return RGB(r, g, bl);
}
static void title(const char *t, int w) { char b[64]; lu_fmt(b, sizeof b, "%d/%d  %s", page + 1, PAGES, t); A->rect(0, 0, w, 16, RGB(0, 0, 0)); A->text(4, 4, b, RGB(255, 255, 255)); }
static void draw(const struct leact_event *ev) {
    int w = ev->w, h = ev->h;
    switch (page) {
    case 0: {                                           /* colour bars */
        static const uint32_t bars[8] = { 0xFFFFFF, 0xFFFF00, 0x00FFFF, 0x00FF00, 0xFF00FF, 0xFF0000, 0x0000FF, 0x000000 };
        for (int i = 0; i < 8; i++) A->rect(i * w / 8, 0, (i + 1) * w / 8 - i * w / 8, h, bars[i]);
        title("Colour bars", w); break; }
    case 1:                                             /* gradients */
        for (int y = 0; y < h; y++) {
            int band = y * 4 / h; uint32_t c1 = band == 0 ? 0xFF0000 : band == 1 ? 0x00FF00 : band == 2 ? 0x0000FF : 0xFFFFFF;
            for (int x = 0; x < w; x += 2) A->rect(x, y, 2, 1, mixc(0x000000, c1, x, w));
        }
        title("Gradients: should be smooth", w); break;
    case 2: A->rect(0, 0, w, h, 0xFF0000); title("Solid red", w); break;
    case 3: A->rect(0, 0, w, h, 0x00FF00); title("Solid green", w); break;
    case 4: A->rect(0, 0, w, h, 0x0000FF); title("Solid blue", w); break;
    case 5: A->rect(0, 0, w, h, 0xFFFFFF); title("Solid white (look for dead pixels)", w); break;
    case 6:                                             /* text sizes and a pixel grid */
        A->rect(0, 0, w, h, 0xF0F0F0);
        for (int s = 1; s <= 4; s++) A->text_scaled(10, 24 + (s - 1) * s * 5 + (s > 1 ? (s - 1) * 14 : 0), "The quick brown fox 0123", 0x202020, s);
        for (int y = 150; y < h - 4; y += 2) for (int x = 10; x < w - 10; x += 2) A->pixel(x, y, ((x + y) & 2) ? 0x000000 : 0xFFFFFF);
        title("Text sizes and a checkerboard", w); break;
    default: {                                          /* smooth shapes */
        A->rect(0, 0, w, h, 0xEAEAEE);
        if (A->version < 7) { A->text(10, 40, "Smooth shapes need LeactedOS v31.1 (API 7).", 0x202020); title("Smooth shapes", w); break; }
        for (int i = 0; i < 9; i++) A->circle_aa(24 + i * 22, 44, 3 + i, 0x3060C0);
        for (int i = 0; i < 9; i++) A->circle(24 + i * 22, 92, 3 + i, 0x3060C0);
        A->text(250, 40, "smooth", 0x202020); A->text(250, 88, "old pixel circles", 0x202020);
        A->ring_aa(40, 150, 26, 1, 0x000000); A->ring_aa(100, 150, 26, 3, 0xC04030); A->circle_aa(160, 150, 26, 0x40A050);
        A->rrect(210, 124, 110, 52, 14, 0, 0x3060C0); A->rrect(330, 124, 110, 52, 14, 2, 0x3060C0);
        A->line_aa(10, 200, 220, 270, 0x000000); A->line_aa(10, 270, 220, 200, 0xC04030);
        A->line(240, 200, 450, 270, 0x000000);
        title("Smooth shapes (API 7)", w); break; }
    }
    (void)sw; (void)sh;
}
LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_KEY: if (ev->key == ' ' || ev->key == LK_RIGHT) page = (page + 1) % PAGES; else if (ev->key == LK_LEFT) page = (page + PAGES - 1) % PAGES; break;
    case EV_CLICK: if (ev->x > ev->w / 2) page = (page + 1) % PAGES; else page = (page + PAGES - 1) % PAGES; break;
    case EV_DRAW: draw(ev); break;
    }
    return 0;
}
