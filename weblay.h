/* weblay.h - LeactWeb part 3: layout (block, inline, flex, grid-ish, table, absolute) */
#ifndef WEBLAY_H
#define WEBLAY_H

#define WFR_MAX 24000
struct wfr { short node; u8 kind; u8 pad; int x, y, w, h, toff, tlen; };   /* kind 0 text, 1 inline decoration, 255 dead */
static struct wfr wfr_[WFR_MAX];
static int wfn;
static int w_doc_h;

/* ---------- font metrics (8x8 bitmap font stretched) ---------- */
static int w_gh(int fs) { return fs < 12 ? 8 : fs < 16 ? 12 : fs; }
static int w_gw(int fs) { return fs < 20 ? 8 : fs / 2; }
static int w_lineh(const struct wst *s) {
    int gh = w_gh(s->fs);
    int l = s->lh < 0 ? s->fs * (-s->lh) / 100 : s->lh;
    return l < gh ? gh : l;
}
static int w_mar(int v, int cb) { return v == WLAUTO ? 0 : w_res(v, cb); }
static int w_collapse2(int a, int b) { if (a >= 0 && b >= 0) return a > b ? a : b; if (a < 0 && b < 0) return a < b ? a : b; return a + b; }
static int w_aint(int n, const char *name, int def) { int l; const char *a = w_at(n, name, &l); return a ? w_atoi(a, l, def) : def; }

/* ---------- replaced elements ---------- */
enum { R_NONE, R_IMG, R_TEXT, R_CHECK, R_BTN, R_AREA, R_SEL, R_BOX, R_RANGE, R_PROG };
static int w_input_type(int n) {                  /* 0 text 1 password 2 checkbox 3 radio 4 submit 5 button 6 reset 7 range 8 hidden 9 other-text 10 image 11 file */
    int l; const char *t = w_at(n, "type", &l);
    if (!t) return 0;
    if (w_ceq(t, l, "password")) return 1;
    if (w_ceq(t, l, "checkbox")) return 2;
    if (w_ceq(t, l, "radio")) return 3;
    if (w_ceq(t, l, "submit")) return 4;
    if (w_ceq(t, l, "button")) return 5;
    if (w_ceq(t, l, "reset")) return 6;
    if (w_ceq(t, l, "range")) return 7;
    if (w_ceq(t, l, "hidden")) return 8;
    if (w_ceq(t, l, "image")) return 10;
    if (w_ceq(t, l, "file")) return 11;
    return w_ceq(t, l, "text") ? 0 : 9;
}
static int w_replaced(int n) {
    switch (wn[n].tag) {
    case T_img: return R_IMG;
    case T_input: { int t = w_input_type(n); return t == 2 || t == 3 ? R_CHECK : t >= 4 && t <= 6 ? R_BTN : t == 7 ? R_RANGE : t == 10 ? R_IMG : R_TEXT; }
    case T_textarea: return R_AREA;
    case T_select: return R_SEL;
    case T_iframe: case T_canvas: case T_video: case T_audio: case T_object: case T_embed: return R_BOX;
    case T_progress: case T_meter: return R_PROG;
    }
    return R_NONE;
}
static int w_collect_text(int n, char *out, int max) {         /* concatenated, whitespace-collapsed descendant text */
    int len = 0, sp = 0;
    for (int c = wn[n].fc; c >= 0 && len < max - 1; c = wn[c].nx) {
        if (wn[c].ty == 2) {
            for (int i = 0; i < wn[c].nl && len < max - 1; i++) {
                char ch = wp[wn[c].no + i];
                if (w_isws(ch)) { sp = 1; continue; }
                if (sp && len) out[len++] = ' ';
                sp = 0; if (len < max - 1) out[len++] = ch;
            }
        } else if (wn[c].ty == 1) { char tmp[200]; int k = w_collect_text(c, tmp, 200); if (k) { if (sp && len) out[len++] = ' '; for (int i = 0; i < k && len < max - 1; i++) out[len++] = tmp[i]; sp = 0; } }
    }
    out[len] = 0;
    return len;
}
static int w_sel_count(int n) { int k = 0; for (int c = wn[n].fc; c >= 0; c = wn[c].nx) { if (wn[c].tag == T_option) k++; else if (wn[c].tag == T_optgroup) for (int d = wn[c].fc; d >= 0; d = wn[d].nx) if (wn[d].tag == T_option) k++; } return k; }
static int w_sel_opt(int n, int idx) {
    int k = 0;
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].tag == T_option) { if (k++ == idx) return c; }
        else if (wn[c].tag == T_optgroup) for (int d = wn[c].fc; d >= 0; d = wn[d].nx) if (wn[d].tag == T_option) { if (k++ == idx) return d; }
    }
    return -1;
}
static int w_sel_cur(int n) {                                     /* selected index */
    if (wn[n].ex > 0) return wn[n].ex - 1;
    int cnt = w_sel_count(n);
    for (int i = 0; i < cnt; i++) if (w_has(w_sel_opt(n, i), "selected")) return i;
    return 0;
}
static int w_rep_content(int n, int *cw, int *ch) {                /* intrinsic content size; returns kind */
    int k = w_replaced(n);
    struct wst *s = &wn[n].s;
    int gw = w_gw(s->fs), lh = w_lineh(s);
    *cw = 0; *ch = 0;
    switch (k) {
    case R_IMG: {
        int aw = w_aint(n, "width", -1), ah = w_aint(n, "height", -1);
        int iw = wn[n].cwid, ih = wn[n].chei;
        if (aw >= 0 && ah >= 0) { *cw = aw; *ch = ah; }
        else if (iw > 0 && ih > 0) {
            if (aw >= 0) { *cw = aw; *ch = ih * aw / iw; }
            else if (ah >= 0) { *ch = ah; *cw = iw * ah / ih; }
            else { *cw = iw; *ch = ih; }
        } else { char alt[64]; const char *a; int l; a = w_at(n, "alt", &l); (void)alt;
            *cw = aw >= 0 ? aw : (a && l ? l * gw + 8 : 24); *ch = ah >= 0 ? ah : (a && l ? lh + 6 : 24); }
    } break;
    case R_TEXT: { int sz = w_aint(n, "size", 20); if (sz < 1) sz = 20; *cw = sz * gw; *ch = lh; if (w_input_type(n) == 11) *cw = 24 * gw; } break;
    case R_CHECK: *cw = 13; *ch = 13; break;
    case R_BTN: { int l; const char *v = w_at(n, "value", &l); int t = w_input_type(n); if (!v) { v = t == 4 ? "Submit" : t == 6 ? "Reset" : ""; l = w_len(v); } *cw = l * gw; *ch = lh; } break;
    case R_AREA: *cw = w_aint(n, "cols", 20) * gw + 14; *ch = w_aint(n, "rows", 2) * lh; break;
    case R_SEL: { int cnt = w_sel_count(n), mx = 4; char b[120]; for (int i = 0; i < cnt; i++) { int o = w_sel_opt(n, i); int l = w_collect_text(o, b, 120); if (l > mx) mx = l; } *cw = mx * gw; *ch = lh; } break;
    case R_BOX: *cw = w_aint(n, "width", 300); *ch = w_aint(n, "height", 150); break;
    case R_RANGE: *cw = 129; *ch = 16; break;
    case R_PROG: *cw = 160; *ch = 14; break;
    }
    return k;
}

