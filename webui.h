/* webui.h - LeactWeb part 5: hit testing, hover/focus, form controls, editing, form submission. */
#ifndef WEBUI_H
#define WEBUI_H

static int w_popup = -1, w_popup_hot = -1;          /* open <select> and highlighted option */
static int w_restyle;                               /* hover/focus changed something a stylesheet cares about */
enum { WA_NONE, WA_NAV, WA_SUBMIT, WA_POPUP };
static int w_act_kind, w_act_node;
static int w_changed = -1, w_inputed = -1;            /* controls whose value changed by the user (host fires change / input events) */

static int w_in_clip(int n, int x, int y) {
    struct wn *e = &wn[n];
    return x >= e->cl[0] && x < e->cl[2] && y >= e->cl[1] && y < e->cl[3];
}
static int w_hit_box(int n, int L, int x, int y) {
    struct wn *e = &wn[n];
    if (e->ty == 3) { for (int c = e->lc; c >= 0; c = wn[c].pv) { int r = w_hit_box(c, L, x, y); if (r >= 0) return r; } return -1; }
    if (e->ty != 1 || e->s.disp == D_NONE) return -1;
    for (int c = e->lc; c >= 0; c = wn[c].pv) { int r = w_hit_box(c, L, x, y); if (r >= 0) return r; }
    if ((int)e->lay == L && e->w > 0 && e->h > 0 && !e->s.vis && x >= e->x && x < e->x + e->w && y >= e->y && y < e->y + e->h && w_in_clip(n, x, y)) return n;
    return -1;
}
/* element under a document point (frags and boxes, topmost layer first) */
static int w_hit(int x, int y) {
    for (int L = w_nlayers; L >= 0; L--) {
        for (int i = wfn - 1; i >= 0; i--) {
            struct wfr *f = &wfr_[i];
            if (f->kind != 0 || (int)wn[f->node].lay != L) continue;
            if (x >= f->x && x < f->x + f->w && y >= f->y && y < f->y + f->h && w_in_clip(f->node, x, y) && !wn[wn[f->node].par].s.vis) {
                int el = wn[f->node].par;
                int r = w_hit_box(w_doc, L, x, y);          /* a box above the text (a button on top) wins unless it contains the text */
                if (r >= 0 && r != el) {
                    int up = r; while (up >= 0 && up != el) up = wn[up].par;
                    if (up == el) return r;                  /* r is inside el */
                    up = el; while (up >= 0 && up != r) up = wn[up].par;
                    if (up != r) return r;                   /* unrelated box on top */
                }
                return el;
            }
        }
        int r = w_hit_box(w_doc, L, x, y);
        if (r >= 0) return r;
    }
    return -1;
}
/* a document point inside element n (box centre, or its first text fragment); returns 0 if it has no geometry */
static int w_anchor(int n, int *x, int *y) {
    if (wn[n].w > 0 && wn[n].h > 0) { *x = wn[n].x + wn[n].w / 2; *y = wn[n].y + wn[n].h / 2; return 1; }
    for (int i = 0; i < wfn; i++) {
        if (wfr_[i].kind != 0) continue;
        int a = wfr_[i].node;
        while (a >= 0 && a != n) a = wn[a].par;
        if (a == n) { *x = wfr_[i].x + 1; *y = wfr_[i].y + wfr_[i].h / 2; return 1; }
    }
    return 0;
}
static int w_closest(int n, int tag) { for (; n >= 0; n = wn[n].par) if (wn[n].ty == 1 && wn[n].tag == tag) return n; return -1; }
static int w_link_of(int n) { for (; n >= 0; n = wn[n].par) if (wn[n].ty == 1 && wn[n].tag == T_a && w_has(n, "href")) return n; return -1; }
static int w_disabled(int n) { return n >= 0 && ((wn[n].fl & WF_DISABLED) || w_has(n, "disabled")); }
static int w_is_edit(int n) {
    if (n < 0 || wn[n].ty != 1) return 0;
    if (wn[n].tag == T_textarea) return 1;
    if (wn[n].tag != T_input) return 0;
    int t = w_input_type(n);
    return t == 0 || t == 1 || t == 9;
}
static int w_is_focusable(int n) {
    if (wn[n].ty != 1 || wn[n].s.disp == D_NONE || w_disabled(n)) return 0;
    if (w_is_edit(n)) return 1;
    switch (wn[n].tag) { case T_button: case T_select: return 1; case T_input: return w_input_type(n) != 8; case T_a: return w_has(n, "href"); }
    return 0;
}
static void w_set_focus(int n) {
    if (w_foc == n) return;
    w_foc = n;
    w_restyle = 1;
}

