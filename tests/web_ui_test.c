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
#include "../webui.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("  FAIL: %s (line %d)\n", #c, __LINE__); fails++; } } while (0)
static void load(const char *html) {
    w_parse(html, (int)strlen(html)); w_load_ua(); w_init_state();
    for (int i = 0; i < wnn; i++) if (wn[i].ty == 1 && wn[i].tag == T_style && wn[i].fc >= 0) w_css_add(wp + wn[wn[i].fc].no, wn[wn[i].fc].nl);
    w_cascade_all(); w_wrap_flex_text(); w_layout_doc(400, 300);
}
static int byid(const char *id) { for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && w_at_eq(n, "id", id)) return n; return -1; }
static void click(int n) { int x, y; if (w_anchor(n, &x, &y)) w_click_at(x, y); else printf("no anchor %d\n", n); }
int main(void) { setbuf(stdout, NULL);
    load("<form action='/s' method=get><input id=t name=q value='hi'><input id=c type=checkbox name=c checked><input id=r1 type=radio name=r value=a><input id=r2 type=radio name=r value=b checked>"
         "<select id=s name=s><option value=x>X<option value=y selected>Y</select><textarea id=ta name=ta>zz</textarea><input id=go type=submit name=go value=Go></form><a id=l href='/next'>link</a><label id=lb for=c>lab</label>");
    int t = byid("t"), c = byid("c"), r1 = byid("r1"), r2 = byid("r2"), s = byid("s"), go = byid("go"), l = byid("l");
    CHECK(wn[c].fl & WF_CHECKED);
    click(t); CHECK(w_foc == t);
    CHECK(w_key('a') == 1 && w_key('b') == 1); int vl; const char *v = w_get_value(t, &vl); CHECK(vl == 4 && !memcmp(v, "hiab", 4));
    w_key('\b'); v = w_get_value(t, &vl); CHECK(vl == 3);
    click(c); CHECK(!(wn[c].fl & WF_CHECKED));
    click(r1); CHECK((wn[r1].fl & WF_CHECKED) && !(wn[r2].fl & WF_CHECKED));
    click(wn[byid("lb")].fc >= 0 ? byid("lb") : byid("lb")); CHECK(wn[c].fl & WF_CHECKED);
    char out[200], q[400]; int post = 0;
    click(l); CHECK(w_activate(out, 200, q, 400, &post) == WA_NAV && !strcmp(out, "/next"));
    click(go); CHECK(w_activate(out, 200, q, 400, &post) == WA_SUBMIT);
    printf("action=%s q=%s\n", out, q);
    CHECK(!strcmp(out, "/s") && strstr(q, "q=hia") && strstr(q, "c=on") && strstr(q, "r=a") && strstr(q, "s=y") && strstr(q, "ta=zz") && strstr(q, "go=Go"));
    click(s); CHECK(w_activate(out, 200, q, 400, &post) == WA_POPUP && w_popup == s);
    int px, py, pw, ph; w_popup_rect(&px, &py, &pw, &ph); w_click_at(px + 5, py + 4); CHECK(w_popup < 0 && w_sel_cur(s) == 0);
    v = w_get_value(s, &vl); CHECK(vl == 1 && v[0] == 'x');
    { int ax, ay; w_anchor(l, &ax, &ay); CHECK(w_hit(ax, ay) == l); CHECK(w_mouse_move(ax, ay) == 1); }
    printf(fails ? "FAILED\n" : "ok\n");
    return fails != 0;
}