/* ---------- intrinsic widths ---------- */
static int w_bfc(int n) {
    struct wst *s = &wn[n].s;
    return s->inner || s->disp == D_IB || s->ovf || s->pos == POS_ABS || s->pos == POS_FIXED || s->disp == D_TABLE || s->disp == D_TD || s->flt || w_replaced(n);
}
static int w_extra_h(const struct wst *s) {
    int a = s->p[1] >= WPCT ? 0 : s->p[1], b = s->p[3] >= WPCT ? 0 : s->p[3];
    return a + b + s->bw[1] + s->bw[3];
}
static int w_mcw(int n, int mode);
static int w_outer_mc(int n, int mode) {
    struct wst *s = &wn[n].s;
    int ml = s->m[3] >= WPCT ? 0 : w_mar(s->m[3], 0), mr = s->m[1] >= WPCT ? 0 : w_mar(s->m[1], 0);
    return w_mcw(n, mode) + ml + mr;
}
static int w_text_mc(int t, int mode) {
    int par = wn[t].par; const struct wst *s = &wn[par].s;
    int gw = w_gw(s->fs), nl = wn[t].nl; const char *p = wp + wn[t].no;
    int best = 0, cur = 0, lead = 0, any = 0;
    if (s->ws >= 2) {                                              /* pre: longest line */
        for (int i = 0; i <= nl; i++) { if (i == nl || p[i] == '\n') { if (cur > best) best = cur; cur = 0; } else cur++; }
        return best * gw;
    }
    int tot = 0, word = 0, sp = 0;
    for (int i = 0; i < nl; i++) {
        if (w_isws(p[i])) { if (word) { if (word > best) best = word; word = 0; } sp = 1; if (!any) lead = 1; }
        else { if (sp && any) tot++; sp = 0; word++; tot++; any = 1; }
    }
    if (word > best) best = word;
    if (mode == 1) return best * gw;
    return (tot + (lead && any ? 1 : 0) + (sp && any ? 1 : 0)) * gw;
}
static int w_flow_mc(int n, int mode) {
    int best = 0, run = 0;
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty == 2) { int w = w_text_mc(c, mode); if (mode == 0) run += w; else if (w > best) best = w; continue; }
        if (wn[c].ty != 1) continue;
        struct wst *s = &wn[c].s;
        if (s->disp == D_NONE || s->pos == POS_ABS || s->pos == POS_FIXED) continue;
        if (wn[c].tag == T_br) { if (run > best) best = run; run = 0; continue; }
        if (s->disp == D_INLINE && !w_replaced(c)) {
            int w = w_flow_mc(c, mode) + w_extra_h(s) + w_mar(s->m[1] >= WPCT ? 0 : s->m[1], 0) + w_mar(s->m[3] >= WPCT ? 0 : s->m[3], 0);
            if (mode == 0) run += w; else if (w > best) best = w;
            continue;
        }
        int w = w_outer_mc(c, mode);
        if (s->disp == D_IB || w_replaced(c)) { if (mode == 0) run += w; else if (w > best) best = w; }
        else { if (run > best) best = run; run = 0; if (w > best) best = w; }
    }
    if (run > best) best = run;
    return best;
}
static int w_table_mc(int n, int mode);
static int w_mcw(int n, int mode) {
    struct wst *s = &wn[n].s;
    int ex = w_extra_h(s), w;
    if (s->width != WLAUTO && s->width < WPCT) { w = s->bsz ? s->width : s->width + ex; return w < ex ? ex : w; }
    int cw, ch;
    if (w_replaced(n)) { w_rep_content(n, &cw, &ch); w = cw + ex; }
    else if (s->disp == D_TABLE) w = w_table_mc(n, mode) + ex;
    else if (s->inner == 1) {
        int sum = 0, mx = 0, cnt = 0;
        int col = s->fdir >= 2;
        for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp == D_NONE || wn[c].s.pos == POS_ABS || wn[c].s.pos == POS_FIXED) continue;
            int iw = w_outer_mc(c, mode);
            if (wn[c].s.basis != WLAUTO && wn[c].s.basis < WPCT && mode == 0) iw = w_max(iw, wn[c].s.basis);
            sum += iw; if (iw > mx) mx = iw; cnt++;
        }
        if (col) w = mx + ex;
        else if (mode == 1 && s->wrap) w = mx + ex;
        else w = sum + (cnt > 1 ? (cnt - 1) * s->cgap : 0) + ex;
    } else if (s->inner == 2) {
        int mx = 0, cnt = 0;
        for (int c = wn[n].fc; c >= 0; c = wn[c].nx) { if (wn[c].ty != 1 || wn[c].s.disp == D_NONE) continue; int iw = w_outer_mc(c, mode); if (iw > mx) mx = iw; cnt++; }
        int cols = s->gcols ? s->gcols : 1;
        w = (mode == 1 ? mx : mx * w_min(cols, cnt ? cnt : 1) + (w_min(cols, cnt ? cnt : 1) - 1) * s->cgap) + ex;
    } else w = w_flow_mc(n, mode) + ex;
    if (s->maxw != WLAUTO && s->maxw < WPCT) { int m = s->bsz ? s->maxw : s->maxw + ex; if (w > m) w = m; }
    if (s->minw > 0 && s->minw < WPCT) { int m = s->bsz ? s->minw : s->minw + ex; if (w < m) w = m; }
    return w;
}

/* ---------- inline formatting context ---------- */
struct wli { u8 kind; short node; int x, w, asc, desc, goff, toff, tlen; };
static struct wli wl[1600];
static int wln;
struct wfc {
    int n, x0, w, y, pmb, ctop, first;
    int l0, nit, cx, sp, hc, nopen, open[10], ostart[10];
    int ta, sasc, sdesc, bset;
};
static struct wfr *w_frag(int node, int kind, int x, int y, int w, int h, int toff, int tlen) {
    if (wfn >= WFR_MAX) return 0;
    struct wfr *f = &wfr_[wfn++];
    f->node = (short)node; f->kind = (u8)kind; f->x = x; f->y = y; f->w = w; f->h = h; f->toff = toff; f->tlen = tlen;
    return f;
}
static int w_decorated(const struct wst *s) {
    return s->bg || s->gdir || s->bw[0] || s->bw[1] || s->bw[2] || s->bw[3];
}
static void w_shift(int n, int dx, int dy) {
    if (!dx && !dy) return;
    struct wn *e = &wn[n];
    e->x += dx; e->y += dy;
    for (int i = e->f0; i < e->f1; i++) { wfr_[i].x += dx; wfr_[i].y += dy; }
    for (int c = e->fc; c >= 0; c = wn[c].nx) if (wn[c].ty == 1) w_shift(c, dx, dy);
}
static void w_shift_kids(int n, int dx, int dy) {
    if (!dx && !dy) return;
    struct wn *e = &wn[n];
    for (int i = e->f0; i < e->f1; i++) { wfr_[i].x += dx; wfr_[i].y += dy; }
    for (int c = e->fc; c >= 0; c = wn[c].nx) if (wn[c].ty == 1) w_shift(c, dx, dy);
}
static void w_kill_frags(int n) { for (int i = wn[n].f0; i < wn[n].f1; i++) wfr_[i].kind = 255; }

static void w_box(int n, int x, int y, int cbw, int fw, int fh);

