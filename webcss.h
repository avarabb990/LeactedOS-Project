/* webcss.h - LeactWeb part 2: stylesheet parser, selector matching, cascade, UA sheet. */
#ifndef WEBCSS_H
#define WEBCSS_H

#define WR_MAX   3000
#define WSC_MAX  6000
#define WD_MAX   14000
#define WCUR     0x00FFFFFEu          /* "currentColor" sentinel */

enum { PS_HOVER = 1, PS_FOCUS = 2, PS_ACTIVE = 4, PS_FIRST = 8, PS_LAST = 16, PS_ONLY = 32, PS_CHECKED = 64, PS_DISABLED = 128,
       PS_ENABLED = 256, PS_EMPTY = 512, PS_ROOT = 1024, PS_NTH = 2048, PS_LINK = 4096, PS_NTHLAST = 8192, PS_FOCUSW = 16384 };
struct wsc {
    u8 comb, ncls, nattr, nncls;
    short tag;                         /* 0 any, >0 tag id, -1 custom name */
    const char *tn; int tnl;
    const char *id; int idl;
    const char *cls[3]; int clsl[3];
    const char *ncl[2]; int nclsl[2];
    struct { const char *n; int nl; const char *v; int vl; u8 op; } at[2];
    u16 ps, nps;
    short na, nb;
};
struct wrule { int sc0, spec, d0; short nsc, nd; };
struct wdecl { u8 prop, imp; const char *v; int vl; };
static struct wsc wsc_[WSC_MAX];
static struct wrule wru[WR_MAX];
static struct wdecl wde[WD_MAX];
static int wscn, wrun, wden;
static int w_hov = -1, w_foc = -1, w_act = -1;      /* interaction state for :hover :focus :active */
static int w_has_hover_rules;

#define WPROPS X(display) X(color) X(background) X(background_color) X(background_image) X(font_size) X(font_weight) \
 X(font_style) X(font) X(text_align) X(text_decoration) X(text_decoration_line) X(text_transform) X(line_height) X(white_space) \
 X(margin) X(margin_top) X(margin_right) X(margin_bottom) X(margin_left) X(padding) X(padding_top) X(padding_right) \
 X(padding_bottom) X(padding_left) X(border) X(border_top) X(border_right) X(border_bottom) X(border_left) X(border_width) \
 X(border_color) X(border_style) X(border_top_width) X(border_right_width) X(border_bottom_width) X(border_left_width) \
 X(border_top_color) X(border_right_color) X(border_bottom_color) X(border_left_color) X(border_top_style) \
 X(border_right_style) X(border_bottom_style) X(border_left_style) X(border_radius) X(width) X(height) X(min_width) \
 X(max_width) X(min_height) X(max_height) X(box_sizing) X(flex) X(flex_direction) X(flex_wrap) X(flex_flow) X(flex_grow) \
 X(flex_shrink) X(flex_basis) X(justify_content) X(align_items) X(align_self) X(gap) X(row_gap) X(column_gap) X(overflow) \
 X(overflow_x) X(overflow_y) X(visibility) X(position) X(top) X(left) X(right) X(bottom) X(z_index) X(float_) \
 X(list_style_type) X(list_style) X(vertical_align) X(box_shadow) X(order) X(grid_template_columns) X(grid_gap) \
 X(background_position) X(background_repeat) X(background_size) X(opacity) X(align_content) X(place_items) X(inset)
enum { P_NONE = 0,
#define X(a) P_##a,
WPROPS
#undef X
P_COUNT };
static const char *const w_propname[] = { "",
#define X(a) #a,
WPROPS
#undef X
};
static int w_propid(const char *s, int n) {
    char b[40];
    if (n <= 0 || n >= 39) return 0;
    for (int i = 0; i < n; i++) { b[i] = (char)w_lc((u8)s[i]); if (b[i] == '-') b[i] = '_'; }
    b[n] = 0;
    if (!w_ncmp(b, "float", 6)) return P_float_;
    for (int p = 1; p < P_COUNT; p++) { const char *q = w_propname[p]; int k = 0; while (q[k] && q[k] == b[k]) k++; if (!q[k] && !b[k]) return p; }
    return 0;
}

/* ---------- value tokenising ---------- */
static int w_tok(const char *s, int n, int *pos, const char **t, int *tl) {   /* next space separated token, parens kept together */
    int i = *pos;
    while (i < n && w_isws(s[i])) i++;
    if (i >= n) { *pos = i; return 0; }
    int st = i, depth = 0; char q = 0;
    while (i < n) {
        char c = s[i];
        if (q) { if (c == q) q = 0; }
        else if (c == '"' || c == '\'') q = c;
        else if (c == '(') depth++;
        else if (c == ')') { if (depth) depth--; }
        else if (w_isws(c) && !depth) break;
        i++;
    }
    *t = s + st; *tl = i - st; *pos = i;
    return 1;
}
static int w_split_commas(const char *s, int n, const char **a, int *al, int max) {
    int k = 0, st = 0, depth = 0;
    for (int i = 0; i <= n; i++) {
        char c = i < n ? s[i] : ',';
        if (c == '(') depth++;
        else if (c == ')') { if (depth) depth--; }
        else if (c == ',' && !depth) {
            if (k < max) { a[k] = s + st; al[k] = i - st; k++; }
            st = i + 1;
        }
    }
    return k;
}