/* ---------- values ---------- */
static const char *w_get_value(int n, int *len) {
    int l = 0; const char *v;
    if (wn[n].tag == T_textarea) {
        v = w_at(n, "value", &l);
        if (!v) { if (wn[n].fc >= 0 && wn[wn[n].fc].ty == 2) { if (len) *len = wn[wn[n].fc].nl; return wp + wn[wn[n].fc].no; } if (len) *len = 0; return ""; }
        if (len) *len = l; return v;
    }
    if (wn[n].tag == T_select) {
        int o = w_sel_opt(n, w_sel_cur(n));
        if (o < 0) { if (len) *len = 0; return ""; }
        v = w_at(o, "value", &l);
        if (v) { if (len) *len = l; return v; }
        static char tb[160]; int k = w_collect_text(o, tb, 160); if (len) *len = k; return tb;
    }
    v = w_at(n, "value", &l);
    if (!v) { if (len) *len = 0; return ""; }
    if (len) *len = l; return v;
}
static void w_set_value(int n, const char *s, int len) {
    struct wn *e = &wn[n];
    if (e->tag == T_select) {
        int cnt = w_sel_count(n);
        for (int i = 0; i < cnt; i++) {
            int o = w_sel_opt(n, i), l; const char *v = w_at(o, "value", &l);
            char tb[160]; if (!v) { l = w_collect_text(o, tb, 160); v = tb; }
            if (l == len && !w_ncmp(v, s, len)) { e->ex = i + 1; return; }
        }
        return;
    }
    if (e->vcap >= len + 1 && e->vat >= 0 && e->vbuf > 0) {
        w_copy(wp + e->vbuf, s, len); wp[e->vbuf + len] = 0; wat_[e->vat].vlen = len; return;
    }
    int cap = len + 160;
    if (wpn + cap + 16 >= WPOOL || wan >= WA_MAX) return;
    int o = wpn; wpn += cap;
    w_copy(wp + o, s, len); wp[o + len] = 0;
    int no = wpn; w_ps("value"); w_pc(0);
    struct wat *a = &wat_[wan];
    a->noff = no; a->nlen = 5; a->voff = o; a->vlen = len; a->next = e->at; e->at = (short)wan;
    e->vat = (short)wan; e->vbuf = o; e->vcap = cap; wan++;
}
static int w_edit_key(int n, int k) {                 /* returns 1 if the value changed */
    char buf[1024]; int l; const char *v = w_get_value(n, &l);
    if (l > 1000) l = 1000;
    w_copy(buf, v, l);
    int ml = w_aint(n, "maxlength", 1000);
    if (k == '\b') { if (!l) return 0; l--; }
    else if (k >= 32 && k < 127) { if (l >= ml || l >= 1000) return 0; buf[l++] = (char)k; }
    else if (k == '\n' && wn[n].tag == T_textarea) { if (l >= 1000) return 0; buf[l++] = '\n'; }
    else return 0;
    w_set_value(n, buf, l);
    w_inputed = n;
    return 1;
}

