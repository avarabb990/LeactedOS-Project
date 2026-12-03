#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32;
#include "../webdom.h"
#include "../webcss.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("  FAIL: %s (line %d)\n", #c, __LINE__); fails++; } } while (0)
static int byid(const char *id) { for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && w_at_eq(n, "id", id)) return n; return -1; }
int main(void) {
    const char *h = "<style>#a{color:red} .x .y{color:#00f;margin:4px 8px} div>p:first-child{font-weight:bold} p.z{background:linear-gradient(to right,#000,#fff)}"
      "ul li:nth-child(2n+1){color:green} @media (max-width:300px){#a{color:blue}} #b{display:flex;justify-content:space-between;gap:10px;flex:1 1 0}"
      " a:hover{color:#0f0}</style><div id=a class='x'><p id=p1 class='y z' style='padding:2px 3px 4px'>t</p><p id=p2>u</p></div>"
      "<div id=b style='border:2px solid red;width:50%'><ul><li id=l1>1<li id=l2>2<li id=l3>3</ul></div><a id=ln href=#>x</a>";
    w_vw = 640;
    w_parse(h, (int)strlen(h));
    w_load_ua();
    for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && wn[n].tag == T_style && wn[n].fc >= 0) w_css_add(wp + wn[wn[n].fc].no, wn[wn[n].fc].nl);
    w_cascade_all();
    struct wst *a = &wn[byid("a")].s, *p1 = &wn[byid("p1")].s, *p2 = &wn[byid("p2")].s, *b = &wn[byid("b")].s;
    CHECK(a->color == 0xFFFF0000u);
    CHECK(p1->color == 0xFF0000FFu && p1->m[0] == 4 && p1->m[1] == 8 && p1->p[0] == 2 && p1->p[2] == 4 && p1->p[1] == 3);
    CHECK(p1->bold && !p2->bold);
    CHECK(p1->gdir == 2 && p1->bg == 0xFF000000u && p1->bg2 == 0xFFFFFFFFu);
    CHECK(p2->m[0] == 16 && a->disp == D_BLOCK);
    CHECK(b->inner == 1 && b->just == 3 && b->rgap == 10 && b->grow == 1000 && b->basis == 0 && b->bw[0] == 2 && b->bc[0] == 0xFFFF0000u);
    CHECK(b->width == WPCT + 500);
    CHECK(wn[byid("l1")].s.color == 0xFF008000u && wn[byid("l2")].s.color == 0xFF000000u && wn[byid("l3")].s.color == 0xFF008000u);
    CHECK(wn[byid("ln")].s.color == 0xFF0000EEu && wn[byid("ln")].s.ul);
    w_hov = byid("ln"); w_cascade_all(); CHECK(wn[byid("ln")].s.color == 0xFF00FF00u);
    w_vw = 280; w_hov = -1; w_css_reset(); w_load_ua(); for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && wn[n].tag == T_style && wn[n].fc >= 0) w_css_add(wp + wn[wn[n].fc].no, wn[wn[n].fc].nl);
    w_cascade_all(); CHECK(wn[byid("a")].s.color == 0xFF0000FFu);
    printf(fails ? "FAILED\n" : "ok\n");
    return fails != 0;
}