/* ---------- selectors ---------- */
static int w_ident(const char *s, int n, int i) { int j = i; while (j < n && (w_isid(s[j]) || s[j] == '\\')) j++; return j; }
static int w_parse_compound(const char *s, int n, struct wsc *c) {          /* returns 0 on unsupported */
    int i = 0;
    w_zero(c, (int)sizeof(*c));
    while (i < n) {
        char ch = s[i];
        if (ch == '*') { i++; }
        else if (ch == '#') { int j = w_ident(s, n, i + 1); c->id = s + i + 1; c->idl = j - i - 1; i = j; }
        else if (ch == '.') {
            int j = w_ident(s, n, i + 1);
            if (c->ncls < 3) { c->cls[c->ncls] = s + i + 1; c->clsl[c->ncls] = j - i - 1; c->ncls++; }
            i = j;
        } else if (ch == '[') {
            int j = i + 1; while (j < n && s[j] != ']') j++;
            int k = i + 1; while (k < j && w_isws(s[k])) k++;
            int ne = w_ident(s, j, k);
            if (c->nattr >= 2) { i = j + 1; continue; }
            int a = c->nattr++;
            c->at[a].n = s + k; c->at[a].nl = ne - k; c->at[a].op = 0; c->at[a].vl = 0; c->at[a].v = "";
            k = ne; while (k < j && w_isws(s[k])) k++;
            if (k < j) {
                int op = 1;
                if (s[k] == '~') { op = 2; k++; } else if (s[k] == '^') { op = 3; k++; } else if (s[k] == '$') { op = 4; k++; }
                else if (s[k] == '*') { op = 5; k++; } else if (s[k] == '|') { op = 6; k++; }
                if (k < j && s[k] == '=') k++;
                while (k < j && w_isws(s[k])) k++;
                int ve = j;
                if (k < j && (s[k] == '"' || s[k] == '\'')) { char q = s[k++]; ve = k; while (ve < j && s[ve] != q) ve++; }
                else { while (ve > k && w_isws(s[ve - 1])) ve--; }
                c->at[a].op = (u8)op; c->at[a].v = s + k; c->at[a].vl = ve - k;
            }
            i = j + 1;
        } else if (ch == ':') {
            if (i + 1 < n && s[i + 1] == ':') return 0;
            int j = w_ident(s, n, i + 1);
            const char *nm = s + i + 1; int nl = j - i - 1;
            const char *arg = 0; int al = 0;
            if (j < n && s[j] == '(') {
                int d = 1, k = j + 1; while (k < n && d) { if (s[k] == '(') d++; else if (s[k] == ')') d--; k++; }
                arg = s + j + 1; al = k - j - 2; j = k;
            }
            int bit = 0;
            if (w_ceq(nm, nl, "hover")) { bit = PS_HOVER; w_has_hover_rules = 1; }
            else if (w_ceq(nm, nl, "focus") || w_ceq(nm, nl, "focus-visible")) bit = PS_FOCUS;
            else if (w_ceq(nm, nl, "focus-within")) bit = PS_FOCUSW;
            else if (w_ceq(nm, nl, "active")) bit = PS_ACTIVE;
            else if (w_ceq(nm, nl, "first-child") || w_ceq(nm, nl, "first-of-type")) bit = PS_FIRST;
            else if (w_ceq(nm, nl, "last-child") || w_ceq(nm, nl, "last-of-type")) bit = PS_LAST;
            else if (w_ceq(nm, nl, "only-child") || w_ceq(nm, nl, "only-of-type")) bit = PS_ONLY;
            else if (w_ceq(nm, nl, "checked")) bit = PS_CHECKED;
            else if (w_ceq(nm, nl, "disabled")) bit = PS_DISABLED;
            else if (w_ceq(nm, nl, "enabled")) bit = PS_ENABLED;
            else if (w_ceq(nm, nl, "empty")) bit = PS_EMPTY;
            else if (w_ceq(nm, nl, "root")) bit = PS_ROOT;
            else if (w_ceq(nm, nl, "link") || w_ceq(nm, nl, "any-link")) bit = PS_LINK;
            else if (w_ceq(nm, nl, "visited")) return 0;
            else if (w_ceq(nm, nl, "nth-child") || w_ceq(nm, nl, "nth-of-type") || w_ceq(nm, nl, "nth-last-child") || w_ceq(nm, nl, "nth-last-of-type")) {
                bit = PS_NTH;
                if (w_ceq(nm, nl, "nth-last-child") || w_ceq(nm, nl, "nth-last-of-type")) c->ps |= PS_NTHLAST;
                int a = 0, b = 0;
                if (arg && w_ceq(arg, al, "odd")) { a = 2; b = 1; }
                else if (arg && w_ceq(arg, al, "even")) { a = 2; b = 0; }
                else if (arg) {
                    int k = 0; while (k < al && w_isws(arg[k])) k++;
                    int u = 0; int v = w_num(arg + k, al - k, &u);
                    if (k + u < al && (arg[k + u] == 'n' || arg[k + u] == 'N')) {
                        a = u ? v / 1000 : 1; if (!u && k < al && arg[k] == '-') a = -1;
                        k += u + 1; while (k < al && w_isws(arg[k])) k++;
                        if (k < al) { int u2 = 0; int sgn = arg[k] == '-' ? -1 : 1; if (arg[k] == '+' || arg[k] == '-') k++; while (k < al && w_isws(arg[k])) k++; b = sgn * (w_num(arg + k, al - k, &u2) / 1000); }
                    } else { a = 0; b = v / 1000; }
                }
                c->na = (short)a; c->nb = (short)b;
            } else if (w_ceq(nm, nl, "not") && arg) {
                int k = 0; while (k < al && w_isws(arg[k])) k++;
                if (k < al && arg[k] == '.') { int e = w_ident(arg, al, k + 1); if (c->nncls < 2) { c->ncl[c->nncls] = arg + k + 1; c->nclsl[c->nncls] = e - k - 1; c->nncls++; } }
                else if (k < al && arg[k] == ':') {
                    int e = w_ident(arg, al, k + 1);
                    if (w_ceq(arg + k + 1, e - k - 1, "first-child")) c->nps |= PS_FIRST;
                    else if (w_ceq(arg + k + 1, e - k - 1, "last-child")) c->nps |= PS_LAST;
                    else if (w_ceq(arg + k + 1, e - k - 1, "disabled")) c->nps |= PS_DISABLED;
                    else if (w_ceq(arg + k + 1, e - k - 1, "checked")) c->nps |= PS_CHECKED;
                    else if (w_ceq(arg + k + 1, e - k - 1, "empty")) c->nps |= PS_EMPTY;
                    else return 0;
                } else return 0;
                i = j; continue;
            } else if (w_ceq(nm, nl, "is") || w_ceq(nm, nl, "where")) { i = j; continue; }
            else return 0;
            c->ps |= (u16)bit;
            i = j;
        } else if (w_isid(ch) || ch == '\\') {
            int j = w_ident(s, n, i);
            int tg = w_tagid(s + i, j - i);
            if (tg) c->tag = (short)tg; else { c->tag = -1; c->tn = s + i; c->tnl = j - i; }
            i = j;
        } else return 0;
    }
    return 1;
}
static int w_spec(const struct wsc *c) {
    int ids = c->idl ? 1 : 0, cl = c->ncls + c->nattr + c->nncls, tg = c->tag ? 1 : 0;
    for (int b = 1; b < 32768; b <<= 1) if (c->ps & b) cl++;
    return (ids << 14) | (w_min(cl, 127) << 7) | tg;
}
/* parse a full complex selector into wsc_[]; returns number of compounds (0 = unsupported) */
static int w_parse_selector(const char *s, int n, int *spec) {
    int i = 0, cnt = 0, first = wscn;
    char comb = 0;
    *spec = 0;
    while (n > 0 && w_isws(s[n - 1])) n--;
    while (i < n) {
        while (i < n && w_isws(s[i])) { i++; if (!comb) comb = ' '; }
        if (i >= n) break;
        if (s[i] == '>' || s[i] == '+' || s[i] == '~') { comb = s[i++]; continue; }
        int j = i, br = 0, pr = 0;
        while (j < n && (br || pr || (!w_isws(s[j]) && s[j] != '>' && s[j] != '+' && s[j] != '~'))) {
            if (s[j] == '[') br++; else if (s[j] == ']') br--; else if (s[j] == '(') pr++; else if (s[j] == ')') pr--;
            j++;
        }
        if (wscn >= WSC_MAX) { wscn = first; return 0; }
        struct wsc *c = &wsc_[wscn];
        if (!w_parse_compound(s + i, j - i, c)) { wscn = first; return 0; }
        c->comb = cnt ? (u8)(comb ? comb : ' ') : 0;
        *spec += w_spec(c);
        wscn++; cnt++; comb = 0; i = j;
    }
    return cnt;
}