/* ---------- radio / checkbox ---------- */
static int w_form_of(int n) { return w_closest(n, T_form); }
static void w_radio_group_clear(int n) {
    int l; const char *nm = w_at(n, "name", &l);
    if (!nm || !l) return;
    int form = w_form_of(n);
    for (int i = 0; i < wnn; i++) {
        if (i == n || wn[i].ty != 1 || wn[i].tag != T_input || w_input_type(i) != 3) continue;
        int l2; const char *n2 = w_at(i, "name", &l2);
        if (n2 && l2 == l && !w_ncmp(nm, n2, l) && w_form_of(i) == form) wn[i].fl &= (u8)~WF_CHECKED;
    }
}
static int w_toggle(int n) {
    int t = w_input_type(n);
    if (t == 2) { wn[n].fl ^= WF_CHECKED; w_changed = n; return 1; }
    if (t == 3 && !(wn[n].fl & WF_CHECKED)) { w_radio_group_clear(n); wn[n].fl |= WF_CHECKED; w_changed = n; return 1; }
    return 0;
}
static void w_init_state(void) {
    for (int i = 0; i < wnn; i++) {
        if (wn[i].ty != 1) continue;
        if (w_has(i, "checked")) wn[i].fl |= WF_CHECKED;
        if (w_has(i, "disabled")) wn[i].fl |= WF_DISABLED;
    }
}
static int w_label_target(int lab) {
    int l; const char *f = w_at(lab, "for", &l);
    if (f) { for (int i = 0; i < wnn; i++) if (wn[i].ty == 1 && w_at_eq(i, "id", "") == 0) { int l2; const char *id = w_at(i, "id", &l2); if (id && l2 == l && !w_ncmp(id, f, l)) return i; } return -1; }
    for (int c = wn[lab].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (wn[c].tag == T_input || wn[c].tag == T_select || wn[c].tag == T_textarea || wn[c].tag == T_button) return c;
        int r = w_label_target(c); if (r >= 0) return r;
    }
    return -1;
}

/* ---------- forms ---------- */
static int w_enc(char *out, int o, int max, const char *s, int l) {
    for (int i = 0; i < l; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c == 1) c = ' ';
        if (o >= max - 4) break;
        if (w_isal(c) || w_isdig(c) || c == '-' || c == '_' || c == '.' || c == '~') out[o++] = (char)c;
        else if (c == ' ') out[o++] = '+';
        else if (c == '\n') { out[o++] = '%'; out[o++] = '0'; out[o++] = 'D'; out[o++] = '%'; out[o++] = '0'; out[o++] = 'A'; }
        else { out[o++] = '%'; out[o++] = "0123456789ABCDEF"[c >> 4]; out[o++] = "0123456789ABCDEF"[c & 15]; }
    }
    return o;
}
static int w_form_collect(int n, int form, int sub, char *q, int o, int max) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        int tag = wn[c].tag, add = 0, vl = 0; const char *v = "";
        int nl; const char *nm = w_at(c, "name", &nl);
        if (nm && nl && !w_disabled(c) && wn[c].s.disp != D_NONE + 99) {
            if (tag == T_input) {
                int t = w_input_type(c);
                if (t == 2 || t == 3) { if (wn[c].fl & WF_CHECKED) { int l; const char *vv = w_at(c, "value", &l); v = vv ? vv : "on"; vl = vv ? l : 2; add = 1; } }
                else if (t == 4 || t == 5 || t == 6 || t == 10 || t == 11) { if (c == sub && t == 4) { v = w_get_value(c, &vl); add = 1; } }
                else { v = w_get_value(c, &vl); add = 1; }
            } else if (tag == T_textarea || tag == T_select) { v = w_get_value(c, &vl); add = 1; }
            else if (tag == T_button) { if (c == sub) { v = w_get_value(c, &vl); add = 1; } }
        }
        if (add) {
            if (o && o < max - 2) q[o++] = '&';
            o = w_enc(q, o, max, nm, nl); q[o++] = '='; o = w_enc(q, o, max, v, vl);
        }
        if (tag != T_select && tag != T_textarea) o = w_form_collect(c, form, sub, q, o, max);
    }
    return o;
}
/* build the query string of a form; returns its length */
static int w_form_query(int form, int sub, char *q, int max) {
    int o = w_form_collect(form, form, sub, q, 0, max);
    q[o] = 0;
    return o;
}
static void w_form_reset(int form) {
    for (int i = 0; i < wnn; i++) {
        if (wn[i].ty != 1 || w_form_of(i) != form) continue;
        if (wn[i].tag == T_input) {
            int t = w_input_type(i);
            if (t == 2 || t == 3) { if (w_has(i, "checked")) wn[i].fl |= WF_CHECKED; else wn[i].fl &= (u8)~WF_CHECKED; }
            else if (t == 0 || t == 1 || t == 9) { int l; const char *v = w_at(i, "value", &l); (void)v; (void)l; w_set_value(i, "", 0); }
        } else if (wn[i].tag == T_textarea) w_set_value(i, "", 0);
        else if (wn[i].tag == T_select) wn[i].ex = 0;
    }
}