static void w_line_flush(struct wfc *c, int force) {
    if (c->nit == 0 && !force) return;
    int ext = c->cx;                                     /* close the visible segment of still-open decorated inlines */
    for (int k = 0; k < c->nopen; k++) {
        if (ext > c->ostart[k] && wln < 1590) {
            struct wli q = { 3, (short)c->open[k], c->ostart[k], ext - c->ostart[k], 0, 0, 0, 0, 0 };
            wl[wln++] = q; c->nit++;
        }
        c->ostart[k] = 0;
    }
    struct wli *it = &wl[c->l0];
    int asc = c->sasc, desc = c->sdesc, lw = 0;
    for (int i = 0; i < c->nit; i++) {
        if (it[i].kind <= 1) { if (it[i].asc > asc) asc = it[i].asc; if (it[i].desc > desc) desc = it[i].desc; }
        if (it[i].x + it[i].w > lw) lw = it[i].x + it[i].w;
    }
    int ox = 0;
    if (c->ta == 2) ox = (c->w - lw) / 2; else if (c->ta == 1) ox = c->w - lw;
    if (ox < 0) ox = 0;
    int base = c->y + asc;
    for (int i = 0; i < c->nit; i++) {
        struct wli *q = &it[i];
        int ax = c->x0 + ox + q->x;
        if (q->kind == 0) {
            w_frag(q->node, 0, ax, base - q->asc + q->goff, q->w, w_gh(wn[wn[q->node].par].s.fs), q->toff, q->tlen);
        } else if (q->kind == 1) {
            w_shift(q->node, ax, base - q->asc + q->goff);               /* trial layout was at 0,0 */
        } else if (q->kind == 3) {
            struct wst *s = &wn[q->node].s; int gh = w_gh(s->fs);
            w_frag(q->node, 1, ax, base - gh * 7 / 8 - s->p[0] - s->bw[0], q->w, gh + s->p[0] + s->p[2] + s->bw[0] + s->bw[2], 0, 0);
        }
    }
    if (!c->bset) { c->bset = 1; wn[c->n].base = base - wn[c->n].y; }
    c->y += asc + desc;
    c->nit = 0; wln = c->l0; c->cx = 0; c->sp = 0; c->hc = 0; c->pmb = 0; c->first = 0;
}
static void w_il_put(struct wfc *c, struct wli *it) {
    if (wln >= 1590) { w_line_flush(c, 0); }
    wl[wln++] = *it; c->nit++;
    if (it->kind <= 1) c->hc = 1;
}
static void w_il_text(struct wfc *c, int tn) {
    const struct wst *s = &wn[wn[tn].par].s;
    int gw = w_gw(s->fs), gh = w_gh(s->fs), L = w_lineh(s);
    int goff = (L - gh) / 2, asc = goff + gh * 7 / 8;
    int ws = s->ws, nl = wn[tn].nl, i = 0;
    const char *t = wp + wn[tn].no;
    int wrap = ws == 0 || ws == 3 || ws == 4;
    while (i < nl) {
        char ch = t[i];
        if (ws >= 2) {
            if (ch == '\n') { w_line_flush(c, 1); i++; continue; }
        } else if (w_isws(ch)) {
            if (ws == 4 && ch == '\n') { w_line_flush(c, 1); } else c->sp = 1;
            i++; continue;
        }
        int j = i;
        if (ws >= 2) { while (j < nl && t[j] != '\n') j++; } else { while (j < nl && !w_isws(t[j])) j++; }
        int len = j - i, off = i;
        i = j;
        for (;;) {
            int spw = (c->sp && c->hc && ws < 2) ? gw : 0;
            int w = len * gw;
            if (wrap && c->hc && c->cx + spw + w > c->w) { w_line_flush(c, 0); spw = 0; }
            if (wrap && c->cx + w > c->w && w > c->w) {
                int k = (c->w - c->cx) / gw; if (k < 1) k = 1;
                if (k < len) {
                    struct wli q = { 0, (short)tn, c->cx + spw, k * gw, asc, L - asc, goff, wn[tn].no + off, k };
                    w_il_put(c, &q); w_line_flush(c, 0); off += k; len -= k; continue;
                }
            }
            struct wli q = { 0, (short)tn, c->cx + spw, w, asc, L - asc, goff, wn[tn].no + off, len };
            w_il_put(c, &q);
            c->cx += spw + w; c->sp = 0;
            break;
        }
    }
}
static void w_walk(struct wfc *c, int k);

/* absolutely positioned queue */
struct wabs { int n, cb, sx, sy; };
static struct wabs wq[160];
static int wqn;
static int w_cb = -1;

static void w_il_atomic(struct wfc *c, int k) {
    struct wst *s = &wn[k].s;
    int ml = w_mar(s->m[3], c->w), mr = w_mar(s->m[1], c->w), mt = w_mar(s->m[0], c->w), mb = w_mar(s->m[2], c->w);
    int avail = c->w - ml - mr; if (avail < 0) avail = 0;
    int fw = -1;
    if (s->width == WLAUTO && !w_replaced(k)) { fw = w_mcw(k, 0); if (fw > avail) { int mn = w_mcw(k, 1); fw = w_max(mn, avail); } }
    int saved_flags = wn[k].fl;
    wn[k].fl |= 0x40;
    w_box(k, 0, 0, c->w, fw, -1);
    wn[k].fl = (u8)saved_flags;
    int ow = wn[k].w + ml + mr;
    int gw = w_gw(wn[c->n].s.fs);
    int spw = (c->sp && c->hc) ? gw : 0;
    if (c->hc && c->cx + spw + ow > c->w) { w_line_flush(c, 0); spw = 0; }
    int base = wn[k].base >= 0 ? wn[k].base : wn[k].h;
    if (s->va == 2) base = wn[k].h / 2 + s->fs / 4;
    struct wli q = { 1, (short)k, c->cx + spw, ow, mt + base, wn[k].h - base + mb, mt, 0, 0 };
    /* node was laid out at x = ml, y = 0 (margin box top-left = 0,0 with margin-left only) */
    w_il_put(c, &q);
    c->cx += spw + ow; c->sp = 0;
}
static void w_il_open(struct wfc *c, int k, int open) {
    struct wst *s = &wn[k].s;
    int l = open ? w_mar(s->m[3], c->w) + s->bw[3] + (s->p[3] >= WPCT ? 0 : s->p[3]) : w_mar(s->m[1], c->w) + s->bw[1] + (s->p[1] >= WPCT ? 0 : s->p[1]);
    int deco = w_decorated(s);
    if (open) {
        if (l && c->sp && c->hc) { c->cx += w_gw(s->fs); c->sp = 0; }
        if (deco && c->nopen < 10) { c->open[c->nopen] = k; c->ostart[c->nopen] = c->cx + w_mar(s->m[3], c->w); c->nopen++; }
        c->cx += l;
        return;
    }
    c->cx += l;
    if (deco) {
        for (int i = 0; i < c->nopen; i++) if (c->open[i] == k) {
            int st = c->ostart[i], en = c->cx - w_mar(s->m[1], c->w);
            if (en > st) { struct wli q = { 3, (short)k, st, en - st, 0, 0, 0, 0, 0 }; if (wln < 1590) { wl[wln++] = q; c->nit++; } }
            for (int j = i; j < c->nopen - 1; j++) { c->open[j] = c->open[j + 1]; c->ostart[j] = c->ostart[j + 1]; }
            c->nopen--; break;
        }
    }
}

/* ---------- block flow ---------- */
static int w_blocklevel(int k) {
    struct wst *s = &wn[k].s;
    if (s->disp == D_NONE || s->disp == D_INLINE || s->disp == D_IB) return 0;
    if (w_replaced(k)) return 1;
    return 1;
}
static int w_mte(int k, int cbw) {                               /* effective top margin incl. collapse-through to first child */
    struct wst *s = &wn[k].s;
    int m = w_mar(s->m[0], cbw);
    if (s->p[0] != 0 || s->bw[0] != 0 || w_bfc(k)) return m;
    for (int c = wn[k].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty == 2) { if (w_is_blank(c)) continue; return m; }
        if (wn[c].ty != 1) continue;
        struct wst *cs = &wn[c].s;
        if (cs->disp == D_NONE || cs->pos == POS_ABS || cs->pos == POS_FIXED) continue;
        if (!w_blocklevel(c) || cs->flt) return m;
        return w_collapse2(m, w_mte(c, cbw));
    }
    return m;
}
static void w_queue_abs(struct wfc *c, int k) {
    for (int i = 0; i < wqn; i++) if (wq[i].n == k) { wq[i].cb = w_cb; wq[i].sx = c->x0; wq[i].sy = c->y; return; }
    if (wqn < 160) { wq[wqn].n = k; wq[wqn].cb = w_cb; wq[wqn].sx = c->x0; wq[wqn].sy = c->y; wqn++; }
}
static void w_walk(struct wfc *c, int k) {
    struct wn *e = &wn[k];
    if (e->ty == 2) { w_il_text(c, k); return; }
    if (e->ty != 1) return;
    struct wst *s = &e->s;
    if (s->disp == D_NONE) return;
    if (s->pos == POS_ABS || s->pos == POS_FIXED) { w_queue_abs(c, k); return; }
    if (e->tag == T_br) { w_line_flush(c, 1); return; }
    if (s->disp == D_IB || (s->disp == D_INLINE && w_replaced(k))) { w_il_atomic(c, k); return; }
    if (s->disp == D_INLINE) {
        w_il_open(c, k, 1);
        for (int ch = e->fc; ch >= 0; ch = wn[ch].nx) w_walk(c, ch);
        w_il_open(c, k, 0);
        return;
    }
    /* block-level child */
    w_line_flush(c, 0);
    int mt = w_mte(k, c->w);
    int gap = (c->first && c->ctop) ? 0 : w_collapse2(c->pmb, mt);
    if (c->first && c->ctop) gap = 0;
    int y = c->y + gap;
    w_box(k, c->x0, y, c->w, -1, -1);
    c->y = e->y + e->h; c->pmb = e->mbe; c->first = 0;
    if (!c->bset) { c->bset = 1; wn[c->n].base = e->base >= 0 ? (e->y - wn[c->n].y) + e->base : -1; }
}
static void w_flow_children(struct wfc *c, int n) {
    for (int k = wn[n].fc; k >= 0; k = wn[k].nx) w_walk(c, k);
    w_line_flush(c, 0);
}

