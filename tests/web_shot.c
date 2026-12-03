#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32;
#define W 640
#define H 480
static u32 back[W * H];
static int clx0 = 0, cly0 = 0, clx1 = W, cly1 = H;
#include "../font.h"
#include "../webdom.h"
#include "../webcss.h"
#include "../weblay.h"
#include "../webpaint.h"
static void load(const char *html, int n, int vw, int vh) {
    w_vw = vw; w_vh = vh;
    w_parse(html, n); w_load_ua();
    for (int i = 0; i < wnn; i++) if (wn[i].ty == 1 && wn[i].tag == T_style && wn[i].fc >= 0) w_css_add(wp + wn[wn[i].fc].no, wn[wn[i].fc].nl);
    w_cascade_all(); w_wrap_flex_text();
    w_layout_doc(vw, vh);
}
int main(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); static char buf[400000]; int n = (int)fread(buf, 1, sizeof buf, f); fclose(f);
    int vw = argc > 3 ? atoi(argv[3]) : 600;
    load(buf, n, vw - 14, 400);
    for (int i = 0; i < W * H; i++) back[i] = 0x808080;
    w_paint(20, 20, vw, 420, argc > 4 ? atoi(argv[4]) : 0);
    FILE *o = fopen(argv[2], "wb"); fprintf(o, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) { u8 p[3] = { back[i] >> 16, back[i] >> 8, back[i] }; fwrite(p, 1, 3, o); }
    fclose(o);
    fprintf(stderr, "doc_h=%d nodes=%d frags=%d\n", w_doc_h, wnn, wfn);
    return 0;
}