/* ---------- mouse ---------- */
static void w_popup_rect(int *x, int *y, int *w, int *h) {
    struct wn *e = &wn[w_popup];
    int cnt = w_sel_count(w_popup), lh = w_lineh(&e->s) + 4;
    if (cnt > 12) cnt = 12;
    *x = e->x; *y = e->y + e->h; *w = e->w; *h = cnt * lh + 2;
}
static void w_popup_paint(int vx, int vy, int sy) {
    if (w_popup < 0) return;
    int x, y, w, h; w_popup_rect(&x, &y, &w, &h);
    struct wn *e = &wn[w_popup];
    int lh = w_lineh(&e->s) + 4, cnt = w_sel_count(w_popup), cur = w_sel_cur(w_popup);
    if (cnt > 12) cnt = 12;
    pc0 = clx0; pc1 = cly0; pc2 = clx1; pc3 = cly1;
    x += vx; y += vy - sy;
    p_rect(x, y, w, h, 0xFF767676u); p_rect(x + 1, y + 1, w - 2, h - 2, 0xFFFFFFFFu);
    for (int i = 0; i < cnt; i++) {
        int o = w_sel_opt(w_popup, i);
        u32 bg = i == w_popup_hot ? 0xFF0078D4u : i == cur ? 0xFFE5F1FBu : 0xFFFFFFFFu;
        p_rect(x + 1, y + 1 + i * lh, w - 2, lh, bg);
        char b[120]; int l = w_collect_text(o, b, 120);
        p_text(x + 6, y + 1 + i * lh + 2, b, l, &e->s, i == w_popup_hot ? 0xFFFFFFFFu : 0xFF000000u, e->s.fs);
    }
}
/* returns the cursor kind over (x,y): 0 arrow, 1 hand, 2 text */
static int w_mouse_move(int x, int y) {
    if (w_popup >= 0) {
        int px, py, pw, ph; w_popup_rect(&px, &py, &pw, &ph);
        int hot = -1;
        if (x >= px && x < px + pw && y >= py && y < py + ph) hot = (y - py - 1) / (w_lineh(&wn[w_popup].s) + 4);
        w_popup_hot = hot;
        return 1;
    }
    int n = w_hit(x, y);
    if (n != w_hov) { w_hov = n; if (w_has_hover_rules) w_restyle = 1; }
    if (n < 0) return 0;
    if (w_link_of(n) >= 0 || wn[n].tag == T_button || wn[n].tag == T_select || (wn[n].tag == T_input && !w_is_edit(n)) || wn[n].tag == T_label) return 1;
    if (w_is_edit(n)) return 2;
    return 0;
}
static void w_mouse_down(int x, int y) {
    if (w_popup >= 0) return;
    int n = w_hit(x, y);
    int a = n; while (a >= 0 && !w_is_focusable(a)) a = wn[a].par;
    int old = w_act; w_act = n;
    if (old != w_act && w_has_hover_rules) w_restyle = 1;
}
/* a click: pre-activation (focus, toggles) now; the rest is left pending for w_activate().  returns the target element */
static int w_click_at(int x, int y) {
    w_act_kind = WA_NONE; w_act_node = -1;
    if (w_act >= 0) { w_act = -1; w_restyle = 1; }
    if (w_popup >= 0) {
        int px, py, pw, ph; w_popup_rect(&px, &py, &pw, &ph);
        int sel = w_popup;
        if (x >= px && x < px + pw && y >= py && y < py + ph) {
            int i = (y - py - 1) / (w_lineh(&wn[sel].s) + 4);
            if (i >= 0 && i < w_sel_count(sel)) { int old = w_sel_cur(sel); wn[sel].ex = i + 1; w_popup = -1; w_popup_hot = -1; w_act_kind = WA_NONE; if (old != i) w_changed = sel; return sel; }
        }
        w_popup = -1; w_popup_hot = -1;
        int n0 = w_hit(x, y); if (n0 != sel) { /* fall through to a normal click elsewhere */ } else return -1;
    }
    int n = w_hit(x, y);
    if (n < 0) { w_set_focus(-1); return -1; }
    int f = n; while (f >= 0 && !w_is_focusable(f)) f = wn[f].par;
    if (f >= 0 && wn[f].tag != T_a) w_set_focus(f); else if (f < 0) w_set_focus(-1); else w_set_focus(f);
    int target = n;
    int lab = w_closest(n, T_label);
    if (lab >= 0 && !(f >= 0 && wn[f].tag != T_a)) { int t = w_label_target(lab); if (t >= 0 && !w_disabled(t)) { w_set_focus(w_is_focusable(t) ? t : w_foc); f = t; } }
    if (f >= 0) {
        struct wn *e = &wn[f];
        if (e->tag == T_input) {
            int t = w_input_type(f);
            if (t == 2 || t == 3) w_toggle(f);
            else if (t == 4) { w_act_kind = WA_SUBMIT; w_act_node = f; }
            else if (t == 6) { w_form_reset(w_form_of(f)); }
        } else if (e->tag == T_button) {
            int l; const char *ty = w_at(f, "type", &l);
            if (!ty || w_ceq(ty, l, "submit")) { if (w_form_of(f) >= 0) { w_act_kind = WA_SUBMIT; w_act_node = f; } }
            else if (w_ceq(ty, l, "reset")) w_form_reset(w_form_of(f));
        } else if (e->tag == T_select) { w_act_kind = WA_POPUP; w_act_node = f; }
        else if (e->tag == T_a) { w_act_kind = WA_NAV; w_act_node = f; }
        target = f == n || e->tag == T_a ? target : target;
    }
    return target;
}