/* ---------- flexbox ---------- */
struct wfi { int n, base, hyp, size, minc, maxc, ml, mr, mt, mb, aml, amr, grow, shrink, frozen, line, cross, bl, mh; };
static struct wfi wfi_[1200];
static int wfin;

static int w_fitems(int n, int *out) {                            /* collect in-flow element children */
    int cnt = 0;
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        struct wst *s = &wn[c].s;
        if (s->disp == D_NONE) continue;
        if (s->pos == POS_ABS || s->pos == POS_FIXED) { struct wfc dummy; w_zero(&dummy, sizeof(dummy)); dummy.x0 = wn[n].x; dummy.y = wn[n].y; w_queue_abs(&dummy, c); continue; }
        out[cnt++] = c;
        if (cnt >= 200) break;
    }
    return cnt;
}
static int w_ext_h(const struct wst *s, int cb) { return w_res(s->p[1], cb) + w_res(s->p[3], cb) + s->bw[1] + s->bw[3]; }
static int w_ext_v(const struct wst *s, int cb) { return w_res(s->p[0], cb) + w_res(s->p[2], cb) + s->bw[0] + s->bw[2]; }

/* resolve flexible lengths for items [a,b) with available main size avail (excluding gaps already removed) */
static void w_flex_resolve(int a, int b, int avail) {
    for (int i = a; i < b; i++) { struct wfi *f = &wfi_[i]; f->frozen = 0; f->size = f->hyp; }
    for (int iter = 0; iter < 6; iter++) {
        int used = 0, totw = 0, nunf = 0;
        for (int i = a; i < b; i++) { struct wfi *f = &wfi_[i]; used += (f->frozen ? f->size : f->base) + f->ml + f->mr; }
        int rem = avail - used;
        for (int i = a; i < b; i++) if (!wfi_[i].frozen) { totw += rem > 0 ? wfi_[i].grow : ((wfi_[i].shrink + 50) / 100) * w_max(wfi_[i].base, 1); nunf++; }
        if (!nunf) break;
        if (totw == 0) { for (int i = a; i < b; i++) if (!wfi_[i].frozen) wfi_[i].size = wfi_[i].hyp; break; }
        int viol = 0;
        for (int i = a; i < b; i++) {
            struct wfi *f = &wfi_[i];
            if (f->frozen) continue;
            int w = rem > 0 ? f->grow : ((f->shrink + 50) / 100) * w_max(f->base, 1);
            int raw = f->base + rem * w / totw, t = raw;
            if (t > f->maxc) t = f->maxc;
            if (t < f->minc) t = f->minc;
            if (t < 0) t = 0;
            if (t != raw) { f->frozen = 1; viol = 1; }
            f->size = t;
        }
        if (!viol) break;
    }
}
static int w_item_align(const struct wst *cs, const struct wst *is) { return is->als ? is->als - 1 : cs->ali; }