static int w_hastok(const char *a, int al, const char *t, int tl) {
    int i = 0;
    while (i < al) {
        while (i < al && w_isws(a[i])) i++;
        int st = i; while (i < al && !w_isws(a[i])) i++;
        if (i - st == tl && !w_ncmp(a + st, t, tl)) return 1;
    }
    return 0;
}
static int w_elidx(int n, int *total, int sametag) {              /* 1-based index among element siblings; total */
    int idx = 0, tot = 0, p = wn[n].par;
    if (p < 0) { if (total) *total = 1; return 1; }
    for (int c = wn[p].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (sametag && wn[c].tag != wn[n].tag) continue;
        tot++; if (c == n) idx = tot;
    }
    if (total) *total = tot;
    return idx;
}
static int w_in_chain(int anc, int n) { for (; n >= 0; n = wn[n].par) if (n == anc) return 1; return 0; }
static int w_matches_c(const struct wsc *c, int n) {
    struct wn *e = &wn[n];
    if (c->tag > 0 && e->tag != c->tag) return 0;
    if (c->tag == -1 && !(e->tag == T_UNK && e->nl == c->tnl && !w_ncmp(wp + e->no, c->tn, c->tnl))) return 0;
    if (c->idl) { int l; const char *a = w_at(n, "id", &l); if (!a || l != c->idl || w_ncmp(a, c->id, l)) return 0; }
    if (c->ncls || c->nncls) {
        int l; const char *a = w_at(n, "class", &l);
        for (int k = 0; k < c->ncls; k++) if (!a || !w_hastok(a, l, c->cls[k], c->clsl[k])) return 0;
        for (int k = 0; k < c->nncls; k++) if (a && w_hastok(a, l, c->ncl[k], c->nclsl[k])) return 0;
    }
    for (int k = 0; k < c->nattr; k++) {
        char nb[24]; int nl = c->at[k].nl; if (nl > 23) nl = 23;
        for (int q = 0; q < nl; q++) nb[q] = (char)w_lc((u8)c->at[k].n[q]);
        nb[nl] = 0;
        int l; const char *a = w_at(n, nb, &l);
        if (!a) return 0;
        const char *v = c->at[k].v; int vl = c->at[k].vl;
        switch (c->at[k].op) {
        case 1: if (l != vl || w_ncmp(a, v, vl)) return 0; break;
        case 2: if (!w_hastok(a, l, v, vl)) return 0; break;
        case 3: if (l < vl || w_ncmp(a, v, vl)) return 0; break;
        case 4: if (l < vl || w_ncmp(a + l - vl, v, vl)) return 0; break;
        case 5: { int f = 0; for (int q = 0; q + vl <= l; q++) if (!w_ncmp(a + q, v, vl)) { f = 1; break; } if (!f) return 0; } break;
        case 6: if (l < vl || w_ncmp(a, v, vl) || (l > vl && a[vl] != '-')) return 0; break;
        }
    }
    u16 ps = c->ps, nps = c->nps;
    if (ps | nps) {
        for (int pass = 0; pass < 2; pass++) {
            u16 m = pass ? nps : ps;
            for (u16 b = 1; b && b <= 16384; b <<= 1) {
                if (!(m & b)) continue;
                int ok = 0;
                switch (b) {
                case PS_HOVER: ok = w_hov >= 0 && w_in_chain(n, w_hov); break;
                case PS_FOCUS: ok = n == w_foc; break;
                case PS_FOCUSW: ok = w_foc >= 0 && w_in_chain(n, w_foc); break;
                case PS_ACTIVE: ok = w_act >= 0 && w_in_chain(n, w_act); break;
                case PS_FIRST: ok = w_elidx(n, 0, 0) == 1; break;
                case PS_LAST: { int t; ok = w_elidx(n, &t, 0) == t; } break;
                case PS_ONLY: { int t; w_elidx(n, &t, 0); ok = t == 1; } break;
                case PS_CHECKED: ok = (e->fl & WF_CHECKED) != 0; break;
                case PS_DISABLED: ok = (e->fl & WF_DISABLED) != 0 || w_has(n, "disabled"); break;
                case PS_ENABLED: ok = !((e->fl & WF_DISABLED) || w_has(n, "disabled")); break;
                case PS_EMPTY: ok = e->fc < 0; break;
                case PS_ROOT: ok = n == w_html; break;
                case PS_LINK: ok = e->tag == T_a && w_has(n, "href"); break;
                case PS_NTH: {
                    int tot, idx = w_elidx(n, &tot, 0);
                    if (ps & PS_NTHLAST) idx = tot - idx + 1;
                    int a = c->na, b2 = c->nb;
                    if (a == 0) ok = idx == b2;
                    else { int d = idx - b2; ok = (d % a == 0) && (d / a >= 0); }
                } break;
                }
                if (pass == 0 && !ok) return 0;
                if (pass == 1 && ok) return 0;
            }
        }
    }
    return 1;
}
static int w_match_chain(int sci, int first, int n) {
    if (!w_matches_c(&wsc_[sci], n)) return 0;
    if (sci == first) return 1;
    int comb = wsc_[sci].comb, p;
    switch (comb) {
    case '>': p = wn[n].par; return p >= 0 && wn[p].ty == 1 && w_match_chain(sci - 1, first, p);
    case '+': for (p = wn[n].pv; p >= 0; p = wn[p].pv) if (wn[p].ty == 1) return w_match_chain(sci - 1, first, p); return 0;
    case '~': for (p = wn[n].pv; p >= 0; p = wn[p].pv) if (wn[p].ty == 1 && w_match_chain(sci - 1, first, p)) return 1; return 0;
    default:  for (p = wn[n].par; p >= 0 && wn[p].ty == 1; p = wn[p].par) if (w_match_chain(sci - 1, first, p)) return 1; return 0;
    }
}

/* ---------- stylesheet parsing ---------- */
static int w_parse_decls(const char *s, int n, struct wdecl *out, int max) {
    int k = 0, i = 0;
    while (i < n && k < max) {
        int st = i, depth = 0; char q = 0;
        while (i < n) {
            char c = s[i];
            if (q) { if (c == q) q = 0; }
            else if (c == '"' || c == '\'') q = c;
            else if (c == '(') depth++;
            else if (c == ')') { if (depth) depth--; }
            else if (c == ';' && !depth) break;
            i++;
        }
        int en = i; i++;
        int col = st; while (col < en && s[col] != ':') col++;
        if (col >= en) continue;
        int ns = st, ne = col;
        while (ns < ne && w_isws(s[ns])) ns++;
        while (ne > ns && w_isws(s[ne - 1])) ne--;
        int prop = w_propid(s + ns, ne - ns);
        if (!prop) continue;
        int vs = col + 1, ve = en;
        while (vs < ve && w_isws(s[vs])) vs++;
        while (ve > vs && w_isws(s[ve - 1])) ve--;
        int imp = 0;
        if (ve - vs >= 10) {
            int e = ve; while (e > vs && w_isws(s[e - 1])) e--;
            if (w_ceq(s + e - 9, 9, "important")) {
                int b = e - 9; while (b > vs && w_isws(s[b - 1])) b--;
                if (b > vs && s[b - 1] == '!') { imp = 1; ve = b - 1; while (ve > vs && w_isws(s[ve - 1])) ve--; }
            }
        }
        out[k].prop = (u8)prop; out[k].imp = (u8)imp; out[k].v = s + vs; out[k].vl = ve - vs; k++;
    }
    return k;
}
static int w_media_ok(const char *c, int n) {
    const char *g[6]; int gl[6];
    int ng = w_split_commas(c, n, g, gl, 6);
    for (int k = 0; k < ng; k++) {
        int ok = 1;
        for (int i = 0; i < gl[k]; i++) {
            if (g[k][i] != '(') { if (w_ci_find(g[k] + i, gl[k] - i, 0, "print") == 0) ok = 0; continue; }
            int e = i; while (e < gl[k] && g[k][e] != ')') e++;
            const char *f = g[k] + i + 1; int fl = e - i - 1;
            int u = 0, num = 0, colon = 0; while (colon < fl && f[colon] != ':') colon++;
            if (colon < fl) { int ok2; num = w_length(f + colon + 1, fl - colon - 1, 16, &ok2); (void)u; if (!ok2) num = -1; }
            if (w_ci_find(f, fl, 0, "max-width") == 0) { if (!(w_vw <= num)) ok = 0; }
            else if (w_ci_find(f, fl, 0, "min-width") == 0) { if (!(w_vw >= num)) ok = 0; }
            else if (w_ci_find(f, fl, 0, "max-height") == 0) { if (!(w_vh <= num)) ok = 0; }
            else if (w_ci_find(f, fl, 0, "min-height") == 0) { if (!(w_vh >= num)) ok = 0; }
            else if (w_ci_find(f, fl, 0, "prefers-color-scheme") == 0 && w_ci_find(f, fl, 0, "dark") > 0) ok = 0;
            else if (w_ci_find(f, fl, 0, "prefers-reduced-motion") == 0 && w_ci_find(f, fl, 0, "reduce") > 0) ok = 0;
            else if (w_ci_find(f, fl, 0, "hover") == 0 && w_ci_find(f, fl, 0, "none") > 0) ok = 0;
            i = e;
        }
        if (ok) return 1;
    }
    return 0;
}
static int w_skip_block(const char *s, int n, int i) {            /* i at '{' ; returns index after matching '}' */
    int d = 0; char q = 0;
    for (; i < n; i++) {
        char c = s[i];
        if (q) { if (c == q) q = 0; continue; }
        if (c == '"' || c == '\'') q = c;
        else if (c == '{') d++;
        else if (c == '}') { d--; if (d <= 0) return i + 1; }
    }
    return n;
}
static void w_css_parse(const char *s, int n, int media_ok) {
    int i = 0;
    while (i < n) {
        while (i < n && w_isws(s[i])) i++;
        if (i + 1 < n && s[i] == '/' && s[i + 1] == '*') { int e = w_ci_find(s, n, i + 2, "*/"); i = e < 0 ? n : e + 2; continue; }
        if (i + 3 < n && s[i] == '<' && s[i + 1] == '!') { i += 4; continue; }
        if (i + 2 < n && s[i] == '-' && s[i + 1] == '-' && s[i + 2] == '>') { i += 3; continue; }
        if (i >= n) break;
        if (s[i] == '@') {
            int j = i + 1; while (j < n && (w_isal(s[j]) || s[j] == '-')) j++;
            const char *nm = s + i + 1; int nl = j - i - 1;
            int b = j; while (b < n && s[b] != '{' && s[b] != ';') b++;
            if (b >= n) break;
            if (s[b] == ';') { i = b + 1; continue; }
            int e = w_skip_block(s, n, b);
            if (w_ceq(nm, nl, "media")) w_css_parse(s + b + 1, e - b - 2 > 0 ? e - b - 2 : 0, media_ok && w_media_ok(s + j, b - j));
            else if (w_ceq(nm, nl, "supports")) w_css_parse(s + b + 1, e - b - 2 > 0 ? e - b - 2 : 0, media_ok);
            i = e; continue;
        }
        int b = i; char q = 0;
        while (b < n && (s[b] != '{' || q)) { if (q) { if (s[b] == q) q = 0; } else if (s[b] == '"' || s[b] == '\'') q = s[b]; b++; }
        if (b >= n) break;
        int e = w_skip_block(s, n, b);
        int bodyn = e - b - 2; if (bodyn < 0) bodyn = 0;
        if (media_ok && wden < WD_MAX - 40) {
            int d0 = wden;
            int nd = w_parse_decls(s + b + 1, bodyn, &wde[wden], WD_MAX - wden);
            wden += nd;
            const char *sl[24]; int sll[24];
            int ns = w_split_commas(s + i, b - i, sl, sll, 24);
            for (int k = 0; k < ns; k++) {
                if (wrun >= WR_MAX) break;
                int spec, sc0 = wscn;
                int nc = w_parse_selector(sl[k], sll[k], &spec);
                if (!nc) continue;
                struct wrule *r = &wru[wrun++];
                r->sc0 = sc0; r->nsc = (short)nc; r->spec = spec; r->d0 = d0; r->nd = (short)nd;
            }
        }
        i = e;
    }
}
static void w_css_reset(void) { wscn = wrun = wden = 0; w_has_hover_rules = 0; }
/* add a stylesheet; the text is copied into the pool so pointers stay valid */
static void w_css_add(const char *s, int n) {
    int o = w_pool_add(s, n);
    if (o < 0) return;
    w_css_parse(wp + o, n, 1);
}

