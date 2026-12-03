/* webdom.h - LeactWeb part 1: strings, colours, entities, DOM tree, HTML parser.
 * Freestanding (no libc).  Needs u8/u16/u32/i32 typedefs from the host file. */
#ifndef WEBDOM_H
#define WEBDOM_H

#define WN_MAX   4096
#define WA_MAX   12000
#define WPOOL    393216
#define WLAUTO   0x7fffffff
#define WPCT     0x10000000          /* percent: WPCT + percent*10 */

/* ---------- string helpers ---------- */
static int w_len(const char *s) { int n = 0; while (s[n]) n++; return n; }
static int w_lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int w_ceq(const char *a, int an, const char *b) {        /* a[0..an) equals NUL-terminated b, ignoring case of a */
    int i = 0;
    for (; i < an; i++) { if (!b[i] || w_lc((u8)a[i]) != (u8)b[i]) return 0; }
    return b[i] == 0;
}
static int w_isws(int c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f'; }
static int w_isal(int c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }
static int w_isdig(int c) { return c >= '0' && c <= '9'; }
static int w_isid(int c) { return w_isal(c) || w_isdig(c) || c == '-' || c == '_' || c >= 128; }
static void w_zero(void *p, int n) { u8 *b = (u8 *)p; for (int i = 0; i < n; i++) b[i] = 0; }
static void w_copy(void *d, const void *s, int n) { u8 *a = (u8 *)d; const u8 *b = (const u8 *)s; for (int i = 0; i < n; i++) a[i] = b[i]; }
static int w_min(int a, int b) { return a < b ? a : b; }
static int w_max(int a, int b) { return a > b ? a : b; }
static int w_ncmp(const char *a, const char *b, int n) { for (int i = 0; i < n; i++) if (a[i] != b[i]) return 1; return 0; }

/* ---------- number / length / colour parsing ---------- */
static int w_num(const char *s, int n, int *used) {              /* decimal -> thousandths */
    int i = 0, neg = 0, v = 0, fr = 0, fd = 0, any = 0;
    if (i < n && (s[i] == '-' || s[i] == '+')) { neg = s[i] == '-'; i++; }
    while (i < n && w_isdig(s[i])) { if (v < 99999) v = v * 10 + (s[i] - '0'); i++; any = 1; }
    if (i < n && s[i] == '.') {
        i++;
        while (i < n && w_isdig(s[i])) { if (fd < 3) { fr = fr * 10 + (s[i] - '0'); fd++; } i++; any = 1; }
    }
    while (fd < 3) { fr *= 10; fd++; }
    if (!any) { if (used) *used = 0; return 0; }
    if (used) *used = i;
    v = v * 1000 + fr;
    return neg ? -v : v;
}
static int w_atoi(const char *s, int n, int def) { int u = 0; int v = w_num(s, n, &u); return u ? v / 1000 : def; }
static int w_vw = 640, w_vh = 400;          /* viewport used for vw/vh units and @media */
/* parse a CSS length; result px, WLAUTO, or WPCT+x.  *ok = 0 if unrecognised */
static int w_length(const char *s, int n, int fs, int *ok) {
    while (n > 0 && w_isws(*s)) { s++; n--; }
    while (n > 0 && w_isws(s[n - 1])) n--;
    if (ok) *ok = 1;
    if (w_ceq(s, n, "auto")) return WLAUTO;
    int u = 0, v = w_num(s, n, &u);
    if (!u) { if (ok) *ok = 0; return 0; }
    const char *t = s + u; int tn = n - u;
    if (tn == 0) return v == 0 ? 0 : (v + (v < 0 ? -500 : 500)) / 1000;
    if (w_ceq(t, tn, "px")) return (v + (v < 0 ? -500 : 500)) / 1000;
    if (w_ceq(t, tn, "em")) return (v / 10) * fs / 100;
    if (w_ceq(t, tn, "rem")) return v * 16 / 1000;
    if (w_ceq(t, tn, "ex")) return (v / 10) * fs / 200;
    if (w_ceq(t, tn, "%")) return WPCT + v / 100;
    if (w_ceq(t, tn, "pt")) return v * 4 / 3000;
    if (w_ceq(t, tn, "vw")) return (v / 100) * w_vw / 1000;
    if (w_ceq(t, tn, "vh")) return (v / 100) * w_vh / 1000;
    if (w_ceq(t, tn, "cm")) return v * 96 / 2540;
    if (w_ceq(t, tn, "mm")) return v * 96 / 25400;
    if (w_ceq(t, tn, "in")) return v * 96 / 1000;
    if (ok) *ok = 0;
    return 0;
}
static int w_res(int v, int base) {                              /* resolve percent against base */
    if (v == WLAUTO) return WLAUTO;
    if (v >= WPCT) return base * w_min(v - WPCT, 5000) / 1000;
    return v;
}

struct wcname { const char *n; u32 c; };
static const struct wcname w_cnames[] = {
    {"black",0x000000},{"white",0xFFFFFF},{"red",0xFF0000},{"green",0x008000},{"blue",0x0000FF},{"yellow",0xFFFF00},
    {"orange",0xFFA500},{"purple",0x800080},{"gray",0x808080},{"grey",0x808080},{"silver",0xC0C0C0},{"maroon",0x800000},
    {"navy",0x000080},{"teal",0x008080},{"lime",0x00FF00},{"aqua",0x00FFFF},{"cyan",0x00FFFF},{"fuchsia",0xFF00FF},
    {"magenta",0xFF00FF},{"olive",0x808000},{"pink",0xFFC0CB},{"brown",0xA52A2A},{"gold",0xFFD700},{"indigo",0x4B0082},
    {"violet",0xEE82EE},{"coral",0xFF7F50},{"crimson",0xDC143C},{"tomato",0xFF6347},{"salmon",0xFA8072},{"khaki",0xF0E68C},
    {"beige",0xF5F5DC},{"ivory",0xFFFFF0},{"lavender",0xE6E6FA},{"lightgray",0xD3D3D3},{"lightgrey",0xD3D3D3},
    {"darkgray",0xA9A9A9},{"darkgrey",0xA9A9A9},{"lightblue",0xADD8E6},{"lightgreen",0x90EE90},{"darkblue",0x00008B},
    {"darkred",0x8B0000},{"darkgreen",0x006400},{"steelblue",0x4682B4},{"skyblue",0x87CEEB},{"whitesmoke",0xF5F5F5},
    {"gainsboro",0xDCDCDC},{"dimgray",0x696969},{"dimgrey",0x696969},{"royalblue",0x4169E1},{"dodgerblue",0x1E90FF},
    {"limegreen",0x32CD32},{"orangered",0xFF4500},{"hotpink",0xFF69B4},{"turquoise",0x40E0D0},{"tan",0xD2B48C},
    {"chocolate",0xD2691E},{"slategray",0x708090},{"slategrey",0x708090},{"lightyellow",0xFFFFE0},{"snow",0xFFFAFA},
    {"aliceblue",0xF0F8FF},{"azure",0xF0FFFF},{"cornflowerblue",0x6495ED},{"darkorange",0xFF8C00},{"firebrick",0xB22222},
    {"forestgreen",0x228B22},{"goldenrod",0xDAA520},{"mediumseagreen",0x3CB371},{"midnightblue",0x191970},
    {"seagreen",0x2E8B57},{"sienna",0xA0522D},{"plum",0xDDA0DD},{"orchid",0xDA70D6},{"peru",0xCD853F},
    {"lightcoral",0xF08080},{"lightpink",0xFFB6C1},{"lightsalmon",0xFFA07A},{"lightseagreen",0x20B2AA},
    {"darkcyan",0x008B8B},{"darkviolet",0x9400D3},{"deeppink",0xFF1493},{"deepskyblue",0x00BFFF},{"mintcream",0xF5FFFA},
    {"oldlace",0xFDF5E6},{"linen",0xFAF0E6},{"honeydew",0xF0FFF0},{"wheat",0xF5DEB3},{"yellowgreen",0x9ACD32},
    {"chartreuse",0x7FFF00},{"springgreen",0x00FF7F},{"slateblue",0x6A5ACD},{"mediumpurple",0x9370DB},{"rebeccapurple",0x663399},
    {0, 0}
};
static int w_hex(int c) { if (c >= '0' && c <= '9') return c - '0'; c = w_lc(c); if (c >= 'a' && c <= 'f') return c - 'a' + 10; return -1; }
/* colour -> 0xAARRGGBB.  returns 1 on success.  "transparent" -> 0 */
static int w_color(const char *s, int n, u32 *out) {
    while (n > 0 && w_isws(*s)) { s++; n--; }
    while (n > 0 && w_isws(s[n - 1])) n--;
    if (n <= 0) return 0;
    if (s[0] == '#') {
        int d[8], k = 0;
        for (int i = 1; i < n && k < 8; i++) { d[k] = w_hex(s[i]); if (d[k] < 0) return 0; k++; }
        if (k == 3) { *out = 0xFF000000u | (d[0] * 17 << 16) | (d[1] * 17 << 8) | (d[2] * 17); return 1; }
        if (k == 4) { *out = ((u32)(d[3] * 17) << 24) | (d[0] * 17 << 16) | (d[1] * 17 << 8) | (d[2] * 17); return 1; }
        if (k == 6) { *out = 0xFF000000u | (d[0] << 20) | (d[1] << 16) | (d[2] << 12) | (d[3] << 8) | (d[4] << 4) | d[5]; return 1; }
        if (k == 8) { *out = ((u32)(d[6] * 16 + d[7]) << 24) | (d[0] << 20) | (d[1] << 16) | (d[2] << 12) | (d[3] << 8) | (d[4] << 4) | d[5]; return 1; }
        return 0;
    }
    if (n > 4 && (w_ceq(s, 4, "rgb(") || (n > 5 && w_ceq(s, 5, "rgba(")) || w_ceq(s, 4, "hsl(") || (n > 5 && w_ceq(s, 5, "hsla(")))) {
        int hsl = (w_lc(s[0]) == 'h');
        int i = 0; while (i < n && s[i] != '(') i++;
        i++;
        int v[4] = { 0, 0, 0, 1000 }, k = 0, pc[4] = { 0, 0, 0, 0 };
        while (i < n && k < 4) {
            while (i < n && (w_isws(s[i]) || s[i] == ',' || s[i] == '/')) i++;
            int u = 0; int x = w_num(s + i, n - i, &u);
            if (!u) break;
            i += u;
            if (i < n && s[i] == '%') { pc[k] = 1; i++; }
            else if (hsl) { while (i < n && w_isal(s[i])) i++; }
            v[k++] = x;
        }
        if (k < 3) return 0;
        int r, g, b;
        if (hsl) {
            int h = ((v[0] / 1000) % 360 + 360) % 360, sat = v[1] / 100, li = v[2] / 100;     /* sat, light in 0..100 *10 */
            int c = (1000 - (2 * li - 1000 < 0 ? 1000 - 2 * li : 2 * li - 1000)) * sat / 1000;   /* chroma x1000 */
            int hh = h * 1000 / 60, hm = hh % 2000; int xx = c * (1000 - (hm > 1000 ? hm - 1000 : 1000 - hm)) / 1000;
            int m = li - c / 2, r1 = 0, g1 = 0, b1 = 0, sec = hh / 1000;
            switch (sec) { case 0: r1 = c; g1 = xx; break; case 1: r1 = xx; g1 = c; break; case 2: g1 = c; b1 = xx; break;
                           case 3: g1 = xx; b1 = c; break; case 4: r1 = xx; b1 = c; break; default: r1 = c; b1 = xx; break; }
            r = (r1 + m) * 255 / 1000; g = (g1 + m) * 255 / 1000; b = (b1 + m) * 255 / 1000;
        } else {
            r = pc[0] ? v[0] * 255 / 100000 : v[0] / 1000; g = pc[1] ? v[1] * 255 / 100000 : v[1] / 1000; b = pc[2] ? v[2] * 255 / 100000 : v[2] / 1000;
        }
        if (r < 0) r = 0; if (r > 255) r = 255; if (g < 0) g = 0; if (g > 255) g = 255; if (b < 0) b = 0; if (b > 255) b = 255;
        int a = k >= 4 ? (pc[3] ? v[3] * 255 / 100000 : v[3] * 255 / 1000) : 255;
        if (a < 0) a = 0; if (a > 255) a = 255;
        *out = ((u32)a << 24) | (r << 16) | (g << 8) | b;
        return 1;
    }
    if (w_ceq(s, n, "transparent")) { *out = 0; return 1; }
    for (int i = 0; w_cnames[i].n; i++) if (w_ceq(s, n, w_cnames[i].n)) { *out = 0xFF000000u | w_cnames[i].c; return 1; }
    return 0;
}

/* ---------- text pool ---------- */
static char wp[WPOOL];
static int wpn;
static void w_pc(char c) { if (wpn < WPOOL - 2) wp[wpn++] = c; }
static void w_ps(const char *s) { while (*s) w_pc(*s++); }
static int w_pool_add(const char *s, int n) {       /* copy, NUL terminate, return offset (-1 if full) */
    if (wpn + n + 2 >= WPOOL) return -1;
    int o = wpn; w_copy(wp + wpn, s, n); wpn += n; wp[wpn++] = 0;
    return o;
}

/* ---------- entities / UTF-8 ---------- */
struct went { const char *n; const char *r; };
static const struct went w_ents[] = {
    {"amp","&"},{"lt","<"},{"gt",">"},{"quot","\""},{"apos","'"},{"nbsp","\x01"},{"copy","(c)"},{"reg","(R)"},{"trade","TM"},
    {"mdash","--"},{"ndash","-"},{"hellip","..."},{"laquo","<<"},{"raquo",">>"},{"bull","*"},{"middot","."},{"times","x"},
    {"euro","EUR"},{"pound","GBP"},{"yen","JPY"},{"cent","c"},{"deg","o"},{"plusmn","+/-"},{"frac12","1/2"},{"larr","<-"},
    {"rarr","->"},{"uarr","^"},{"darr","v"},{"hearts","<3"},{"lsquo","'"},{"rsquo","'"},{"ldquo","\""},{"rdquo","\""},
    {"check","v"},{"para","P"},{"sect","S"},{"shy",""},{"zwnj",""},{"ensp","\x01\x01"},{"emsp","\x01\x01\x01"},{"thinsp","\x01"},{0,0}
};
static void w_cp(int cp) {                                       /* append a code point as ASCII */
    switch (cp) {
    case 0xA0: case 0x2002: case 0x2003: case 0x2009: case 0x202F: w_pc(1); return;
    case 0x2018: case 0x2019: case 0x2032: w_pc('\''); return;
    case 0x201C: case 0x201D: w_pc('"'); return;
    case 0x2013: w_pc('-'); return;
    case 0x2014: w_ps("--"); return;
    case 0x2022: case 0x25CF: w_pc('*'); return;
    case 0x2026: w_ps("..."); return;
    case 0xA9: w_ps("(c)"); return;
    case 0xAE: w_ps("(R)"); return;
    case 0x2122: w_ps("TM"); return;
    case 0xB7: w_pc('.'); return;
    case 0xD7: w_pc('x'); return;
    case 0xB0: w_pc('o'); return;
    case 0x2190: w_ps("<-"); return;
    case 0x2192: w_ps("->"); return;
    case 0x2191: w_pc('^'); return;
    case 0x2193: w_pc('v'); return;
    case 0x20AC: w_ps("EUR"); return;
    case 0xAB: w_ps("<<"); return;
    case 0xBB: w_ps(">>"); return;
    case 0x200B: case 0x200C: case 0x200D: case 0xFEFF: case 0xAD: return;
    }
    if (cp >= 32 && cp < 127) { w_pc((char)cp); return; }
    if (cp >= 0xC0 && cp < 0x180) {                               /* strip accents */
        static const char acc[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo/ouuuuyty";
        if (cp - 0xC0 < (int)sizeof(acc) - 1) { w_pc(acc[cp - 0xC0]); return; }
    }
    if (cp == '\t' || cp == '\n') { w_pc((char)cp); return; }
    w_pc('?');
}
/* decode s[0..n) (entities + UTF-8) onto the pool */
static void w_decode(const char *s, int n) {
    for (int i = 0; i < n; ) {
        u8 c = (u8)s[i];
        if (c == '&') {
            int j = i + 1;
            if (j < n && s[j] == '#') {
                int cp = 0, hex = 0; j++;
                if (j < n && (s[j] == 'x' || s[j] == 'X')) { hex = 1; j++; }
                int d0 = j;
                while (j < n && (hex ? w_hex(s[j]) >= 0 : w_isdig(s[j])) && j - d0 < 8) { cp = cp * (hex ? 16 : 10) + (hex ? w_hex(s[j]) : s[j] - '0'); j++; }
                if (j > d0) { if (j < n && s[j] == ';') j++; w_cp(cp); i = j; continue; }
            } else {
                int e = j; while (e < n && w_isal(s[e]) && e - j < 10) e++;
                int nm = e - j;
                if (nm > 0) {
                    for (int k = 0; w_ents[k].n; k++) {
                        int l = w_len(w_ents[k].n);
                        if (l == nm && !w_ncmp(s + j, w_ents[k].n, nm)) { w_ps(w_ents[k].r); i = e + (e < n && s[e] == ';'); goto next; }
                    }
                }
            }
            w_pc('&'); i++; continue;
        }
        if (c == '\r') { i++; continue; }
        if (c >= 0xC0) {
            int cp, l;
            if (c >= 0xF0) { cp = c & 7; l = 4; } else if (c >= 0xE0) { cp = c & 15; l = 3; } else { cp = c & 31; l = 2; }
            int k = 1;
            for (; k < l && i + k < n && ((u8)s[i + k] & 0xC0) == 0x80; k++) cp = (cp << 6) | ((u8)s[i + k] & 63);
            w_cp(cp); i += k; continue;
        }
        if (c >= 0x80) { w_pc('?'); i++; continue; }
        if (c < 32 && c != '\n' && c != '\t') { i++; continue; }
        w_pc((char)c); i++;
        continue;
    next:;
    }
}

/* ---------- tags ---------- */
#define WTAGLIST X(html) X(head) X(body) X(title) X(style) X(script) X(link) X(meta) X(base) X(div) X(span) X(p) X(a) \
    X(h1) X(h2) X(h3) X(h4) X(h5) X(h6) X(ul) X(ol) X(li) X(dl) X(dt) X(dd) X(br) X(hr) X(img) X(input) X(button) \
    X(textarea) X(select) X(option) X(optgroup) X(form) X(label) X(fieldset) X(legend) X(table) X(thead) X(tbody) \
    X(tfoot) X(tr) X(td) X(th) X(caption) X(col) X(colgroup) X(b) X(strong) X(i) X(em) X(u) X(s) X(strike) X(del) \
    X(ins) X(small) X(big) X(sub) X(sup) X(code) X(kbd) X(samp) X(tt) X(pre) X(blockquote) X(nav) X(header) X(footer) \
    X(section) X(article) X(aside) X(main) X(figure) X(figcaption) X(address) X(center) X(font) X(cite) X(abbr) \
    X(mark) X(q) X(svg) X(canvas) X(video) X(audio) X(iframe) X(noscript) X(template) X(details) X(summary) X(menu) \
    X(dir) X(anon) X(var) X(dfn) X(time) X(output) X(progress) X(meter) X(hgroup) X(object) X(embed)
enum { T_UNK = 0,
#define X(a) T_##a,
WTAGLIST
#undef X
T_COUNT };
static const char *const w_tagname[] = { "",
#define X(a) #a,
WTAGLIST
#undef X
};
static int w_tagid(const char *s, int n) {
    for (int t = 1; t < T_COUNT; t++) if (w_ceq(s, n, w_tagname[t])) return t;
    return T_UNK;
}
static int w_isvoid(int tag, const char *s, int n) {
    if (tag == T_br || tag == T_hr || tag == T_img || tag == T_input || tag == T_meta || tag == T_link || tag == T_base || tag == T_col || tag == T_embed) return 1;
    return w_ceq(s, n, "area") || w_ceq(s, n, "source") || w_ceq(s, n, "wbr") || w_ceq(s, n, "param") || w_ceq(s, n, "track");
}

/* ---------- computed style ---------- */
enum { D_NONE, D_BLOCK, D_INLINE, D_IB, D_LI, D_TABLE, D_TR, D_TD, D_ROWGROUP, D_CAPTION, D_CONTENTS };
enum { POS_STATIC, POS_REL, POS_ABS, POS_FIXED, POS_STICKY };
struct wst {
    u32 color, bg, bg2, bc[4], shc;
    int m[4], p[4], bw[4];                      /* top, right, bottom, left */
    int width, height, minw, maxw, minh, maxh, basis;
    int top, left, right, bottom;
    int rgap, cgap, lh, rad, zi, grow, shrink, fs, shx, shy, shb, order;
    const char *bgu; int bgul, gcols, gt[8];
    u8 disp, inner, pos, fdir, wrap, just, ali, als, ta, bold, it, ul, st, ws, vis, ovf, bsz, up, lst, bs[4], gdir, flt, cur, va;
};

/* ---------- DOM ---------- */
struct wat { int noff, nlen, voff, vlen, vcap; short next; };
struct wn {
    u8 ty, tag, lay, fl;                        /* ty: 0 free, 1 element, 2 text, 3 document */
    short par, fc, lc, nx, pv, at;
    int no, nl;                                 /* name (element) or text (text node) in the pool */
    struct wst s;
    int x, y, w, h, base, mbe, f0, f1, cwid, chei;
    short cl[4];                                /* clip rect x0,y0,x1,y1 (document coords; clamped) */
    int ex;                                     /* extra: widget state (select index+1, loaded image slot+1 ...) */
    int ex2;
    int vbuf, vcap;                             /* editable value buffer in the pool */
    short vat;
};
#define WF_CHECKED 1
#define WF_DISABLED 2
#define WF_TOUCHED 4
#define WF_OPEN 8
static struct wn wn[WN_MAX];
static int wnn;
static struct wat wat_[WA_MAX];
static int wan;
static int w_doc;                               /* document node */
static int w_body = -1, w_html = -1, w_head = -1;
static int w_fragmode;

static int w_nfree;                              /* some nodes were released and may be reused */
static int w_newnode(int ty) {
    int id = -1;
    if (w_nfree) { for (int i = 1; i < wnn; i++) if (wn[i].ty == 0) { id = i; break; } if (id < 0) w_nfree = 0; }
    if (id < 0) { if (wnn >= WN_MAX) return -1; id = wnn++; }
    struct wn *n = &wn[id];
    w_zero(n, (int)sizeof(*n));
    n->ty = (u8)ty; n->par = n->fc = n->lc = n->nx = n->pv = n->at = n->vat = -1;
    return id;
}
static void w_append(int p, int c) {
    struct wn *pp = &wn[p], *cc = &wn[c];
    cc->par = (short)p; cc->nx = -1; cc->pv = pp->lc;
    if (pp->lc >= 0) wn[pp->lc].nx = (short)c; else pp->fc = (short)c;
    pp->lc = (short)c;
}
static void w_free_subtree(int n) {              /* release a detached subtree for reuse */
    for (int c = wn[n].fc; c >= 0; ) { int nx = wn[c].nx; w_free_subtree(c); c = nx; }
    wn[n].ty = 0; wn[n].fc = wn[n].lc = -1; w_nfree = 1;
}
static void w_unlink(int c) {
    struct wn *cc = &wn[c];
    if (cc->par < 0) return;
    struct wn *pp = &wn[cc->par];
    if (cc->pv >= 0) wn[cc->pv].nx = cc->nx; else pp->fc = cc->nx;
    if (cc->nx >= 0) wn[cc->nx].pv = cc->pv; else pp->lc = cc->pv;
    cc->par = cc->nx = cc->pv = -1;
}
static void w_insert_before(int p, int c, int ref) {
    if (ref < 0) { w_append(p, c); return; }
    struct wn *cc = &wn[c], *rr = &wn[ref];
    cc->par = (short)p; cc->nx = (short)ref; cc->pv = rr->pv;
    if (rr->pv >= 0) wn[rr->pv].nx = (short)c; else wn[p].fc = (short)c;
    rr->pv = (short)c;
}
static int w_at_add(int n, const char *name, int nl, const char *val, int vl, int decode) {
    if (wan >= WA_MAX || n < 0) return -1;
    struct wat *a = &wat_[wan];
    int no = wpn;
    for (int i = 0; i < nl; i++) w_pc((char)w_lc((u8)name[i]));
    w_pc(0);
    int vo = wpn;
    if (decode) w_decode(val, vl); else for (int i = 0; i < vl; i++) w_pc(val[i]);
    int vn = wpn - vo;
    w_pc(0);
    a->noff = no; a->nlen = nl; a->voff = vo; a->vlen = vn; a->vcap = vn;
    a->next = wn[n].at; wn[n].at = (short)wan;
    return wan++;
}
static const char *w_at(int n, const char *name, int *len) {     /* NULL if absent */
    if (n < 0) return 0;
    for (int a = wn[n].at; a >= 0; a = wat_[a].next) {
        if (wat_[a].nlen == w_len(name) && !w_ncmp(wp + wat_[a].noff, name, wat_[a].nlen)) {
            if (len) *len = wat_[a].vlen;
            return wp + wat_[a].voff;
        }
    }
    return 0;
}
static int w_has(int n, const char *name) { return w_at(n, name, 0) != 0; }
static void w_at_set(int n, const char *name, const char *val, int vl) {
    int nl = w_len(name);
    for (int a = wn[n].at; a >= 0; a = wat_[a].next)
        if (wat_[a].nlen == nl && !w_ncmp(wp + wat_[a].noff, name, nl)) {
            if (vl <= wat_[a].vcap) { w_copy(wp + wat_[a].voff, val, vl); wp[wat_[a].voff + vl] = 0; wat_[a].vlen = vl; return; }
            break;
        }
    w_at_add(n, name, nl, val, vl, 0);
}
static void w_at_del(int n, const char *name) {
    for (int a = wn[n].at, prev = -1; a >= 0; prev = a, a = wat_[a].next) {
        if (wat_[a].nlen == w_len(name) && !w_ncmp(wp + wat_[a].noff, name, wat_[a].nlen)) {
            if (prev < 0) wn[n].at = wat_[a].next; else wat_[prev].next = wat_[a].next;
            /* keep removing older duplicates */
            return;
        }
    }
}
static int w_at_eq(int n, const char *name, const char *v) {
    int l; const char *a = w_at(n, name, &l);
    return a && w_ceq(a, l, v);
}

static void w_dom_reset(void) {
    wnn = 0; wan = 0; wpn = 0;
    w_body = w_head = w_html = -1;
    w_doc = w_newnode(3);
}
static int w_is_el(int n) { return n >= 0 && wn[n].ty == 1; }
static int w_is_blank(int t) {                                   /* text node of only whitespace */
    for (int i = 0; i < wn[t].nl; i++) { char c = wp[wn[t].no + i]; if (!w_isws(c) && c != 1) return 0; }
    return 1;
}
static int w_mkel(int tag, const char *name, int nl) {
    int e = w_newnode(1);
    if (e < 0) return -1;
    wn[e].tag = (u8)tag;
    wn[e].no = wpn;
    for (int i = 0; i < nl; i++) w_pc((char)w_lc((u8)name[i]));
    wn[e].nl = nl;
    w_pc(0);
    return e;
}
static int w_mktext(const char *s, int n, int decode) {
    int t = w_newnode(2);
    if (t < 0) return -1;
    wn[t].no = wpn;
    if (decode) w_decode(s, n); else for (int i = 0; i < n; i++) w_pc(s[i]);
    wn[t].nl = wpn - wn[t].no;
    w_pc(0);
    return t;
}

/* ---------- HTML parser ---------- */
#define WSTK 72
static int w_stk[WSTK], w_sp;
static int w_cur(void) { return w_sp > 0 ? w_stk[w_sp - 1] : w_doc; }
static int w_headtag(int t) { return t == T_title || t == T_style || t == T_script || t == T_link || t == T_meta || t == T_base || t == T_head || t == T_html || t == T_noscript || t == T_template; }
static int w_closes_p(int t) {
    switch (t) {
    case T_div: case T_p: case T_h1: case T_h2: case T_h3: case T_h4: case T_h5: case T_h6: case T_ul: case T_ol: case T_li:
    case T_dl: case T_dt: case T_dd: case T_pre: case T_blockquote: case T_table: case T_form: case T_hr: case T_address:
    case T_section: case T_article: case T_nav: case T_header: case T_footer: case T_aside: case T_main: case T_fieldset:
    case T_figure: case T_center: case T_details: case T_menu: case T_hgroup: return 1;
    }
    return 0;
}
static void w_pop_to(int k) { if (w_fragmode && k < 1) k = 1; if (k < w_sp) w_sp = k < 0 ? 0 : k; }
static int w_find_open(int tag, int stop1, int stop2) {
    for (int k = w_sp - 1; k >= 0; k--) {
        int t = wn[w_stk[k]].tag;
        if (t == tag) return k;
        if (t == stop1 || t == stop2 || t == T_table || t == T_td || t == T_th || t == T_html || t == T_body || t == T_button || t == T_caption) return -1;
    }
    return -1;
}
static void w_ensure_html(void) {
    if (w_fragmode) return;
    if (w_html < 0) {
        w_html = w_mkel(T_html, "html", 4);
        if (w_html < 0) return;
        w_append(w_doc, w_html);
        w_sp = 0; w_stk[w_sp++] = w_html;
    }
}
static void w_ensure_body(void) {
    if (w_fragmode) return;
    w_ensure_html();
    if (w_body >= 0) return;
    if (w_head >= 0) { int k = -1; for (int i = 0; i < w_sp; i++) if (w_stk[i] == w_head) k = i; if (k >= 0) w_pop_to(k); }
    w_body = w_mkel(T_body, "body", 4);
    if (w_body < 0) return;
    w_append(w_html, w_body);
    w_stk[w_sp++] = w_body;
}
static void w_autoclose(int tag) {
    int k;
    if (w_closes_p(tag)) { k = w_find_open(T_p, -1, -1); if (k >= 0) w_pop_to(k); }
    switch (tag) {
    case T_li: k = w_find_open(T_li, T_ul, T_ol); if (k >= 0) w_pop_to(k); break;
    case T_dt: case T_dd: k = w_find_open(T_dd, T_dl, -1); if (k < 0) k = w_find_open(T_dt, T_dl, -1); if (k >= 0) w_pop_to(k); break;
    case T_option: k = w_find_open(T_option, T_select, -1); if (k >= 0) w_pop_to(k); break;
    case T_optgroup: k = w_find_open(T_optgroup, T_select, -1); if (k >= 0) w_pop_to(k); break;
    case T_td: case T_th:
        k = w_find_open(T_td, T_tr, -1); if (k < 0) k = w_find_open(T_th, T_tr, -1); if (k >= 0) w_pop_to(k); break;
    case T_tr:
        k = w_find_open(T_td, T_tr, -1); if (k < 0) k = w_find_open(T_th, T_tr, -1); if (k >= 0) w_pop_to(k);
        k = w_find_open(T_tr, T_tbody, T_thead); if (k >= 0) w_pop_to(k); break;
    case T_thead: case T_tbody: case T_tfoot:
        k = w_find_open(T_td, T_table, -1); if (k < 0) k = w_find_open(T_th, T_table, -1); if (k >= 0) w_pop_to(k);
        k = w_find_open(T_tr, T_table, -1); if (k >= 0) w_pop_to(k);
        k = w_find_open(T_tbody, T_table, -1); if (k < 0) k = w_find_open(T_thead, T_table, -1); if (k < 0) k = w_find_open(T_tfoot, T_table, -1);
        if (k >= 0) w_pop_to(k);
        break;
    }
}
static int w_ci_find(const char *s, int n, int from, const char *pat) {    /* index of case-insensitive pat, or -1 */
    int pl = w_len(pat);
    for (int i = from; i + pl <= n; i++) { if (w_ceq(s + i, pl, pat)) return i; }
    return -1;
}
static int w_ws_only(const char *s, int n) { for (int i = 0; i < n; i++) if (!w_isws(s[i])) return 0; return 1; }

static void w_parse_attrs(int e, const char *s, int n, int *selfclose) {
    int i = 0;
    *selfclose = 0;
    while (i < n) {
        while (i < n && (w_isws(s[i]))) i++;
        if (i >= n) break;
        if (s[i] == '/') { if (i + 1 >= n || w_isws(s[i + 1])) *selfclose = (i + 1 >= n); else if (s[i + 1] == '>') *selfclose = 1; i++; continue; }
        int ns = i;
        while (i < n && !w_isws(s[i]) && s[i] != '=' && s[i] != '/') i++;
        int nl = i - ns;
        if (nl == 0) { i++; continue; }
        while (i < n && w_isws(s[i])) i++;
        const char *v = ""; int vl = 0;
        if (i < n && s[i] == '=') {
            i++;
            while (i < n && w_isws(s[i])) i++;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                char q = s[i++]; int vs = i;
                while (i < n && s[i] != q) i++;
                v = s + vs; vl = i - vs; if (i < n) i++;
            } else {
                int vs = i;
                while (i < n && !w_isws(s[i])) { if (s[i] == '/' && i + 1 >= n) break; i++; }
                v = s + vs; vl = i - vs;
            }
        }
        if (!w_at(e, "", 0) || 1) w_at_add(e, s + ns, nl, v, vl, 1);
    }
}

/* parse a whole HTML document into the DOM */
static void w_parse_loop(const char *s, int n) {
    int i = 0;
    while (i < n) {
        if (s[i] != '<' || i + 1 >= n || !(w_isal(s[i + 1]) || s[i + 1] == '/' || s[i + 1] == '!' || s[i + 1] == '?')) {
            int j = i + 1;
            while (j < n && !(s[j] == '<' && j + 1 < n && (w_isal(s[j + 1]) || s[j + 1] == '/' || s[j + 1] == '!' || s[j + 1] == '?'))) j++;
            int cur = w_cur();
            int ws = w_ws_only(s + i, j - i);
            int ct = (cur >= 0 && cur < wnn) ? wn[cur].tag : 0;
            int pre = 0;
            for (int k = w_sp - 1; k >= 0; k--) if (wn[w_stk[k]].tag == T_pre || wn[w_stk[k]].tag == T_textarea) { pre = 1; break; }
            if (ws && !pre && (w_sp == 0 || ct == T_html || ct == T_head || ct == T_table || ct == T_tbody || ct == T_thead || ct == T_tfoot ||
                               ct == T_tr || ct == T_select || ct == T_colgroup || ct == T_ul || ct == T_ol || ct == T_dl || w_body < 0)) { i = j; continue; }
            if (!ws || ct != T_head) {
                if (!ws && (w_body < 0)) w_ensure_body();
                cur = w_cur();
                int t = w_mktext(s + i, j - i, 1);
                if (t >= 0) w_append(cur, t);
            }
            i = j; continue;
        }
        if (s[i + 1] == '!' || s[i + 1] == '?') {
            if (i + 3 < n && s[i + 2] == '-' && s[i + 3] == '-') {
                int e = w_ci_find(s, n, i + 4, "-->"); i = e < 0 ? n : e + 3;
            } else {
                while (i < n && s[i] != '>') i++;
                i++;
            }
            continue;
        }
        if (s[i + 1] == '/') {                                   /* end tag */
            int j = i + 2, ns = j;
            while (j < n && !w_isws(s[j]) && s[j] != '>') j++;
            int nl = j - ns;
            while (j < n && s[j] != '>') j++;
            i = j + 1;
            int tag = w_tagid(s + ns, nl);
            if (tag == T_body || tag == T_html || tag == T_br) continue;
            if (tag == T_head) { for (int k = 0; k < w_sp; k++) if (w_stk[k] == w_head) { w_pop_to(k); break; } continue; }
            for (int k = w_sp - 1; k >= 0; k--) {
                int e = w_stk[k];
                if (wn[e].tag == tag && (tag != T_UNK || (wn[e].nl == nl && !w_ncmp(wp + wn[e].no, s + ns, nl)))) { w_pop_to(k); break; }
                if (wn[e].tag == T_body || wn[e].tag == T_html) break;
            }
            continue;
        }
        /* start tag */
        int j = i + 1, ns = j;
        while (j < n && !w_isws(s[j]) && s[j] != '>' && s[j] != '/') j++;
        int nl = j - ns;
        int as = j;
        { char q = 0; while (j < n && (s[j] != '>' || q)) { if (q) { if (s[j] == q) q = 0; } else if (s[j] == '"' || s[j] == '\'') q = s[j]; j++; } }
        int ae = j;
        i = j + 1;
        int tag = w_tagid(s + ns, nl);
        int sc = 0;
        if (w_fragmode && (tag == T_html || tag == T_head || tag == T_body)) continue;
        if (tag == T_html) {
            w_ensure_html();
            if (w_html >= 0) w_parse_attrs(w_html, s + as, ae - as, &sc);
            continue;
        }
        if (tag == T_head) {
            w_ensure_html();
            if (w_head < 0 && w_body < 0 && w_html >= 0) { w_head = w_mkel(T_head, "head", 4); w_append(w_html, w_head); w_stk[w_sp++] = w_head; }
            continue;
        }
        if (tag == T_body) {
            w_ensure_html();
            if (w_body < 0) { w_ensure_body(); }
            if (w_body >= 0) w_parse_attrs(w_body, s + as, ae - as, &sc);
            continue;
        }
        if (!w_headtag(tag)) w_ensure_body();
        else w_ensure_html();
        w_autoclose(tag);
        int e = w_mkel(tag, s + ns, nl);
        if (e < 0) break;
        w_append(w_cur(), e);
        w_parse_attrs(e, s + as, ae - as, &sc);
        if (w_isvoid(tag, s + ns, nl) || sc) { if (!(sc && !w_isvoid(tag, s + ns, nl) && 0)) continue; }
        /* raw-text elements */
        if (tag == T_script || tag == T_style || tag == T_textarea || tag == T_title || tag == T_svg || tag == T_noscript || tag == T_template) {
            const char *cl = w_tagname[tag];
            char pat[16]; int pl = 0; pat[pl++] = '<'; pat[pl++] = '/'; for (const char *q = cl; *q && pl < 14; q++) pat[pl++] = *q; pat[pl] = 0;
            int ce = w_ci_find(s, n, i, pat);
            int tend = ce < 0 ? n : ce;
            if (tag != T_svg && tag != T_noscript && tag != T_template && tend > i) {
                int t = w_mktext(s + i, tend - i, tag == T_textarea || tag == T_title);
                if (t >= 0) w_append(e, t);
            }
            i = tend;
            while (i < n && s[i] != '>') i++;
            i++;
            continue;
        }
        if (w_sp < WSTK) w_stk[w_sp++] = e;
    }
    if (!w_fragmode) w_ensure_body();
    w_sp = 0;
}
static void w_parse(const char *s, int n) {
    w_dom_reset(); w_sp = 0; w_fragmode = 0;
    w_parse_loop(s, n);
}
/* parse an HTML fragment and append the result to node 'parent' */
static void w_parse_frag(int parent, const char *s, int n) {
    int sv_sp = w_sp, sv_stk0 = w_stk[0], sv_fm = w_fragmode;
    w_fragmode = 1; w_sp = 1; w_stk[0] = parent;
    w_parse_loop(s, n);
    w_fragmode = sv_fm; w_sp = sv_sp; w_stk[0] = sv_stk0;
}

#endif