static int w_flex(int n, int cx, int cy, int AW, int defh, int minhc) {
    struct wst *s = &wn[n].s;
    int items[200]; int cnt = w_fitems(n, items);
    int isrow = s->fdir < 2, rev = s->fdir & 1;
    int cgap = s->cgap, rgap = s->rgap;
    if (!cnt) return 0;
    /* stable sort by order */
    for (int i = 1; i < cnt; i++) { int v = items[i], j = i - 1; while (j >= 0 && wn[items[j]].s.order > wn[v].s.order) { items[j + 1] = items[j]; j--; } items[j + 1] = v; }
    int b0 = wfin;
    if (wfin + cnt >= 1190) return 0;
    wfin += cnt;
    for (int i = 0; i < cnt; i++) {
        struct wfi *f = &wfi_[b0 + i]; struct wst *is = &wn[items[i]].s;
        w_zero(f, sizeof(*f)); f->n = items[i];
        f->aml = is->m[3] == WLAUTO; f->amr = is->m[1] == WLAUTO;
        f->ml = w_mar(is->m[3], AW); f->mr = w_mar(is->m[1], AW); f->mt = w_mar(is->m[0], AW); f->mb = w_mar(is->m[2], AW);
        f->grow = is->grow; f->shrink = is->shrink;
    }
    int total_h = 0;
    if (isrow) {
        for (int i = 0; i < cnt; i++) {
            struct wfi *f = &wfi_[b0 + i]; int it = f->n; struct wst *is = &wn[it].s;
            int ext = w_ext_h(is, AW), base;
            if (is->basis != WLAUTO) { base = w_res(is->basis, AW); if (!is->bsz) base += ext; }
            else if (is->width != WLAUTO) { base = w_res(is->width, AW); if (!is->bsz) base += ext; }
            else base = w_mcw(it, 0);
            f->base = base;
            f->maxc = is->maxw == WLAUTO ? 0x3fffffff : (w_res(is->maxw, AW) + (is->bsz ? 0 : ext));
            f->minc = is->minw ? w_res(is->minw, AW) + (is->bsz ? 0 : ext) : 0;
            if (!is->minw && !is->ovf && is->width == WLAUTO) f->minc = w_mcw(it, 1);
            if (f->minc > f->maxc) f->minc = f->maxc;
            f->hyp = base < f->minc ? f->minc : base > f->maxc ? f->maxc : base;
            if (f->hyp < ext) f->hyp = ext;
        }
        /* split into lines */
        int lstart = b0, nlines = 0, lines[200], used = 0;
        for (int i = 0; i < cnt; i++) {
            struct wfi *f = &wfi_[b0 + i];
            int ow = f->hyp + f->ml + f->mr + (b0 + i > lstart ? cgap : 0);
            if (s->wrap && b0 + i > lstart && used + ow > AW) { lines[nlines++] = b0 + i; lstart = b0 + i; used = f->hyp + f->ml + f->mr; }
            else used += ow;
            f->line = nlines;
        }
        lines[nlines] = b0 + cnt;
        int ls = b0;
        int ypos = 0;
        for (int ln = 0; ln <= nlines; ln++) {
            int le = ln < nlines ? lines[ln] : b0 + cnt;
            int n_in = le - ls;
            w_flex_resolve(ls, le, AW - cgap * (n_in - 1));
            /* trial layout to get cross sizes */
            int cross = 0, maxbase = 0, maxbd = 0;
            for (int i = ls; i < le; i++) {
                struct wfi *f = &wfi_[i];
                wn[f->n].fl |= 0x40;
                w_box(f->n, 0, 0, AW, f->size, -1);
                int base = wn[f->n].base >= 0 ? wn[f->n].base : wn[f->n].h;
                f->bl = f->mt + base;
                f->cross = wn[f->n].h + f->mt + f->mb;
                if (f->cross > cross) cross = f->cross;
                if (f->bl > maxbase) maxbase = f->bl;
                if (f->cross - f->bl > maxbd) maxbd = f->cross - f->bl;
            }
            if (nlines == 0 && defh >= 0) cross = defh;
            else if (nlines == 0 && minhc > cross) cross = minhc;
            int hasbase = 0;
            for (int i = ls; i < le; i++) { struct wst *is = &wn[wfi_[i].n].s; if (w_item_align(s, is) == 4) hasbase = 1; }
            if (hasbase && maxbase + maxbd > cross) cross = maxbase + maxbd;
            /* main axis distribution */
            int sum = 0, autos = 0;
            for (int i = ls; i < le; i++) { sum += wfi_[i].size + wfi_[i].ml + wfi_[i].mr; autos += wfi_[i].aml + wfi_[i].amr; }
            sum += cgap * (n_in - 1);
            int free = AW - sum, off = 0, extra = 0, extra_rem = 0;
            if (free < 0) free = 0;
            if (autos) { extra = free / autos; extra_rem = free - extra * autos; }
            else switch (s->just) {
                case 1: off = free; break;
                case 2: off = free / 2; break;
                case 3: if (n_in > 1) { extra = free / (n_in - 1); extra_rem = free - extra * (n_in - 1); } break;
                case 4: extra = free / n_in; off = extra / 2; break;
                case 5: extra = free / (n_in + 1); off = extra; break;
                }
            int xpos = off;
            for (int i = ls; i < le; i++) {
                struct wfi *f = &wfi_[i]; int it = f->n; struct wst *is = &wn[it].s;
                int ml = f->ml, mr = f->mr;
                if (autos) { if (f->aml) { ml += extra + (extra_rem > 0 ? 1 : 0); if (extra_rem > 0) extra_rem--; } }
                int bx = xpos + ml;
                int al = w_item_align(s, is);
                int by;
                int avail_c = cross - f->mt - f->mb;
                if (al == 0) {                          /* stretch */
                    if (is->height == WLAUTO && wn[it].h + 0 < avail_c) {
                        int nh = avail_c;
                        if (is->maxh != WLAUTO && is->maxh < WPCT && nh > is->maxh + (is->bsz ? 0 : w_ext_v(is, AW))) nh = is->maxh + (is->bsz ? 0 : w_ext_v(is, AW));
                        if (is->inner) { w_kill_frags(it); wn[it].fl |= 0x40; w_box(it, 0, 0, AW, f->size, nh); } else wn[it].h = nh;
                    }
                    by = f->mt;
                } else if (al == 1) by = f->mt;
                else if (al == 2) by = cross - wn[it].h - f->mb;
                else if (al == 3) by = (cross - wn[it].h - f->mt - f->mb) / 2 + f->mt;
                else by = maxbase - (f->bl - f->mt) ;
                if (al == 4) by = maxbase - f->bl + f->mt;
                int fx = cx + (rev ? AW - (xpos + ml - 0) - (f->size) : bx);
                if (rev) fx = cx + AW - bx - f->size;
                w_shift(it, fx - wn[it].x, cy + ypos + by - wn[it].y);
                xpos += ml + f->size + mr + cgap;
                if (autos) { if (f->amr) { xpos += extra + (extra_rem > 0 ? 1 : 0); if (extra_rem > 0) extra_rem--; } }
                else if (s->just == 3 || s->just == 4 || s->just == 5) xpos += extra + (extra_rem > 0 && i == le - 1 ? 0 : 0);
            }
            if (s->just == 3 && !autos) { /* distribute remainder pixels not tracked; fine */ }
            ypos += cross + (ln < nlines ? rgap : 0);
            ls = le;
        }
        total_h = ypos;
    } else {
        /* column */
        int target = defh >= 0 ? defh : minhc;
        int sum = 0;
        for (int i = 0; i < cnt; i++) {
            struct wfi *f = &wfi_[b0 + i]; int it = f->n; struct wst *is = &wn[it].s;
            int al = w_item_align(s, is);
            int ext = w_ext_h(is, AW), bw;
            if (is->width != WLAUTO) { bw = w_res(is->width, AW); if (!is->bsz) bw += ext; }
            else if (al == 0) bw = AW - f->ml - f->mr;
            else bw = w_min(w_mcw(it, 0), AW - f->ml - f->mr);
            if (is->maxw != WLAUTO) { int m = w_res(is->maxw, AW) + (is->bsz ? 0 : ext); if (bw > m) bw = m; }
            if (is->minw) { int m = w_res(is->minw, AW) + (is->bsz ? 0 : ext); if (bw < m) bw = m; }
            f->mh = bw;
            wn[it].fl |= 0x40;
            w_box(it, 0, 0, AW, bw, -1);
            int hh = wn[it].h;
            int evh = w_ext_v(is, AW);
            if (is->basis != WLAUTO && is->basis < WPCT && !(is->basis == 0 && is->grow)) hh = is->basis + (is->bsz ? 0 : evh);
            f->base = hh; f->hyp = hh;
            f->minc = is->minh ? (is->minh + (is->bsz ? 0 : evh)) : 0;
            f->maxc = is->maxh == WLAUTO ? 0x3fffffff : (is->maxh >= WPCT ? 0x3fffffff : is->maxh + (is->bsz ? 0 : evh));
            if (f->hyp < f->minc) f->hyp = f->minc;
            f->size = f->hyp;
            f->ml = f->mt; f->mr = f->mb;                  /* for resolve: main-axis margins are top/bottom */
            sum += f->hyp + f->mt + f->mb;
        }
        sum += rgap * (cnt - 1);
        if (target > sum || (target >= 0 && target < sum && 0)) {
            /* distribute free space by grow (flex-basis:0 items use their content as minimum) */
            for (int i = 0; i < cnt; i++) { struct wfi *f = &wfi_[b0 + i]; struct wst *is = &wn[f->n].s; f->hyp = f->base < f->minc ? f->minc : f->base; if (is->basis == 0 && is->grow) { f->base = 0; f->hyp = w_max(0, f->minc); } }
            w_flex_resolve(b0, b0 + cnt, target - rgap * (cnt - 1));
            for (int i = 0; i < cnt; i++) {
                struct wfi *f = &wfi_[b0 + i];
                if (f->size != wn[f->n].h) {
                    struct wst *is = &wn[f->n].s;
                    if (is->inner || is->disp == D_TABLE || 1) { w_kill_frags(f->n); wn[f->n].fl |= 0x40; w_box(f->n, 0, 0, AW, f->mh, f->size); }
                }
            }
            sum = 0; for (int i = 0; i < cnt; i++) sum += wfi_[b0 + i].size + wfi_[b0 + i].mt + wfi_[b0 + i].mb;
            sum += rgap * (cnt - 1);
        } else for (int i = 0; i < cnt; i++) wfi_[b0 + i].size = wn[wfi_[b0 + i].n].h;
        int free = target > sum ? target - sum : 0, off = 0, extra = 0;
        switch (s->just) {
            case 1: off = free; break; case 2: off = free / 2; break;
            case 3: if (cnt > 1) extra = free / (cnt - 1); break;
            case 4: extra = free / cnt; off = extra / 2; break; case 5: extra = free / (cnt + 1); off = extra; break;
        }
        int ypos = off;
        if (s->fdir == 3) { /* column-reverse: stack from the bottom */ }
        for (int i = 0; i < cnt; i++) {
            struct wfi *f = &wfi_[b0 + i]; int it = f->n; struct wst *is = &wn[it].s;
            int al = w_item_align(s, is);
            int bx;
            int ml = f->aml ? 0 : f->ml;
            int ow = wn[it].w;
            if (f->aml && f->amr) bx = (AW - ow) / 2; else if (f->aml) bx = AW - ow - f->mr;
            else if (al == 2) bx = AW - ow - f->mr; else if (al == 3) bx = (AW - ow) / 2; else bx = ml;
            wn[it].h = f->size;
            w_shift(it, cx + bx - wn[it].x, cy + ypos + f->mt - wn[it].y);
            ypos += f->mt + f->size + f->mb + rgap + extra;
        }
        total_h = ypos - (cnt ? rgap + extra : 0);
        if (target > total_h) total_h = target > total_h && s->just == 0 ? total_h : total_h;
    }
    wfin = b0;
    return total_h;
}

