/* DOOM for LeactedOS: platform layer for doomgeneric (https://github.com/ozkl/doomgeneric).
 * Window 512x384 on a 640x480 screen, up to 1024x768 on bigger ones (320x200 stretched to 4:3). Needs the game data (DOOM1.WAD, DOOM.WAD,
 * DOOM2.WAD, FREEDOOM1.WAD ...) on a FAT drive or in the LeactedFS root. */
#include <stdint.h>
#include <string.h>
#include "../leact.h"
#include "src/doomgeneric.h"
#include "src/doomkeys.h"
#include "src/d_event.h"

extern const struct leact_api *lc_api;
extern void *lc_jb[5];
extern int lc_exit_code;
extern char lc_errmsg[200];

int drone;                    /* referenced by doomgeneric's network code */
int net_client_connected;

static int running, failed, started;
static char status[120];

/* ---- keyboard: poll the key state every tick and turn changes into press/release events ---- */
struct kmap { uint8_t sc; uint8_t doom; };
static const struct kmap keymap[] = {
    { 0x80 | 0x48, KEY_UPARROW }, { 0x80 | 0x50, KEY_DOWNARROW }, { 0x80 | 0x4B, KEY_LEFTARROW }, { 0x80 | 0x4D, KEY_RIGHTARROW },
    { 0x1D, KEY_RCTRL }, { 0x80 | 0x1D, KEY_RCTRL }, { 0x2A, KEY_RSHIFT }, { 0x36, KEY_RSHIFT }, { 0x38, KEY_RALT }, { 0x80 | 0x38, KEY_RALT },
    { 0x01, KEY_ESCAPE }, { 0x1C, KEY_ENTER }, { 0x80 | 0x1C, KEY_ENTER }, { 0x0F, KEY_TAB }, { 0x0E, KEY_BACKSPACE }, { 0x39, ' ' },
    { 0x3B, KEY_F1 }, { 0x3C, KEY_F2 }, { 0x3D, KEY_F3 }, { 0x3E, KEY_F4 }, { 0x3F, KEY_F5 }, { 0x40, KEY_F6 },
    { 0x41, KEY_F7 }, { 0x42, KEY_F8 }, { 0x43, KEY_F9 }, { 0x44, KEY_F10 }, { 0x57, KEY_F11 }, { 0x58, KEY_F12 },
    { 0x0C, KEY_MINUS }, { 0x0D, KEY_EQUALS }, { 0x33, ',' }, { 0x34, '.' }, { 0x35, '/' }, { 0x27, ';' }, { 0x28, '\'' },
    { 0x80 | 0x47, KEY_HOME }, { 0x80 | 0x4F, KEY_END }, { 0x80 | 0x49, KEY_PGUP }, { 0x80 | 0x51, KEY_PGDN }, { 0x80 | 0x53, KEY_DEL },
};
#define NKEYS ((int)(sizeof keymap / sizeof keymap[0]))
static uint8_t was[NKEYS + 36 + 10];
static const char row_q[] = "qwertyuiop", row_a[] = "asdfghjkl", row_z[] = "zxcvbnm";
static struct { uint8_t pressed, key; } kq[64]; static int kq_h, kq_t;
static void kpush(int pressed, int key) { int n = (kq_t + 1) & 63; if (n != kq_h) { kq[kq_t].pressed = (uint8_t)pressed; kq[kq_t].key = (uint8_t)key; kq_t = n; } }
static void poll_keys(void) {
    int n = 0;
    for (int i = 0; i < NKEYS; i++, n++) { int d = lc_api->key_held(keymap[i].sc); if (d != was[n]) { was[n] = (uint8_t)d; kpush(d, keymap[i].doom); } }
    for (int i = 0; i < 10; i++, n++) { int d = lc_api->key_held(0x02 + i); if (d != was[n]) { was[n] = (uint8_t)d; kpush(d, i == 9 ? '0' : '1' + i); } }   /* 1..9 0 */
    for (int i = 0; row_q[i]; i++, n++) { int d = lc_api->key_held(0x10 + i); if (d != was[n]) { was[n] = (uint8_t)d; kpush(d, row_q[i]); } }
    for (int i = 0; row_a[i]; i++, n++) { int d = lc_api->key_held(0x1E + i); if (d != was[n]) { was[n] = (uint8_t)d; kpush(d, row_a[i]); } }
    for (int i = 0; row_z[i]; i++, n++) { int d = lc_api->key_held(0x2C + i); if (d != was[n]) { was[n] = (uint8_t)d; kpush(d, row_z[i]); } }
}

void DG_Init(void) {}
void DG_DrawFrame(void) {}
void DG_SleepMs(uint32_t ms) {                /* the game waits for the next tic: spin on the 100 Hz timer */
    uint32_t t0 = lc_api->ticks(), want = (ms + 9) / 10;
    while ((uint32_t)(lc_api->ticks() - t0) < want) __asm__ volatile("pause");
}
uint32_t DG_GetTicksMs(void) { return lc_api->ticks() * 10u; }
int DG_GetKey(int *pressed, unsigned char *key) {
    if (kq_h == kq_t) return 0;
    *pressed = kq[kq_h].pressed; *key = kq[kq_h].key; kq_h = (kq_h + 1) & 63;
    return 1;
}
void DG_SetWindowTitle(const char *title) { (void)title; }