/* ---------- user agent stylesheet ---------- */
static const char w_ua_css[] =
"html,body,div,p,h1,h2,h3,h4,h5,h6,ul,ol,dl,dt,dd,form,fieldset,legend,pre,blockquote,nav,header,footer,section,article,aside,main,"
"figure,figcaption,address,center,hgroup,details,summary,menu,dir,anon{display:block}"
"head,title,style,script,link,meta,base,noscript,template,svg,option,optgroup,col,colgroup,source,area,track,param{display:none}"
"li{display:list-item}table{display:table}thead,tbody,tfoot{display:table-row-group}tr{display:table-row}td,th{display:table-cell}"
"caption{display:table-caption;text-align:center}"
"input,button,select,textarea,img,canvas,video,iframe,audio,object,embed,meter,progress{display:inline-block}"
"input[type=hidden]{display:none}"
"body{margin:8px}"
"h1{font-size:32px;font-weight:bold;margin:21px 0}h2{font-size:24px;font-weight:bold;margin:20px 0}"
"h3{font-size:19px;font-weight:bold;margin:19px 0}h4{font-size:16px;font-weight:bold;margin:21px 0}"
"h5{font-size:13px;font-weight:bold;margin:22px 0}h6{font-size:11px;font-weight:bold;margin:25px 0}"
"p,dl,pre,figure{margin:16px 0}blockquote{margin:16px 40px}ul,ol,menu,dir{margin:16px 0;padding-left:40px}"
"ul ul,ul ol,ol ul,ol ol{margin:0}dd{margin-left:40px}figure{margin:16px 40px}"
"pre{white-space:pre}ol{list-style-type:decimal}ul ul{list-style-type:circle}ul ul ul{list-style-type:square}"
"b,strong,th{font-weight:bold}i,em,cite,dfn,var,address{font-style:italic}u,ins{text-decoration:underline}"
"s,strike,del{text-decoration:line-through}a:link{color:#0000ee;text-decoration:underline}"
"small{font-size:13px}big{font-size:19px}sub,sup{font-size:12px}mark{background-color:#ffff00}"
"hr{display:block;margin:8px 0;border-top:1px solid #9a9a9a;border-bottom:1px solid #ffffff;height:0}"
"center{text-align:center}"
"table{border-spacing:2px;box-sizing:border-box}td,th{padding:1px;vertical-align:middle}th{text-align:center}"
"fieldset{border:1px solid #c0c0c0;margin:0 2px;padding:6px 12px}legend{padding:0 2px}summary{font-weight:bold}"
"button,input[type=submit],input[type=button],input[type=reset]{background:#efefef;border:1px solid #767676;border-radius:3px;"
"padding:3px 10px;color:#000000;font-size:13px;text-align:center}"
"button:hover,input[type=submit]:hover,input[type=button]:hover,input[type=reset]:hover{background:#e5f1fb;border-color:#0078d4}"
"button:active,input[type=submit]:active,input[type=button]:active,input[type=reset]:active{background:#cce4f7;border-color:#005499}"
"input,textarea,select{background:#ffffff;border:1px solid #767676;border-radius:2px;padding:2px 4px;font-size:13px;color:#000000;text-align:left}"
"select{padding:2px 22px 2px 4px}textarea{padding:3px 4px;white-space:pre-wrap}"
"input[type=checkbox],input[type=radio]{padding:0;border:0;background:none}"
"input:focus,textarea:focus,select:focus{border-color:#0078d4}"
"input:hover,textarea:hover,select:hover{border-color:#4f4f4f}"
"input[type=checkbox]:hover,input[type=radio]:hover{border:0}"
"button:disabled,input:disabled,select:disabled,textarea:disabled{color:#8a8a8a;background:#f0f0f0;border-color:#c8c8c8}"
"progress,meter{width:160px;height:14px}"
"img{vertical-align:baseline}iframe,canvas,video,audio,object,embed{background:#e8e8e8;border:1px solid #b0b0b0}";