/* ---------- grid (column tracks, auto rows) ---------- */
static int w_grid(int n, int cx, int cy, int AW) {
    struct wst *s = &wn[n].s;
    int items[200]; int cnt = w_fitems(n, items);
    int cols = s->gcols ? s->gcols : 1;
    int tw[8], fr = 0, fixed = 0;
    for (int i = 0; i < cols; i++) {
        int t = s->gt[i];
        if (!s->gcols) t = -1000;
        if (t < 0) { tw[i] = 0; fr += -t; } else { tw[i] = t >= WPCT ? w_res(t, AW) : t; fixed += tw[i]; }
        if (s->gt[i] >= WPCT && s->gcols) { tw[i] = w_res(s->gt[i], AW); }
    }
    int rem = AW - fixed - s->cgap * (cols - 1);
    if (rem < 0) rem = 0;
    for (int i = 0; i < cols; i++) { int t = s->gcols ? s->gt[i] : -1000; if (t < 0) tw[i] = fr ? rem * (-t) / fr : 0; }
    int ypos = 0, i = 0;
    while (i < cnt) {
        int rowh = 0, xp = 0, a = i;
        for (int c2 = 0; c2 < cols && i < cnt; c2++, i++) {
            int it = items[i]; struct wst *is = &wn[it].s;
            int ml = w_mar(is->m[3], tw[c2]), mr = w_mar(is->m[1], tw[c2]);
            int bw = is->width != WLAUTO ? (is->bsz ? w_res(is->width, tw[c2]) : w_res(is->width, tw[c2]) + w_ext_h(is, tw[c2])) : tw[c2] - ml - mr;
            wn[it].fl |= 0x40;
            w_box(it, 0, 0, tw[c2], bw, -1);
            int oh = wn[it].h + w_mar(is->m[0], AW) + w_mar(is->m[2], AW);
            if (oh > rowh) rowh = oh;
        }
        xp = 0;
        for (int k = a, c2 = 0; k < i; k++, c2++) {
            int it = items[k]; struct wst *is = &wn[it].s;
            int ml = w_mar(is->m[3], tw[c2]);
            if (s->ali == 0 && is->height == WLAUTO && wn[it].h < rowh - w_mar(is->m[0], AW) - w_mar(is->m[2], AW)) wn[it].h = rowh - w_mar(is->m[0], AW) - w_mar(is->m[2], AW);
            w_shift(it, cx + xp + ml - wn[it].x, cy + ypos + w_mar(is->m[0], AW) - wn[it].y);
            xp += tw[c2] + s->cgap;
        }
        ypos += rowh + (i < cnt ? s->rgap : 0);
    }
    return ypos;
}

/* ---------- tables ---------- */
static int w_table_sp(int n) { int l; const char *a = w_at(n, "cellspacing", &l); return a ? w_atoi(a, l, 2) : 2; }
static int w_colspan(int c) { int v = w_aint(c, "colspan", 1); return v < 1 ? 1 : v > 16 ? 16 : v; }
static int w_rows(int n, int *rows, int max) {                    /* collect tr nodes in order (through row groups) */
    int k = 0;
    for (int c = wn[n].fc; c >= 0 && k < max; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (wn[c].s.disp == D_TR) rows[k++] = c;
        else if (wn[c].s.disp == D_ROWGROUP) for (int r = wn[c].fc; r >= 0 && k < max; r = wn[r].nx) if (wn[r].ty == 1 && wn[r].s.disp == D_TR) rows[k++] = r;
    }
    return k;
}
static int w_table_mc(int n, int mode) {
    int rows[128]; int nr = w_rows(n, rows, 128);
    int colw[32]; w_zero(colw, sizeof(colw));
    int ncol = 0, sp = w_table_sp(n), widest = 0;
    for (int r = 0; r < nr; r++) {
        int col = 0, rowsum = 0;
        for (int c = wn[rows[r]].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp != D_TD) continue;
            int sp2 = w_colspan(c), w = w_outer_mc(c, mode);
            if (sp2 == 1 && col < 32) { if (w > colw[col]) colw[col] = w; }
            else { rowsum += w; }
            col += sp2;
        }
        if (col > ncol) ncol = col > 32 ? 32 : col;
        (void)rowsum; (void)widest;
    }
    int sum = sp * (ncol + 1);
    for (int i = 0; i < ncol; i++) sum += colw[i];
    for (int r = 0; r < nr; r++) {                                  /* spanning cells that exceed their columns */
        int col = 0;
        for (int c = wn[rows[r]].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp != D_TD) continue;
            int sp2 = w_colspan(c);
            if (sp2 > 1) { int w = w_outer_mc(c, mode), have = sp * (sp2 - 1); for (int k = col; k < col + sp2 && k < 32; k++) have += colw[k]; if (w > have) sum += w - have; }
            col += sp2;
        }
    }
    int cap = 0;
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) if (wn[c].ty == 1 && wn[c].s.disp == D_CAPTION) { int w = w_outer_mc(c, mode); if (w > cap) cap = w; }
    return sum > cap ? sum : cap;
}
static int w_table(int n, int cx, int cy, int AW) {
    struct wst *ts = &wn[n].s;
    int rows[128]; int nr = w_rows(n, rows, 128);
    int sp = w_table_sp(n);
    int colmax[32], colmin[32], colw[32]; w_zero(colmax, sizeof(colmax)); w_zero(colmin, sizeof(colmin));
    int ncol = 0;
    for (int r = 0; r < nr; r++) {
        int col = 0;
        for (int c = wn[rows[r]].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp != D_TD) continue;
            int s2 = w_colspan(c);
            if (s2 == 1 && col < 32) { int mx = w_outer_mc(c, 0), mn = w_outer_mc(c, 1); if (mx > colmax[col]) colmax[col] = mx; if (mn > colmin[col]) colmin[col] = mn; }
            col += s2;
        }
        if (col > ncol) ncol = col > 32 ? 32 : col;
    }
    for (int r = 0; r < nr; r++) {
        int col = 0;
        for (int c = wn[rows[r]].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp != D_TD) continue;
            int s2 = w_colspan(c);
            if (s2 > 1) {
                int mx = w_outer_mc(c, 0), mn = w_outer_mc(c, 1), hmx = sp * (s2 - 1), hmn = sp * (s2 - 1), e = w_min(col + s2, 32);
                for (int k = col; k < e; k++) { hmx += colmax[k]; hmn += colmin[k]; }
                if (e > col) { if (mx > hmx) { int add = (mx - hmx) / (e - col); for (int k = col; k < e; k++) colmax[k] += add; }
                               if (mn > hmn) { int add = (mn - hmn) / (e - col); for (int k = col; k < e; k++) colmin[k] += add; } }
            }
            col += s2;
        }
    }
    int avail = AW - sp * (ncol + 1);
    int sx = 0, sn = 0;
    for (int i = 0; i < ncol; i++) { sx += colmax[i]; sn += colmin[i]; colw[i] = colmax[i]; }
    if (avail < 0) avail = 0;
    if (sx > avail) {
        if (sn >= avail) for (int i = 0; i < ncol; i++) colw[i] = colmin[i];
        else for (int i = 0; i < ncol; i++) { int d = colmax[i] - colmin[i], td = sx - sn; colw[i] = colmin[i] + (td ? d * (avail - sn) / td : 0); }
    } else if (ts->width != WLAUTO && sx < avail && sx > 0) {
        int extra = avail - sx;
        for (int i = 0; i < ncol; i++) colw[i] = colmax[i] + extra * colmax[i] / sx;
    } else if (ts->width != WLAUTO && sx == 0 && ncol) { for (int i = 0; i < ncol; i++) colw[i] = avail / ncol; }
    int y = 0;
    /* captions first */
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) if (wn[c].ty == 1 && wn[c].s.disp == D_CAPTION) {
        w_box(c, cx, cy + y, AW, -1, -1); y += wn[c].h;
    }
    y += sp;
    int colx[33]; colx[0] = sp;
    for (int i = 0; i < ncol; i++) colx[i + 1] = colx[i] + colw[i] + sp;
    int gy0 = y;
    for (int r = 0; r < nr; r++) {
        int col = 0, rowh = 0;
        int cells[32], ncells = 0;
        for (int c = wn[rows[r]].fc; c >= 0; c = wn[c].nx) {
            if (wn[c].ty != 1 || wn[c].s.disp != D_TD) continue;
            int s2 = w_colspan(c), e = w_min(col + s2, ncol);
            if (col >= ncol) break;
            int cwid = colx[e] - sp - colx[col];
            wn[c].fl |= 0x40;
            w_box(c, 0, 0, cwid, cwid, -1);
            if (wn[c].h > rowh) rowh = wn[c].h;
            if (ncells < 32) { cells[ncells++] = c; }
            wn[c].ex2 = col;
            col += s2;
        }
        for (int k = 0; k < ncells; k++) {
            int c = cells[k]; int col2 = wn[c].ex2;
            int s2 = w_colspan(c), e = w_min(col2 + s2, ncol);
            int old_h = wn[c].h, dy = 0;
            struct wst *cs = &wn[c].s;
            if (cs->va == 2) dy = (rowh - old_h) / 2; else if (cs->va == 3) dy = rowh - old_h;
            w_shift(c, cx + colx[col2] - wn[c].x, cy + y - wn[c].y);
            if (dy) w_shift_kids(c, 0, dy);
            wn[c].h = rowh; (void)e;
        }
        struct wn *tr = &wn[rows[r]];
        tr->x = cx; tr->y = cy + y; tr->w = AW; tr->h = rowh; tr->f0 = tr->f1 = wfn;
        if (wn[tr->par].s.disp == D_ROWGROUP) { struct wn *g = &wn[tr->par]; if (g->fc == rows[r] || g->h == 0) { g->x = cx; g->y = cy + y; g->w = AW; } g->h = (cy + y + rowh) - g->y; }
        y += rowh + sp;
    }
    (void)gy0;
    return y;
}