/* ---- mouse (API 3, LeactedOS v26 "Mousey"): click the window to capture it; the left button fires, the right button is "use",
 * moving left/right turns. Up/down is ignored (DOOM would walk forward and back with it). Ctrl+Alt gives the mouse back. ---- */
static int mcap, mleft, mright, hint_ticks;
static int have_mouse(void) { return lc_api->version >= 3 && lc_api->size >= sizeof(struct leact_api); }
static void poll_mouse(void) {
    if (!have_mouse()) return;
    int dx = 0, dy = 0;
    lc_api->mouse_rel(&dx, &dy);
    int b = lc_api->mouse_buttons();
    if (!mcap) return;
    if (dx > 1000) dx = 1000;
    if (dx < -1000) dx = -1000;
    int left = b & 1, right = (b & 2) != 0;
    if (dx || left != mleft) {
        event_t e; e.type = ev_mouse; e.data1 = left; e.data2 = dx * 2; e.data3 = 0; e.data4 = 0;
        D_PostEvent(&e);
        mleft = left;
    }
    if (right != mright) { mright = right; kpush(right, ' '); }
}

static const char *const wads[] = { "doom.wad", "doom1.wad", "doom2.wad", "plutonia.wad", "tnt.wad", "freedoom1.wad", "freedoom2.wad", "freedm.wad", "chex.wad", 0 };
static char *argv_[6]; static char wadname[24];

static void stop(const char *why) {
    failed = 1; running = 0;
    if (why) { strncpy(status, why, sizeof status - 1); status[sizeof status - 1] = 0; }
}
static void call_game(int init) {
    if (__builtin_setjmp(lc_jb)) {                    /* the game called exit() or I_Error() */
        const char *m = lc_errmsg[0] ? lc_errmsg : "DOOM stopped";
        stop(m);
        return;
    }
    if (init) doomgeneric_Create(5, argv_);
    else doomgeneric_Tick();
}

static void draw_text_wrapped(int x, int y, const char *s, uint32_t c) {
    char line[64]; int n = 0;
    for (;; s++) {
        if (*s == '\n' || *s == 0 || n >= 58) { line[n] = 0; lc_api->text(x, y, line, c); y += 11; n = 0; if (*s == 0) break; if (*s == '\n') continue; }
        line[n++] = *s;
    }
}

LAPP_MAIN {
    lc_api = api;
    switch (ev->type) {
    case EV_INIT: {
        const char *found = 0;
        for (int i = 0; wads[i]; i++) { int h = api->bigfile_open(wads[i]); if (h >= 0) { api->bigfile_close(h); found = wads[i]; break; } }
        if (!found) { stop("No game data found.\nCopy DOOM1.WAD (or DOOM.WAD, DOOM2.WAD, FREEDOOM1.WAD)\nonto a FAT drive, then start DOOM again."); return 0; }
        strncpy(wadname, found, sizeof wadname - 1);
        { int sw = 640, sh = 480; api->screen_size(&sw, &sh);         /* the biggest 4:3 window that fits the screen */
          if (sw >= 1280 && sh >= 1024) api->set_size(1024, 768);
          else if (sw >= 1024 && sh >= 768) api->set_size(800, 600);
          else if (sw >= 800 && sh >= 600) api->set_size(640, 480); }
        argv_[0] = "doom"; argv_[1] = "-iwad"; argv_[2] = wadname; argv_[3] = "-nosound"; argv_[4] = "-nomusic"; argv_[5] = 0;
        lc_errmsg[0] = 0; running = 1;
        api->set_title("DOOM");
        call_game(1);
        started = 1;
        return 0; }
    case EV_TICK:
        if (running) { poll_keys(); poll_mouse(); call_game(0); if (hint_ticks < 400) hint_ticks++; }
        return 0;
    case EV_CLICK:
        if (running && have_mouse()) { api->mouse_capture(1); mcap = 1; }
        return 0;
    case EV_DRAW:
        if (running && DG_ScreenBuffer) {
            api->blit_scaled(0, 0, ev->w, ev->h, DG_ScreenBuffer, DOOMGENERIC_RESX, DOOMGENERIC_RESY);
            if (have_mouse() && !mcap && hint_ticks < 400) api->text(8, ev->h - 14, "Click the window for mouse look (Ctrl+Alt gives the mouse back)", 0xFFFF40);
        }
        else {
            api->rect(0, 0, ev->w, ev->h, 0x000000);
            api->text(16, 16, "DOOM", 0xFF3030);
            draw_text_wrapped(16, 40, failed ? status : "Starting...", 0xFFFFFF);
        }
        return 0;
    case EV_CLOSE: if (have_mouse()) api->mouse_capture(0); return 0;
    }
    return 0;
}
