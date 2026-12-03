#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32;
#include "../webdom.h"
#include "../webcss.h"
#include "../weblay.h"
int main(void) {
    const char *h = "<style>.c{width:200px;padding:10px;border:2px solid red;margin:20px auto}.f{display:flex;gap:10px}.f div{flex:1;background:#ccc}</style>"
      "<h1>Title</h1><p>Hello world this is a paragraph of text that should wrap around nicely.</p><div class=c>box</div>"
      "<div class=f><div>one</div><div>two two</div><div style='flex:2'>three</div></div><button>OK</button> <input value=abc>";
    w_parse(h, (int)strlen(h)); w_load_ua();
    for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && wn[n].tag == T_style && wn[n].fc >= 0) w_css_add(wp + wn[wn[n].fc].no, wn[wn[n].fc].nl);
    w_cascade_all(); w_wrap_flex_text();
    w_layout_doc(400, 300);
    for (int n = 0; n < wnn; n++) if (wn[n].ty == 1 && wn[n].s.disp != D_NONE) printf("%-8s x=%d y=%d w=%d h=%d\n", w_tagname[wn[n].tag], wn[n].x, wn[n].y, wn[n].w, wn[n].h);
    printf("frags=%d doc_h=%d\n", wfn, w_doc_h);
    return 0;
}