/* ---------- box layout ---------- */
static int w_cbl(int n) { return n; }
static void w_abs_flush(int cbn);

static void w_box(int n, int x, int y, int cbw, int fw, int fh) {
    struct wn *e = &wn[n];
    struct wst *s = &e->s;
    int flexitem = e->fl & 0x40; e->fl &= ~0x40;
    e->f0 = wfn; e->base = -1; e->mbe = 0;
    int saved_cb = w_cb;
    if (s->pos != POS_STATIC) w_cb = n;
    int isroot = (n == w_html || n == w_body);
    int amL = s->m[3] == WLAUTO, amR = s->m[1] == WLAUTO;
    int ml = w_mar(s->m[3], cbw), mr = w_mar(s->m[1], cbw), mt = w_mar(s->m[0], cbw), mb = w_mar(s->m[2], cbw);
    int pl = w_res(s->p[3], cbw), pr = w_res(s->p[1], cbw), pt = w_res(s->p[0], cbw), pb = w_res(s->p[2], cbw);
    int bl = s->bw[3], br_ = s->bw[1], bt = s->bw[0], bb = s->bw[2];
    int exh = pl + pr + bl + br_, exv = pt + pb + bt + bb;
    int rcw = 0, rch = 0, rk = w_rep_content(n, &rcw, &rch);
    int bwid;
    int widthset = s->width != WLAUTO;
    if (fw >= 0) bwid = fw;
    else if (widthset) { int v = w_res(s->width, cbw); bwid = s->bsz ? v : v + exh; }
    else if (rk) bwid = rcw + exh;
    else if (s->disp == D_TABLE) { bwid = w_mcw(n, 0); if (bwid > cbw - ml - mr) bwid = w_max(w_mcw(n, 1), cbw - ml - mr); }
    else bwid = cbw - ml - mr;
    int maxw = (s->maxw == WLAUTO) ? 0x3fffffff : w_res(s->maxw, cbw) + (s->bsz ? 0 : exh);
    int minw = (s->minw >= WPCT ? w_res(s->minw, cbw) : s->minw) + (s->bsz ? 0 : exh);
    if (fw < 0 || !flexitem) { if (bwid > maxw) bwid = maxw; if (bwid < minw) bwid = minw; }
    if (bwid < exh) bwid = exh;
    if (!flexitem && (widthset || fw >= 0 || rk) && (amL || amR)) {
        int fr = cbw - bwid - ml - mr;
        if (fr > 0) { if (amL && amR) { ml = fr / 2; mr = fr - ml; } else if (amL) ml = fr; else mr = fr; }
    }
    e->x = x + ml; e->y = y; e->w = bwid;
    int cx = e->x + bl + pl, cy = y + bt + pt, cw = bwid - exh;
    if (cw < 0) cw = 0;
    int specified = -1;
    if (fh >= 0) specified = fh;
    else if (s->height != WLAUTO) {
        int hv = s->height >= WPCT ? (isroot ? w_res(s->height, w_vh) : -1) : s->height;
        if (hv >= 0) specified = s->bsz ? hv : hv + exv;
    }
    int minh = s->minh >= WPCT ? (isroot ? w_res(s->minh, w_vh) : 0) : s->minh; minh += s->bsz ? 0 : exv;
    int maxh = (s->maxh == WLAUTO || s->maxh >= WPCT) ? 0x3fffffff : s->maxh + (s->bsz ? 0 : exv);
    int ch = 0, tail = 0;
    int bfc = w_bfc(n);
    int collapse_bot = 0;
    if (rk) {
        ch = rch;
        if (rk == R_IMG && !(w_has(n, "height") && w_has(n, "width")) && s->height == WLAUTO && rcw > 0 && cw != rcw) ch = rch * cw / rcw;
        if (rk == R_PROG && 0) ch = rch;
    } else if (s->disp == D_TABLE) {
        ch = w_table(n, cx, cy, cw);
    } else if (s->inner == 1) {
        int dh = specified >= 0 ? specified - exv : -1;
        int mh = minh - exv; if (mh < 0) mh = 0;
        ch = w_flex(n, cx, cy, cw, dh, mh);
    } else if (s->inner == 2) {
        ch = w_grid(n, cx, cy, cw);
    } else {
        struct wfc c; w_zero(&c, sizeof(c));
        c.n = n; c.x0 = cx; c.w = cw; c.y = cy; c.l0 = wln; c.ta = s->ta; c.first = 1;
        c.ctop = (pt + bt == 0) && !bfc;
        int L = w_lineh(s), gh = w_gh(s->fs); int asc = (L - gh) / 2 + gh * 7 / 8;
        c.sasc = asc; c.sdesc = L - asc;
        w_flow_children(&c, n);
        ch = c.y - cy;
        collapse_bot = (pb + bb == 0) && !bfc && specified < 0 && s->height == WLAUTO;
        tail = c.pmb;
        wln = c.l0;
    }
    int h;
    if (specified >= 0) { h = specified; if (!(s->bsz) || 1) { if (h < minh) h = minh; if (h > maxh) h = maxh; } if (tail && !collapse_bot) { } }
    else {
        if (collapse_bot) { e->mbe = w_collapse2(mb, tail); }
        else ch += tail;
        h = ch + exv; if (h < minh) h = minh; if (h > maxh) h = maxh;
    }
    if (!(collapse_bot && specified < 0)) e->mbe = mb;
    if (rk || s->inner || s->disp == D_TABLE) e->base = (rk ? -1 : e->base);
    e->h = h;
    if (e->base < 0 && (rk == R_BTN || rk == R_TEXT || rk == R_SEL || rk == R_AREA)) e->base = bt + pt + (rch + (w_lineh(s) - w_gh(s->fs)) / 2 + 0) - (rch - w_gh(s->fs) * 7 / 8 - (w_lineh(s) - w_gh(s->fs)) / 2 > 0 ? 0 : 0) - (rch - (w_lineh(s) - w_gh(s->fs)) / 2 - w_gh(s->fs) * 7 / 8 > 0 ? rch - (w_lineh(s) - w_gh(s->fs)) / 2 - w_gh(s->fs) * 7 / 8 : 0);
    w_abs_flush(n);
    if (s->pos == POS_REL) {
        int dx = s->left != WLAUTO ? w_res(s->left, cbw) : s->right != WLAUTO ? -w_res(s->right, cbw) : 0;
        int dy = s->top != WLAUTO ? w_res(s->top, cbw) : s->bottom != WLAUTO ? -w_res(s->bottom, cbw) : 0;
        e->f1 = wfn;
        w_shift(n, dx, dy);
    }
    e->f1 = wfn;
    w_cb = saved_cb;
    (void)mt; (void)flexitem;
}