/* ---------- applying declarations ---------- */
static void w_style_init(struct wst *s, const struct wst *par) {
    w_zero(s, (int)sizeof(*s));
    s->color = 0xFF000000u; s->fs = 16; s->lh = -125; s->disp = D_INLINE;
    s->width = s->height = s->maxw = s->maxh = s->basis = WLAUTO;
    s->top = s->left = s->right = s->bottom = WLAUTO;
    s->shrink = 1000; s->bg = 0; s->bg2 = 0;
    for (int k = 0; k < 4; k++) s->bc[k] = WCUR;
    s->shc = 0x66000000u;
    if (par) {
        s->color = par->color; s->fs = par->fs; s->lh = par->lh; s->bold = par->bold; s->it = par->it; s->ul = par->ul; s->st = par->st;
        s->ta = par->ta; s->ws = par->ws; s->vis = par->vis; s->lst = par->lst; s->up = par->up; s->cur = par->cur;
    }
}
static int w_kw(const char *v, int vl, const char *const *list) {  /* index of keyword or -1 */
    for (int i = 0; list[i]; i++) if (w_ceq(v, vl, list[i])) return i;
    return -1;
}
static int w_len_prop(const char *v, int vl, int fs) {              /* length where WLAUTO means invalid/auto */
    int ok; int r = w_length(v, vl, fs, &ok);
    return ok ? r : WLAUTO - 1;
}
static void w_side4(const char *v, int vl, int fs, int *out, int allow_auto) {
    int pos = 0, k = 0, val[4]; const char *t; int tl;
    while (k < 4 && w_tok(v, vl, &pos, &t, &tl)) { int x = w_len_prop(t, tl, fs); if (x == WLAUTO - 1) return; if (x == WLAUTO && !allow_auto) x = 0; val[k++] = x; }
    if (!k) return;
    if (k == 1) val[1] = val[2] = val[3] = val[0];
    else if (k == 2) { val[2] = val[0]; val[3] = val[1]; }
    else if (k == 3) val[3] = val[1];
    for (int i = 0; i < 4; i++) out[i] = val[i];
}
static int w_bstyle(const char *t, int tl) {
    static const char *const l[] = { "none", "solid", "dashed", "dotted", "double", "groove", "ridge", "inset", "outset", "hidden", 0 };
    int k = w_kw(t, tl, l);
    if (k < 0) return -1;
    if (k == 0 || k == 9) return 0;
    if (k >= 5) return 1;
    return k;
}
static int w_bwidth(const char *t, int tl, int fs) {
    if (w_ceq(t, tl, "thin")) return 1;
    if (w_ceq(t, tl, "medium")) return 3;
    if (w_ceq(t, tl, "thick")) return 5;
    int ok; int r = w_length(t, tl, fs, &ok);
    if (!ok || r == WLAUTO || r >= WPCT) return -1;
    return r < 0 ? 0 : r;
}
static int w_parse_color_tok(const char *t, int tl, u32 *c) {
    if (w_ceq(t, tl, "currentcolor")) { *c = WCUR; return 1; }
    return w_color(t, tl, c);
}
static void w_border_sh(struct wst *s, int sides, const char *v, int vl) {
    int pos = 0; const char *t; int tl; int bw = -1, bs = -1; u32 col = WCUR; int hascol = 0;
    while (w_tok(v, vl, &pos, &t, &tl)) {
        int x;
        if ((x = w_bstyle(t, tl)) >= 0) bs = x;
        else if ((x = w_bwidth(t, tl, s->fs)) >= 0) bw = x;
        else { u32 c; if (w_parse_color_tok(t, tl, &c)) { col = c; hascol = 1; } }
    }
    if (bs < 0 && bw >= 0) bs = 1;
    if (bs < 0 && hascol) bs = 1;
    if (bw < 0) bw = 3;
    for (int k = 0; k < 4; k++) if (sides & (1 << k)) { s->bs[k] = (u8)bs; s->bw[k] = bs ? bw : 0; s->bc[k] = col; if (bs < 0) s->bs[k] = 0; }
}
static void w_parse_gradient(struct wst *s, const char *v, int vl) {
    const char *a[12]; int al[12];
    int op = 0; while (op < vl && v[op] != '(') op++;
    int cl = vl - op - 1; if (cl > 0 && v[vl - 1] == ')') cl--;
    int n = w_split_commas(v + op + 1, cl, a, al, 12);
    int dir = 0, rev = 0, first = 0;
    if (n >= 1) {
        const char *d = a[0]; int dl = al[0];
        if (w_ci_find(d, dl, 0, "to ") >= 0 || w_ci_find(d, dl, 0, "deg") >= 0) {
            first = 1;
            if (w_ci_find(d, dl, 0, "right") >= 0) dir = 1;
            else if (w_ci_find(d, dl, 0, "left") >= 0) { dir = 1; rev = 1; }
            else if (w_ci_find(d, dl, 0, "top") >= 0) rev = 1;
            else if (w_ci_find(d, dl, 0, "deg") >= 0) { int v2 = w_num(d, dl, 0) / 1000; v2 = ((v2 % 360) + 360) % 360; if (v2 == 90 || v2 == 270) dir = 1; if (v2 == 270 || (v2 > 180 && v2 < 360 && v2 != 90)) rev = 1; if (v2 == 0) rev = 1; }
        }
    }
    u32 c1 = 0, c2 = 0; int have = 0;
    for (int k = first; k < n; k++) {
        u32 c; const char *t = a[k]; int tl = al[k];
        int ok = w_color(t, tl, &c);
        if (!ok) { int e = tl; while (e > 0 && w_isws(t[e - 1])) e--; int sp = e; while (sp > 0 && !w_isws(t[sp - 1])) sp--; ok = w_color(t, sp, &c); }
        if (!ok) continue;
        if (!have) c1 = c; c2 = c; have = 1;
    }
    if (have) { if (rev) { u32 t = c1; c1 = c2; c2 = t; } s->bg = c1; s->bg2 = c2; s->gdir = (u8)(dir + 1); }
}
static void w_bg_sh(struct wst *s, const char *v, int vl, int only_color) {
    int pos = 0; const char *t; int tl;
    if (!only_color) { s->bg = 0; s->bg2 = 0; s->gdir = 0; s->bgu = 0; s->bgul = 0; }
    while (w_tok(v, vl, &pos, &t, &tl)) {
        u32 c;
        if (tl > 4 && w_ceq(t, 4, "url(")) {
            if (only_color) continue;
            int a = 4; while (a < tl && (w_isws(t[a]) || t[a] == '"' || t[a] == '\'')) a++;
            int e = tl - 1; while (e > a && (t[e] == ')' || t[e] == '"' || t[e] == '\'' || w_isws(t[e]))) e--;
            s->bgu = t + a; s->bgul = e - a + 1;
        } else if (tl > 16 && (w_ci_find(t, tl, 0, "linear-gradient(") == 0 || w_ci_find(t, tl, 0, "repeating-linear-gradient(") == 0)) {
            if (!only_color) w_parse_gradient(s, t, tl);
        } else if (w_parse_color_tok(t, tl, &c)) { s->bg = c; s->gdir = 0; }
    }
}
static void w_apply(struct wst *s, const struct wst *par, int prop, const char *v, int vl) {
    int fs = s->fs, x, ok; u32 c;
    if (vl <= 0) return;
    int inh = w_ceq(v, vl, "inherit");
    switch (prop) {
    case P_display: {
        static const char *const l[] = { "none", "block", "inline", "inline-block", "list-item", "table", "table-row", "table-cell",
            "table-row-group", "table-header-group", "table-footer-group", "table-caption", "flex", "inline-flex", "grid", "inline-grid", "contents", "flow-root", 0 };
        int k = w_kw(v, vl, l);
        if (k < 0) break;
        s->inner = 0;
        switch (k) {
        case 0: s->disp = D_NONE; break; case 1: case 17: s->disp = D_BLOCK; break; case 2: s->disp = D_INLINE; break;
        case 3: s->disp = D_IB; break; case 4: s->disp = D_LI; break; case 5: s->disp = D_TABLE; break; case 6: s->disp = D_TR; break;
        case 7: s->disp = D_TD; break; case 8: case 9: case 10: s->disp = D_ROWGROUP; break; case 11: s->disp = D_CAPTION; break;
        case 12: s->disp = D_BLOCK; s->inner = 1; break; case 13: s->disp = D_IB; s->inner = 1; break;
        case 14: s->disp = D_BLOCK; s->inner = 2; break; case 15: s->disp = D_IB; s->inner = 2; break; case 16: s->disp = D_CONTENTS; break;
        }
    } break;
    case P_color: if (inh && par) s->color = par->color; else if (w_parse_color_tok(v, vl, &c)) s->color = c == WCUR ? (par ? par->color : 0xFF000000u) : c; break;
    case P_background: w_bg_sh(s, v, vl, 0); break;
    case P_background_color: if (w_parse_color_tok(v, vl, &c)) { s->bg = c == WCUR ? s->color : c; s->gdir = 0; } break;
    case P_background_image: {
        s->bgu = 0; s->bgul = 0;
        if (w_ceq(v, vl, "none")) { if (s->gdir) { s->gdir = 0; s->bg = 0; } break; }
        w_bg_sh(s, v, vl, 0);
    } break;
    case P_font_size: {
        static const char *const l[] = { "xx-small", "x-small", "small", "medium", "large", "x-large", "xx-large", "smaller", "larger", 0 };
        static const int px[] = { 9, 10, 13, 16, 18, 24, 32, 0, 0 };
        int k = w_kw(v, vl, l);
        if (k >= 0) { s->fs = k == 7 ? (par ? w_max(8, par->fs * 5 / 6) : 13) : k == 8 ? (par ? par->fs * 6 / 5 : 19) : px[k]; break; }
        int pf = par ? par->fs : 16;
        x = w_length(v, vl, pf, &ok);
        if (!ok || x == WLAUTO) break;
        if (x >= WPCT) x = pf * (x - WPCT) / 1000;
        s->fs = w_max(4, w_min(x, 200));
    } break;
    case P_font_weight: {
        int u = 0, n2 = w_num(v, vl, &u);
        if (w_ceq(v, vl, "bold") || w_ceq(v, vl, "bolder")) s->bold = 1;
        else if (w_ceq(v, vl, "normal") || w_ceq(v, vl, "lighter")) s->bold = 0;
        else if (u) s->bold = n2 >= 600000;
        else if (inh && par) s->bold = par->bold;
    } break;
    case P_font_style: if (w_ceq(v, vl, "italic") || w_ceq(v, vl, "oblique")) s->it = 1; else if (w_ceq(v, vl, "normal")) s->it = 0; break;
    case P_font: {
        int pos = 0; const char *t; int tl;
        while (w_tok(v, vl, &pos, &t, &tl)) {
            if (w_ceq(t, tl, "bold") || w_ceq(t, tl, "700") || w_ceq(t, tl, "600") || w_ceq(t, tl, "800")) s->bold = 1;
            else if (w_ceq(t, tl, "italic")) s->it = 1;
            else if (w_isdig(t[0]) || t[0] == '.') {
                int sl = 0; while (sl < tl && t[sl] != '/') sl++;
                int pf = par ? par->fs : 16;
                x = w_length(t, sl, pf, &ok);
                if (ok && x != WLAUTO) { if (x >= WPCT) x = pf * (x - WPCT) / 1000; s->fs = w_max(4, w_min(x, 200)); }
                if (sl < tl) { x = w_length(t + sl + 1, tl - sl - 1, s->fs, &ok); if (ok) { if (x >= WPCT) x = s->fs * (x - WPCT) / 1000; if (x != WLAUTO && x >= 0) s->lh = x; } }
            }
        }
    } break;
    case P_text_align: {
        static const char *const l[] = { "left", "right", "center", "justify", "start", "end", 0 };
        int k = w_kw(v, vl, l);
        if (k >= 0) s->ta = (u8)(k == 4 ? 0 : k == 5 ? 1 : k == 3 ? 0 : k);
    } break;
    case P_text_decoration: case P_text_decoration_line:
        if (w_ceq(v, vl, "none")) { s->ul = 0; s->st = 0; }
        else { if (w_ci_find(v, vl, 0, "underline") >= 0) s->ul = 1; if (w_ci_find(v, vl, 0, "line-through") >= 0) s->st = 1; }
        break;
    case P_text_transform: { static const char *const l[] = { "none", "uppercase", "lowercase", "capitalize", 0 }; int k = w_kw(v, vl, l); if (k >= 0) s->up = (u8)k; } break;
    case P_line_height: {
        if (w_ceq(v, vl, "normal")) { s->lh = -125; break; }
        int u = 0; int n2 = w_num(v, vl, &u);
        if (u == vl) { s->lh = -(n2 / 10); if (s->lh > -10) s->lh = -10; break; }
        x = w_length(v, vl, s->fs, &ok);
        if (!ok || x == WLAUTO) break;
        if (x >= WPCT) x = s->fs * (x - WPCT) / 1000;
        s->lh = x < 0 ? 0 : x;
    } break;
    case P_white_space: { static const char *const l[] = { "normal", "nowrap", "pre", "pre-wrap", "pre-line", 0 }; int k = w_kw(v, vl, l); if (k >= 0) s->ws = (u8)k; } break;
    case P_margin: w_side4(v, vl, fs, s->m, 1); break;
    case P_padding: w_side4(v, vl, fs, s->p, 0); break;
    case P_margin_top: case P_margin_right: case P_margin_bottom: case P_margin_left:
        x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->m[prop - P_margin_top] = x; break;
    case P_padding_top: case P_padding_right: case P_padding_bottom: case P_padding_left:
        x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->p[prop - P_padding_top] = x == WLAUTO ? 0 : x; break;
    case P_border: w_border_sh(s, 15, v, vl); break;
    case P_border_top: w_border_sh(s, 1, v, vl); break;
    case P_border_right: w_border_sh(s, 2, v, vl); break;
    case P_border_bottom: w_border_sh(s, 4, v, vl); break;
    case P_border_left: w_border_sh(s, 8, v, vl); break;
    case P_border_width: { int pos = 0, k = 0, val[4]; const char *t; int tl;
        while (k < 4 && w_tok(v, vl, &pos, &t, &tl)) { x = w_bwidth(t, tl, fs); if (x < 0) return; val[k++] = x; }
        if (!k) break;
        if (k == 1) val[1] = val[2] = val[3] = val[0]; else if (k == 2) { val[2] = val[0]; val[3] = val[1]; } else if (k == 3) val[3] = val[1];
        for (int i = 0; i < 4; i++) s->bw[i] = val[i];
    } break;
    case P_border_color: { int pos = 0, k = 0; u32 val[4]; const char *t; int tl;
        while (k < 4 && w_tok(v, vl, &pos, &t, &tl)) { if (!w_parse_color_tok(t, tl, &c)) return; val[k++] = c; }
        if (!k) break;
        if (k == 1) val[1] = val[2] = val[3] = val[0]; else if (k == 2) { val[2] = val[0]; val[3] = val[1]; } else if (k == 3) val[3] = val[1];
        for (int i = 0; i < 4; i++) s->bc[i] = val[i];
    } break;
    case P_border_style: { int pos = 0, k = 0, val[4]; const char *t; int tl;
        while (k < 4 && w_tok(v, vl, &pos, &t, &tl)) { x = w_bstyle(t, tl); if (x < 0) return; val[k++] = x; }
        if (!k) break;
        if (k == 1) val[1] = val[2] = val[3] = val[0]; else if (k == 2) { val[2] = val[0]; val[3] = val[1]; } else if (k == 3) val[3] = val[1];
        for (int i = 0; i < 4; i++) { s->bs[i] = (u8)val[i]; if (!val[i]) s->bw[i] = 0; else if (!s->bw[i]) s->bw[i] = 3; }
    } break;
    case P_border_top_width: case P_border_right_width: case P_border_bottom_width: case P_border_left_width:
        x = w_bwidth(v, vl, fs); if (x >= 0) s->bw[prop - P_border_top_width] = x; break;
    case P_border_top_color: case P_border_right_color: case P_border_bottom_color: case P_border_left_color:
        if (w_parse_color_tok(v, vl, &c)) s->bc[prop - P_border_top_color] = c; break;
    case P_border_top_style: case P_border_right_style: case P_border_bottom_style: case P_border_left_style:
        x = w_bstyle(v, vl); if (x >= 0) { int k = prop - P_border_top_style; s->bs[k] = (u8)x; if (!x) s->bw[k] = 0; else if (!s->bw[k]) s->bw[k] = 3; } break;
    case P_border_radius: { int pos = 0; const char *t; int tl; if (w_tok(v, vl, &pos, &t, &tl)) { x = w_len_prop(t, tl, fs); if (x != WLAUTO - 1 && x != WLAUTO) s->rad = x >= WPCT ? 9999 : x; } } break;
    case P_width: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->width = x; break;
    case P_height: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->height = x; break;
    case P_min_width: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->minw = x == WLAUTO ? 0 : x; break;
    case P_min_height: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->minh = x == WLAUTO ? 0 : x; break;
    case P_max_width: if (w_ceq(v, vl, "none")) { s->maxw = WLAUTO; break; } x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->maxw = x; break;
    case P_max_height: if (w_ceq(v, vl, "none")) { s->maxh = WLAUTO; break; } x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->maxh = x; break;
    case P_box_sizing: s->bsz = w_ceq(v, vl, "border-box"); break;
    case P_flex: {
        int pos = 0, nn = 0; const char *t; int tl;
        if (w_ceq(v, vl, "none")) { s->grow = 0; s->shrink = 0; s->basis = WLAUTO; break; }
        if (w_ceq(v, vl, "auto")) { s->grow = 1000; s->shrink = 1000; s->basis = WLAUTO; break; }
        int g = 1000, sh = 1000, b = 0;
        while (w_tok(v, vl, &pos, &t, &tl)) {
            int u = 0; int nv = w_num(t, tl, &u);
            if (u == tl && u) { if (nn == 0) g = nv; else sh = nv; nn++; }
            else { x = w_len_prop(t, tl, fs); if (x != WLAUTO - 1) b = x; }
        }
        s->grow = g; s->shrink = sh; s->basis = b;
    } break;
    case P_flex_direction: { static const char *const l[] = { "row", "row-reverse", "column", "column-reverse", 0 }; int k = w_kw(v, vl, l); if (k >= 0) s->fdir = (u8)k; } break;
    case P_flex_wrap: s->wrap = !w_ceq(v, vl, "nowrap"); break;
    case P_flex_flow: { int pos = 0; const char *t; int tl; static const char *const l[] = { "row", "row-reverse", "column", "column-reverse", 0 };
        while (w_tok(v, vl, &pos, &t, &tl)) { int k = w_kw(t, tl, l); if (k >= 0) s->fdir = (u8)k; else if (w_ceq(t, tl, "wrap") || w_ceq(t, tl, "wrap-reverse")) s->wrap = 1; else if (w_ceq(t, tl, "nowrap")) s->wrap = 0; } } break;
    case P_flex_grow: { int u = 0; int nv = w_num(v, vl, &u); if (u) s->grow = nv; } break;
    case P_flex_shrink: { int u = 0; int nv = w_num(v, vl, &u); if (u) s->shrink = nv; } break;
    case P_flex_basis: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->basis = x; break;
    case P_order: { int u = 0; int nv = w_num(v, vl, &u); if (u) s->order = nv / 1000; } break;
    case P_justify_content: {
        static const char *const l[] = { "flex-start", "flex-end", "center", "space-between", "space-around", "space-evenly", "start", "end", "left", "right", "normal", "stretch", 0 };
        static const u8 m[] = { 0, 1, 2, 3, 4, 5, 0, 1, 0, 1, 0, 0 };
        int k = w_kw(v, vl, l); if (k >= 0) s->just = m[k];
    } break;
    case P_align_items: case P_align_self: case P_place_items: {
        static const char *const l[] = { "stretch", "flex-start", "flex-end", "center", "baseline", "start", "end", "normal", "auto", 0 };
        static const u8 m[] = { 0, 1, 2, 3, 4, 1, 2, 0, 0 };
        int pos = 0; const char *t; int tl; if (!w_tok(v, vl, &pos, &t, &tl)) break;
        int k = w_kw(t, tl, l); if (k < 0) break;
        if (prop == P_align_self) s->als = k == 8 ? 0 : (u8)(m[k] + 1); else s->ali = m[k];
    } break;
    case P_gap: case P_grid_gap: { int pos = 0; const char *t; int tl; int a = WLAUTO - 1, b2;
        if (w_tok(v, vl, &pos, &t, &tl)) a = w_len_prop(t, tl, fs);
        b2 = a; if (w_tok(v, vl, &pos, &t, &tl)) b2 = w_len_prop(t, tl, fs);
        if (a != WLAUTO - 1 && a != WLAUTO) s->rgap = a; if (b2 != WLAUTO - 1 && b2 != WLAUTO) s->cgap = b2; } break;
    case P_row_gap: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1 && x != WLAUTO) s->rgap = x; break;
    case P_column_gap: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1 && x != WLAUTO) s->cgap = x; break;
    case P_overflow: case P_overflow_x: case P_overflow_y: {
        int o = (w_ceq(v, vl, "hidden") || w_ceq(v, vl, "clip")) ? 1 : (w_ceq(v, vl, "auto") || w_ceq(v, vl, "scroll")) ? 2 : w_ceq(v, vl, "visible") ? 0 : -1;
        if (o >= 0) s->ovf = (u8)o;
    } break;
    case P_visibility: s->vis = !w_ceq(v, vl, "visible"); break;
    case P_position: { static const char *const l[] = { "static", "relative", "absolute", "fixed", "sticky", 0 }; int k = w_kw(v, vl, l); if (k >= 0) s->pos = (u8)k; } break;
    case P_top: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->top = x; break;
    case P_left: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->left = x; break;
    case P_right: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->right = x; break;
    case P_bottom: x = w_len_prop(v, vl, fs); if (x != WLAUTO - 1) s->bottom = x; break;
    case P_inset: { int pos = 0, k = 0, val[4]; const char *t; int tl; while (k < 4 && w_tok(v, vl, &pos, &t, &tl)) { x = w_len_prop(t, tl, fs); if (x == WLAUTO - 1) return; val[k++] = x; }
        if (!k) break; if (k == 1) val[1] = val[2] = val[3] = val[0]; else if (k == 2) { val[2] = val[0]; val[3] = val[1]; } else if (k == 3) val[3] = val[1];
        s->top = val[0]; s->right = val[1]; s->bottom = val[2]; s->left = val[3]; } break;
    case P_z_index: { int u = 0; int nv = w_num(v, vl, &u); if (u) s->zi = nv / 1000; } break;
    case P_float_: s->flt = w_ceq(v, vl, "left") ? 1 : w_ceq(v, vl, "right") ? 2 : 0; break;
    case P_list_style_type: case P_list_style: {
        static const char *const l[] = { "disc", "circle", "square", "decimal", "none", "lower-alpha", "upper-alpha", "lower-roman", "upper-roman", "lower-latin", "upper-latin", 0 };
        int pos = 0; const char *t; int tl;
        while (w_tok(v, vl, &pos, &t, &tl)) { int k = w_kw(t, tl, l); if (k >= 0) { s->lst = (u8)(k == 9 ? 5 : k == 10 ? 6 : k); break; } }
    } break;
    case P_vertical_align: { static const char *const l[] = { "baseline", "top", "middle", "bottom", "text-top", "text-bottom", "sub", "super", 0 }; int k = w_kw(v, vl, l);
        if (k >= 0) s->va = (u8)(k == 4 ? 1 : k == 5 ? 3 : k >= 6 ? 0 : k); } break;
    case P_box_shadow: {
        s->shx = s->shy = s->shb = 0; s->shc = 0;
        if (w_ceq(v, vl, "none") || w_ci_find(v, vl, 0, "inset") >= 0) break;
        const char *a[3]; int al[3]; int ns = w_split_commas(v, vl, a, al, 3);
        if (ns < 1) break;
        int pos = 0, k = 0, val[4] = { 0, 0, 0, 0 }; const char *t; int tl; u32 col = 0x55000000u;
        while (w_tok(a[0], al[0], &pos, &t, &tl)) { u32 cc; if (w_color(t, tl, &cc)) col = cc; else if (k < 4) { x = w_len_prop(t, tl, fs); if (x != WLAUTO - 1 && x != WLAUTO) val[k++] = x; } }
        s->shx = val[0]; s->shy = val[1]; s->shb = w_max(0, val[2]); s->shc = col;
        if (k && !s->shc) s->shc = 0;
    } break;
    case P_grid_template_columns: {
        int pos = 0; const char *t; int tl; int n2 = 0;
        s->gcols = 0;
        while (w_tok(v, vl, &pos, &t, &tl) && n2 < 8) {
            if (tl > 7 && w_ceq(t, 7, "repeat(")) {
                int cnt = w_num(t + 7, tl - 7, 0) / 1000; int cm = 7; while (cm < tl && t[cm] != ',') cm++;
                int ne = tl - 1; int tr = 0; const char *tt = t + cm + 1; int ttl = ne - cm - 1; int p2 = 0; const char *u; int ul;
                int one = 0x7fffffff;
                while (w_tok(tt, ttl, &p2, &u, &ul)) { int uu = 0; int nv = w_num(u, ul, &uu); if (uu && uu < ul && w_ceq(u + uu, ul - uu, "fr")) one = -nv; else if (w_ceq(u, ul, "auto")) one = -1000;
                    else { x = w_len_prop(u, ul, fs); one = x == WLAUTO - 1 ? -1000 : x; } tr = 1; }
                if (w_ceq(t + 7, 4, "auto")) cnt = 3;
                if (!tr) one = -1000;
                if (one == 0x7fffffff) one = -1000;
                for (int q = 0; q < cnt && n2 < 8; q++) s->gt[n2++] = one;
            } else {
                int uu = 0; int nv = w_num(t, tl, &uu);
                if (uu && uu < tl && w_ceq(t + uu, tl - uu, "fr")) s->gt[n2++] = -nv;
                else if (w_ceq(t, tl, "auto") || w_ceq(t, tl, "1fr")) s->gt[n2++] = -1000;
                else { x = w_len_prop(t, tl, fs); s->gt[n2++] = x == WLAUTO - 1 || x == WLAUTO ? -1000 : x; }
            }
        }
        s->gcols = n2;
    } break;
    default: break;
    }
}


