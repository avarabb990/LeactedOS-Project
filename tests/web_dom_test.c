#include <stdio.h>
#include <string.h>
#include <stdint.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef int32_t i32;
#include "../webdom.h"
static int fails;
#define CHECK(c) do { if (!(c)) { printf("  FAIL: %s (line %d)\n", #c, __LINE__); fails++; } } while (0)
static void dump(int n, int d) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty == 2) printf("%*s\"%.*s\"\n", d * 2, "", wn[c].nl, wp + wn[c].no);
        else { printf("%*s<%s>", d * 2, "", w_tagname[wn[c].tag]); for (int a = wn[c].at; a >= 0; a = wat_[a].next) printf(" %s=%s", wp + wat_[a].noff, wp + wat_[a].voff); printf("\n"); dump(c, d + 1); }
    }
}
int main(void) {
    const char *h = "<!doctype html><title>T &amp; U</title><style>p{color:red}</style><p>Hello <b>world</b>&nbsp;&copy;<p>Two<ul><li>a<li>b</ul><input type=text value='x y' disabled><br/><table><tr><td>1<td>2<tr><td>3</table><script>var a=1<2;</script>";
    w_parse(h, (int)strlen(h));
    dump(w_doc, 0);
    CHECK(w_body >= 0);
    CHECK(w_color("#f80", 4, &(u32){0}) && w_color("rgba(1,2,3,0.5)", 15, &(u32){0}));
    u32 c; w_color("hsl(120,100%,50%)", 17, &c); printf("hsl %08x\n", c);
    printf(fails ? "FAILED\n" : "ok\n");
    return fails != 0;
}