static void w_abs_place(struct wabs *q) {
    int k = q->n; struct wn *e = &wn[k]; struct wst *s = &e->s;
    int cbx, cby, cbw, cbh;
    if (q->cb >= 0 && s->pos != POS_FIXED) {
        struct wn *c = &wn[q->cb];
        cbx = c->x + c->s.bw[3]; cby = c->y + c->s.bw[0]; cbw = c->w - c->s.bw[3] - c->s.bw[1]; cbh = c->h - c->s.bw[0] - c->s.bw[2];
    } else { cbx = 0; cby = 0; cbw = w_vw; cbh = w_vh; }
    int ml = w_mar(s->m[3], cbw), mr = w_mar(s->m[1], cbw), mt = w_mar(s->m[0], cbw), mb = w_mar(s->m[2], cbw);
    int exh = w_ext_h(s, cbw), exv = w_ext_v(s, cbw);
    int L = s->left == WLAUTO ? WLAUTO : w_res(s->left, cbw), R = s->right == WLAUTO ? WLAUTO : w_res(s->right, cbw);
    int T = s->top == WLAUTO ? WLAUTO : w_res(s->top, cbh), B = s->bottom == WLAUTO ? WLAUTO : w_res(s->bottom, cbh);
    int fw = -1, fh = -1;
    if (s->width != WLAUTO) { int v = w_res(s->width, cbw); fw = s->bsz ? v : v + exh; }
    else if (L != WLAUTO && R != WLAUTO) fw = cbw - L - R - ml - mr;
    else if (!w_replaced(k)) { fw = w_mcw(k, 0); int av = cbw - ml - mr - (L != WLAUTO ? L : 0) - (R != WLAUTO ? R : 0); if (fw > av) fw = w_max(w_mcw(k, 1), av); }
    if (s->height == WLAUTO && T != WLAUTO && B != WLAUTO) fh = cbh - T - B - mt - mb;
    e->fl |= 0x40;
    w_box(k, 0, 0, cbw, fw, fh);
    int fx = L != WLAUTO ? cbx + L + ml : R != WLAUTO ? cbx + cbw - R - mr - e->w : q->sx + ml;
    int fy = T != WLAUTO ? cby + T + mt : B != WLAUTO ? cby + cbh - B - mb - e->h : q->sy + mt;
    if (s->pos == POS_FIXED && L == WLAUTO && R == WLAUTO) fx = ml;
    if (s->pos == POS_FIXED && T == WLAUTO && B == WLAUTO) fy = mt;
    w_shift(k, fx - e->x, fy - e->y);
}
static void w_abs_flush(int cbn) {
    for (int i = 0; i < wqn; i++) {
        if (wq[i].cb != cbn || wq[i].n < 0) continue;
        struct wabs q = wq[i]; wq[i].n = -1;
        w_abs_place(&q);
    }
}

/* ---------- document layout and post passes ---------- */
static short w_clip_full[4] = { 0, 0, 32000, 32000 };
static void w_clip_pass(int n, const short *pc) {
    struct wn *e = &wn[n];
    short in[4]; for (int i = 0; i < 4; i++) in[i] = pc[i];
    if (e->ty == 1 && (e->s.pos == POS_ABS || e->s.pos == POS_FIXED)) for (int i = 0; i < 4; i++) in[i] = w_clip_full[i];
    for (int i = 0; i < 4; i++) e->cl[i] = in[i];
    if (e->ty == 2) return;
    short out[4]; for (int i = 0; i < 4; i++) out[i] = in[i];
    if (e->ty == 1 && e->s.ovf) {
        int x0 = e->x + e->s.bw[3], y0 = e->y + e->s.bw[0], x1 = e->x + e->w - e->s.bw[1], y1 = e->y + e->h - e->s.bw[2];
        if (x0 > out[0]) out[0] = (short)x0; if (y0 > out[1]) out[1] = (short)y0;
        if (x1 < out[2]) out[2] = (short)x1; if (y1 < out[3]) out[3] = (short)y1;
    }
    for (int c = e->fc; c >= 0; c = wn[c].nx) w_clip_pass(c, out);
}
#define WLAY_MAX 48
static int w_nlayers;
static int w_layer_z[WLAY_MAX], w_layer_fix[WLAY_MAX];
static void w_layer_pass(int n, int lay) {
    struct wn *e = &wn[n];
    if (e->ty == 1 && (e->s.pos == POS_ABS || e->s.pos == POS_FIXED || (e->s.pos == POS_REL && e->s.zi > 0)) && w_nlayers < WLAY_MAX - 1) {
        lay = ++w_nlayers; w_layer_z[lay] = e->s.zi; w_layer_fix[lay] = e->s.pos == POS_FIXED;
    }
    e->lay = (u8)lay;
    for (int c = e->fc; c >= 0; c = wn[c].nx) w_layer_pass(c, lay);
}
/* wrap loose text inside flex/grid containers in anonymous boxes */
static void w_wrap_flex_text(void) {
    int n0 = wnn;
    for (int n = 0; n < n0; n++) {
        if (wn[n].ty != 1 || !wn[n].s.inner) continue;
        for (int c = wn[n].fc; c >= 0; ) {
            int nx = wn[c].nx;
            if (wn[c].ty == 2 && !w_is_blank(c)) {
                int a = w_newnode(1);
                if (a < 0) break;
                wn[a].tag = T_anon; wn[a].no = wpn; wn[a].nl = 4; w_pc('a'); w_pc('n'); w_pc('o'); w_pc('n'); w_pc(0);
                w_style_init(&wn[a].s, &wn[n].s); wn[a].s.disp = D_BLOCK;
                w_insert_before(n, a, c); w_unlink(c); w_append(a, c);
            }
            c = nx;
        }
    }
}
static void w_layout_doc(int vw, int vh) {
    w_vw = vw; w_vh = vh;
    wfn = 0; wqn = 0; wln = 0; wfin = 0; w_cb = -1; w_nlayers = 0;
    for (int i = 0; i < wnn; i++) { wn[i].f0 = wn[i].f1 = 0; wn[i].fl &= 0x1F; }
    w_doc_h = 0;
    if (w_html < 0) return;
    w_box(w_html, 0, w_mte(w_html, vw), vw, -1, -1);
    w_abs_flush(-1);
    w_doc_h = wn[w_html].y + wn[w_html].h;
    if (w_body >= 0 && wn[w_body].y + wn[w_body].h + wn[w_body].s.m[2] > w_doc_h) w_doc_h = wn[w_body].y + wn[w_body].h + w_mar(wn[w_body].s.m[2], vw);
    for (int i = 0; i < wfn; i++) if (wfr_[i].kind != 255 && wfr_[i].y + wfr_[i].h > w_doc_h && wn[wn[wfr_[i].node].lay ? 0 : 0].ty) { }
    w_clip_pass(w_doc, w_clip_full);
    w_layer_pass(w_doc, 0);
}

#endif