/* carry out the pending default action.  WA_NAV: href in out; WA_SUBMIT: action in out, query in q, *post set; WA_POPUP: opens the list. */
static int w_activate(char *out, int omax, char *q, int qmax, int *post) {
    int k = w_act_kind, n = w_act_node;
    w_act_kind = WA_NONE;
    if (k == WA_NAV && n >= 0) {
        int l; const char *h = w_at(n, "href", &l);
        if (!h) return WA_NONE;
        if (l >= omax) l = omax - 1;
        w_copy(out, h, l); out[l] = 0; return WA_NAV;
    }
    if (k == WA_SUBMIT && n >= 0) {
        int form = w_form_of(n);
        if (form < 0) return WA_NONE;
        int l; const char *a = w_at(form, "action", &l);
        if (!a) { a = ""; l = 0; }
        if (l >= omax) l = omax - 1;
        w_copy(out, a, l); out[l] = 0;
        int ml; const char *m = w_at(form, "method", &ml);
        *post = m && w_ceq(m, ml, "post");
        w_form_query(form, n, q, qmax);
        return WA_SUBMIT;
    }
    if (k == WA_POPUP && n >= 0) { w_popup = n; w_popup_hot = -1; return WA_POPUP; }
    return WA_NONE;
}
/* implicit submission from Enter inside a text field */
static int w_submit_form(int form, char *out, int omax, char *q, int qmax, int *post) {
    int sub = -1;
    for (int i = 0; i < wnn; i++) if (wn[i].ty == 1 && w_form_of(i) == form && ((wn[i].tag == T_input && w_input_type(i) == 4) || (wn[i].tag == T_button && (!w_has(i, "type") || w_at_eq(i, "type", "submit"))))) { sub = i; break; }
    w_act_kind = WA_SUBMIT; w_act_node = sub >= 0 ? sub : -1;
    if (sub < 0) {                           /* no button: fake with the first control */
        int l; const char *a = w_at(form, "action", &l); if (!a) { a = ""; l = 0; } if (l >= omax) l = omax - 1; w_copy(out, a, l); out[l] = 0;
        int ml; const char *m = w_at(form, "method", &ml); *post = m && w_ceq(m, ml, "post");
        w_form_query(form, -1, q, qmax); w_act_kind = WA_NONE; return WA_SUBMIT;
    }
    return w_activate(out, omax, q, qmax, post);
}
/* keyboard to the focused element.  returns: 0 nothing, 1 value changed, 2 activate (pending action set), 3 submit requested */
static int w_key(int k) {
    int n = w_foc;
    if (w_popup >= 0) {
        int cnt = w_sel_count(w_popup), cur = w_popup_hot >= 0 ? w_popup_hot : w_sel_cur(w_popup);
        if (k == 0x100 || k == 'k') { if (cur > 0) w_popup_hot = cur - 1; return 0; }
        if (k == 0x101 || k == 'j') { if (cur < cnt - 1) w_popup_hot = cur + 1; return 0; }
        if (k == '\n' || k == ' ') { if (w_popup_hot >= 0 && w_popup_hot != w_sel_cur(w_popup)) { wn[w_popup].ex = w_popup_hot + 1; w_changed = w_popup; } w_popup = -1; w_popup_hot = -1; return 1; }
        w_popup = -1; w_popup_hot = -1; return 0;
    }
    if (n < 0) return 0;
    struct wn *e = &wn[n];
    if (w_is_edit(n)) {
        if (k == '\n' && e->tag == T_input) return w_form_of(n) >= 0 ? 3 : 0;
        return w_edit_key(n, k);
    }
    if (e->tag == T_input && (w_input_type(n) == 2 || w_input_type(n) == 3) && k == ' ') return w_toggle(n) ? 1 : 0;
    if (e->tag == T_select) {
        int cnt = w_sel_count(n), cur = w_sel_cur(n);
        if (k == 0x100 && cur > 0) { e->ex = cur; w_changed = n; return 1; }
        if (k == 0x101 && cur < cnt - 1) { e->ex = cur + 2; w_changed = n; return 1; }
        if (k == ' ' || k == '\n') { w_act_kind = WA_POPUP; w_act_node = n; return 2; }
        return 0;
    }
    if (k == '\n' || (k == ' ' && e->tag != T_a)) {
        if (e->tag == T_a) { w_act_kind = WA_NAV; w_act_node = n; return 2; }
        if (e->tag == T_button || e->tag == T_input) {
            int t = e->tag == T_input ? w_input_type(n) : 4;
            if (e->tag == T_button) { int l; const char *ty = w_at(n, "type", &l); t = (!ty || w_ceq(ty, l, "submit")) ? 4 : w_ceq(ty, l, "reset") ? 6 : 5; }
            if (t == 4 && w_form_of(n) >= 0) { w_act_kind = WA_SUBMIT; w_act_node = n; }
            if (t == 6) w_form_reset(w_form_of(n));
            return 2;
        }
    }
    return 0;
}
static void w_focus_next(int dir) {
    int start = w_foc, n = start;
    for (int i = 0; i < wnn; i++) {
        n = n < 0 ? (dir > 0 ? 0 : wnn - 1) : n + dir;
        if (n < 0 || n >= wnn) { w_set_focus(-1); return; }
        if (w_is_focusable(n)) { w_set_focus(n); return; }
    }
}

#endif
