/* cc_app.c - the LeactedOS app wrapper for ClassiCube: one game frame per EV_TICK, the picture is shown in EV_DRAW. */
#include "leact.h"

extern int  Leacted_Setup(const struct leact_api* api);
extern int  Leacted_Frame(void);
extern const unsigned int* Leacted_Picture(int* w, int* h);
extern void Leacted_Pointer(int x, int y, int click);
extern void Leacted_KeyChar(int ch);
extern int  Leacted_WantCapture(void);
extern void Leacted_SetCaptured(int on);

static const struct leact_api* A;
static int started, captured;

LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT:
        A->set_title("ClassiCube");
        break;
    case EV_TICK:
        if (!started) { started = 1; Leacted_Setup(A); }
        if (Leacted_Frame()) { A->mouse_capture(0); A->close(); break; }
        { int want = Leacted_WantCapture();
          if (want != captured) { captured = want; A->mouse_capture(want); Leacted_SetCaptured(want); } }
        break;
    case EV_CLICK: Leacted_Pointer(ev->x, ev->y, 1); break;
    case EV_MOVE:  Leacted_Pointer(ev->x, ev->y, 0); break;
    case EV_KEY:
        if (ev->key == LK_ESC && captured) { A->mouse_capture(0); captured = 0; Leacted_SetCaptured(0); }
        Leacted_KeyChar(ev->key);
        break;
    case EV_CLOSE: A->mouse_capture(0); break;
    case EV_DRAW: {
        int w, h; const unsigned int* p = Leacted_Picture(&w, &h);
        if (p) A->blit_scaled(0, 0, 640, 400, p, w, h);
        else A->rect(0, 0, 640, 400, 0x202020);
        break;
    }
    }
    return 0;
}