/* ---------- presentational HTML attributes (bgcolor, width, align, border, cellpadding, font ...) ---------- */
static void w_attr_px(struct wst *s, const struct wst *par, int prop, const char *v, int vl) {
    char b[32]; if (vl > 28) vl = 28;
    for (int i = 0; i < vl; i++) b[i] = v[i];
    if (vl && w_isdig(b[vl - 1])) { b[vl++] = 'p'; b[vl++] = 'x'; }
    w_apply(s, par, prop, b, vl);
}
static int w_ancestor_tag(int n, int tag) { for (n = wn[n].par; n >= 0; n = wn[n].par) if (wn[n].tag == tag && wn[n].ty == 1) return n; return -1; }
static void w_present(int n, struct wst *s, const struct wst *par) {
    int l; const char *a; int tag = wn[n].tag;
    if ((a = w_at(n, "width", &l)) && (tag == T_img || tag == T_table || tag == T_td || tag == T_th || tag == T_col || tag == T_iframe || tag == T_canvas || tag == T_video || tag == T_hr || tag == T_embed || tag == T_object)) w_attr_px(s, par, P_width, a, l);
    if ((a = w_at(n, "height", &l)) && (tag == T_img || tag == T_table || tag == T_td || tag == T_th || tag == T_tr || tag == T_iframe || tag == T_canvas || tag == T_video)) w_attr_px(s, par, P_height, a, l);
    if ((a = w_at(n, "bgcolor", &l))) {
        u32 c; char b[16]; int bl = l > 14 ? 14 : l; for (int i = 0; i < bl; i++) b[i] = a[i];
        if (!w_color(b, bl, &c) && bl == 6) { b[0] = '#'; for (int i = 0; i < 6; i++) b[i + 1] = a[i]; if (w_color(b, 7, &c)) s->bg = c; } else if (w_color(b, bl, &c)) s->bg = c;
    }
    if (tag == T_body && (a = w_at(n, "text", &l))) { u32 c; char b[16]; int bl = l > 12 ? 12 : l; b[0] = '#'; for (int i = 0; i < bl; i++) b[i + 1] = a[i]; if (w_color(a, l, &c) || w_color(b, bl + 1, &c)) s->color = c; }
    if ((a = w_at(n, "align", &l)) && tag != T_img && tag != T_table) { if (w_ceq(a, l, "center")) s->ta = 2; else if (w_ceq(a, l, "right")) s->ta = 1; else if (w_ceq(a, l, "left")) s->ta = 0; }
    if ((a = w_at(n, "align", &l)) && tag == T_table && w_ceq(a, l, "center")) { s->m[1] = WLAUTO; s->m[3] = WLAUTO; }
    if ((a = w_at(n, "align", &l)) && tag == T_img) { if (w_ceq(a, l, "left")) s->flt = 1; else if (w_ceq(a, l, "right")) s->flt = 2; else if (w_ceq(a, l, "middle")) s->va = 2; }
    if ((a = w_at(n, "valign", &l))) { if (w_ceq(a, l, "top")) s->va = 1; else if (w_ceq(a, l, "middle")) s->va = 2; else if (w_ceq(a, l, "bottom")) s->va = 3; else if (w_ceq(a, l, "baseline")) s->va = 0; }
    if (tag == T_font) {
        if ((a = w_at(n, "color", &l))) { u32 c; char b[16]; int bl = l > 12 ? 12 : l; b[0] = '#'; for (int i = 0; i < bl; i++) b[i + 1] = a[i]; if (w_color(a, l, &c) || w_color(b, bl + 1, &c)) s->color = c; }
        if ((a = w_at(n, "size", &l))) {
            static const int px[8] = { 13, 10, 13, 16, 18, 24, 32, 48 };
            int v = w_atoi(a, l, 3); if (l && (a[0] == '+' || a[0] == '-')) v = 3 + v;
            if (v < 1) v = 1; if (v > 7) v = 7; s->fs = px[v];
        }
    }
    if (tag == T_table && (a = w_at(n, "border", &l))) {
        int b = w_atoi(a, l, 1); if (!l) b = 1;
        if (b > 0) for (int k = 0; k < 4; k++) { s->bw[k] = b; s->bs[k] = 1; s->bc[k] = 0xFF808080u; }
    }
    if (tag == T_td || tag == T_th) {
        int t = w_ancestor_tag(n, T_table);
        if (t >= 0) {
            if ((a = w_at(t, "border", &l)) && w_atoi(a, l, 1) + (l == 0) > 0) for (int k = 0; k < 4; k++) { s->bw[k] = 1; s->bs[k] = 1; s->bc[k] = 0xFF808080u; }
            int cp = 1; if ((a = w_at(t, "cellpadding", &l))) cp = w_atoi(a, l, 1);
            for (int k = 0; k < 4; k++) s->p[k] = cp;
        }
        if (w_has(n, "nowrap")) s->ws = 1;
    }
}

/* ---------- cascade ---------- */
static void w_apply_decl(struct wst *s, const struct wst *par, const struct wdecl *d, int pass) {
    if ((pass == 0) != (d->prop == P_font_size || d->prop == P_font)) return;
    w_apply(s, par, d->prop, d->v, d->vl);
}
#define WMAXM 160
static void w_cascade_el(int n) {
    struct wn *e = &wn[n];
    const struct wst *par = (e->par >= 0 && wn[e->par].ty == 1) ? &wn[e->par].s : 0;
    struct wst *s = &e->s;
    w_style_init(s, par);
    w_present(n, s, par);
    static u32 key[WMAXM]; static short mr[WMAXM];
    int nm = 0;
    for (int r = 0; r < wrun; r++) {
        struct wrule *ru = &wru[r];
        int last = ru->sc0 + ru->nsc - 1;
        if (!w_match_chain(last, ru->sc0, n)) continue;
        if (nm >= WMAXM) break;
        u32 k = ((u32)ru->spec << 12) | (u32)(r & 4095);
        int j = nm++;
        while (j > 0 && key[j - 1] > k) { key[j] = key[j - 1]; mr[j] = mr[j - 1]; j--; }
        key[j] = k; mr[j] = (short)r;
    }
    struct wdecl in[40]; int nin = 0;
    int sl; const char *st = w_at(n, "style", &sl);
    if (st) nin = w_parse_decls(st, sl, in, 40);
    /* presentational attributes (low priority: applied before rules would be ideal; kept simple) */
    for (int pass = 0; pass < 2; pass++)
        for (int imp = 0; imp < 2; imp++) {
            for (int k = 0; k < nm; k++) {
                struct wrule *ru = &wru[mr[k]];
                for (int d = 0; d < ru->nd; d++) if (wde[ru->d0 + d].imp == imp) w_apply_decl(s, par, &wde[ru->d0 + d], pass);
            }
            for (int d = 0; d < nin; d++) if (in[d].imp == imp) w_apply_decl(s, par, &in[d], pass);
        }
    if (w_at(n, "hidden", 0)) s->disp = D_NONE;
    /* post-process */
    for (int k = 0; k < 4; k++) {
        if (!s->bs[k]) s->bw[k] = 0;
        if (s->bc[k] == WCUR) s->bc[k] = s->color;
    }
    if (s->flt && (s->disp == D_BLOCK || s->disp == D_INLINE || s->disp == D_LI)) { s->disp = D_IB; }
    if (s->pos == POS_ABS || s->pos == POS_FIXED) { if (s->disp == D_INLINE || s->disp == D_IB) s->disp = D_BLOCK; }
    if (s->disp == D_CONTENTS) s->disp = D_BLOCK;
}
/* compute styles for the whole document (node order = document order, parents first) */
static void w_cascade_all(void) {
    for (int n = 0; n < wnn; n++) if (wn[n].ty == 1) w_cascade_el(n);
}
static void w_load_ua(void) { w_css_reset(); w_css_parse(w_ua_css, (int)sizeof(w_ua_css) - 1, 1); }

#endif
