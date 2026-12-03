/* browser.h - the LeactedOS Browser on top of LeactWeb (webdom.h, webcss.h, weblay.h, webpaint.h, webui.h).
 * Included by kernel.c (and the host tests) after the drawing helpers, net.h and js.h. */
#ifndef BROWSER_H
#define BROWSER_H

#include "imgdec.h"
#include "webdom.h"
#include "webcss.h"
#include "weblay.h"
#include "webpaint.h"
#include "webui.h"

#define BR_TB 30                    /* toolbar height */
#define BR_SB 18                    /* status bar height */
#define BR_RES 24
#define BR_RESBUF 196608
#define BR_EVH 96

struct brres { char url[200]; u32 off, len; u8 state, kind; int node; };     /* state 0 waiting 1 loaded 2 failed; kind 0 css 1 script 2 image */
static struct brres br_res[BR_RES]; static int br_nres;
static u8 br_resbuf[BR_RESBUF]; static u32 br_resused;
static u8 br_page[HTTP_MAX + 1]; static u32 br_page_n;
static char br_title[64], br_url[320], br_addr[320], br_status[80], br_wtitle[96], br_page_url[330], br_done_status[80];
static char br_jserr[160], br_jstitle[80], br_alert[100], br_nav[330], br_hover_url[200];
static char br_hist[12][320];
static int br_nh, br_alen, br_focus = 1, br_sel = 1, br_scroll;
static int br_res_cur, br_trunc, br_js_on, br_dirty, br_lw, br_lvh, br_finished, br_hovercur;
static int br_loadq_n; static struct jv br_loadq[8];
static char br_wbuf[8192]; static int br_wn, br_swrite_after_load;
static int br_script_node = -1;
static int kmemcmp(const void *a, const void *b, size_t n) { const u8 *p = a, *q = b; for (; n; n--, p++, q++) if (*p != *q) return *p - *q; return 0; }

static void br_go(const char *in, int push);
static int br_viewh(void) { return CH(A_BROWSER) - BR_TB - BR_SB - 2; }
static int br_vieww(void) { return CW(A_BROWSER) - 14; }
static void br_set_title(void) {
    if (br_title[0]) ksnprintf(br_wtitle, sizeof br_wtitle, "%s - Browser", br_title); else kstrcpy(br_wtitle, "Browser", sizeof br_wtitle);
    wins[A_BROWSER].title = br_wtitle;
}

/* ---------------------------- event handlers registered by scripts ---------------------------- */
struct brevh { int node; u8 type; struct jv fn; };
static struct brevh br_evh[BR_EVH]; static int br_nevh;
enum { BE_CLICK, BE_INPUT, BE_CHANGE, BE_SUBMIT, BE_KEYDOWN, BE_KEYUP, BE_FOCUS, BE_BLUR, BE_COUNT };
static const char *const br_evname[BE_COUNT] = { "click", "input", "change", "submit", "keydown", "keyup", "focus", "blur" };
static int br_evtype(const char *s) {
    if (s[0] == 'o' && s[1] == 'n') s += 2;
    for (int i = 0; i < BE_COUNT; i++) if (!kstrcmp(s, br_evname[i])) return i;
    return -1;
}
static void br_jserror(void) { kstrcpy(br_jserr, js_errmsg, sizeof br_jserr); tputs("[js] "); tputs(js_errmsg); tputs("\n"); }

/* ---------------------------- DOM helpers for JavaScript ---------------------------- */
static struct jv br_elem(int idx) { return idx < 0 ? js_mk(JT_NULL, 0) : js_mk(JT_ELEM, idx); }
static void br_jv_str(struct jv *out, const char *s, int n) { *out = js_mk(JT_STR, js_newstr(s, n)); }
static int br_node_ok(int n) { return n > 0 && n < wnn && (wn[n].ty == 1 || wn[n].ty == 2); }
static int br_attached(int n) { for (; n >= 0; n = wn[n].par) if (n == w_doc) return 1; return 0; }
static int br_find_id(const char *id) {
    int il = slen(id);
    if (!il) return -1;
    for (int n = 1; n < wnn; n++) {
        if (wn[n].ty != 1) continue;
        int l; const char *a = w_at(n, "id", &l);
        if (a && l == il && !kmemcmp(a, id, (size_t)il) && br_attached(n)) return n;
    }
    return -1;
}
static int br_esc(char *dst, int o, int max, const char *s, int l, int attr) {
    for (int i = 0; i < l && o < max - 7; i++) {
        char c = s[i];
        if (c == 1) { dst[o++] = ' '; continue; }
        if (c == '&') { memcpy(dst + o, "&amp;", 5); o += 5; } else if (c == '<') { memcpy(dst + o, "&lt;", 4); o += 4; }
        else if (c == '>') { memcpy(dst + o, "&gt;", 4); o += 4; } else if (c == '"' && attr) { memcpy(dst + o, "&quot;", 6); o += 6; } else dst[o++] = c;
    }
    return o;
}
static int br_ser(int n, char *out, int o, int max);
static int br_ser_children(int n, char *out, int o, int max) { for (int c = wn[n].fc; c >= 0 && o < max - 40; c = wn[c].nx) o = br_ser(c, out, o, max); return o; }
static int br_ser(int n, char *out, int o, int max) {
    struct wn *e = &wn[n];
    if (e->ty == 2) return br_esc(out, o, max, wp + e->no, e->nl, 0);
    if (e->ty != 1) return o;
    if (e->tag == T_anon) return br_ser_children(n, out, o, max);
    const char *nm = e->tag ? w_tagname[e->tag] : wp + e->no;
    o += ksnprintf(out + o, max - o, "<%s", nm);
    for (int a = e->at; a >= 0 && o < max - 60; a = wat_[a].next) {
        int dup = 0;
        for (int b = e->at; b != a; b = wat_[b].next) if (wat_[b].nlen == wat_[a].nlen && !kmemcmp(wp + wat_[b].noff, wp + wat_[a].noff, (size_t)wat_[a].nlen)) dup = 1;
        if (dup) continue;
        o += ksnprintf(out + o, max - o, " %s=\"", wp + wat_[a].noff);
        o = br_esc(out, o, max, wp + wat_[a].voff, wat_[a].vlen, 1);
        out[o++] = '"';
    }
    out[o++] = '>';
    if (w_isvoid(e->tag, wp + e->no, e->nl)) return o;
    o = br_ser_children(n, out, o, max);
    o += ksnprintf(out + o, max - o, "</%s>", nm);
    return o;
}
static int br_text_raw(int n, char *out, int o, int max) {
    for (int c = wn[n].fc; c >= 0 && o < max - 2; c = wn[c].nx) {
        if (wn[c].ty == 2) { for (int i = 0; i < wn[c].nl && o < max - 2; i++) out[o++] = wp[wn[c].no + i] == 1 ? ' ' : wp[wn[c].no + i]; }
        else if (wn[c].ty == 1 && wn[c].s.disp != D_NONE + 99 && wn[c].tag != T_script && wn[c].tag != T_style) o = br_text_raw(c, out, o, max);
    }
    return o;
}
static void br_clear_children(int n) {
    for (int c = wn[n].fc; c >= 0; ) { int nx = wn[c].nx; w_unlink(c); w_free_subtree(c); c = nx; }
    wn[n].fc = wn[n].lc = -1;
}
static void br_set_inner(int n, const char *html, int l) {
    br_clear_children(n);
    if (wn[n].tag == T_textarea || wn[n].tag == T_title) { int t = w_mktext(html, l, 1); if (t >= 0) w_append(n, t); }
    else w_parse_frag(n, html, l);
    br_dirty = 1;
}
static void br_set_text(int n, const char *s, int l) {
    br_clear_children(n);
    if (l) { int t = w_mktext(s, l, 0); if (t >= 0) w_append(n, t); }
    br_dirty = 1;
}
/* insert the parsed fragment before 'ref' of parent */
static void br_insert_html(int parent, int ref, const char *html, int l) {
    int holder = w_mkel(T_div, "div", 3);
    if (holder < 0) return;
    w_parse_frag(holder, html, l);
    for (int c = wn[holder].fc; c >= 0; ) { int nx = wn[c].nx; w_unlink(c); w_insert_before(parent, c, ref); c = nx; }
    wn[holder].ty = 0; w_nfree = 1;
    br_dirty = 1;
}
static int br_match1(int n, const char *sel, int sl) {
    int sv = wscn, ok = 0;
    const char *p[16]; int pl[16];
    int np = w_split_commas(sel, sl, p, pl, 16);
    for (int i = 0; i < np && !ok; i++) {
        int spec, c0 = wscn, nc = w_parse_selector(p[i], pl[i], &spec);
        if (nc && w_match_chain(c0 + nc - 1, c0, n)) ok = 1;
        wscn = c0;
    }
    wscn = sv;
    return ok;
}
static int br_in_subtree(int root, int n) { for (; n >= 0; n = wn[n].par) if (n == root) return 1; return 0; }
static void br_query_walk(int n, int root, const char *sel, int sl, struct jv arr, int first, int *found) {
    for (int c = wn[n].fc; c >= 0 && *found < 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (br_match1(c, sel, sl)) { if (first) { *found = c; return; } js_arr_push(arr, br_elem(c)); }
        br_query_walk(c, root, sel, sl, arr, first, found);
    }
}
static struct jv br_query(int root, const char *sel, int first) {
    struct jv arr = first ? js_undef : js_new_arr(8); int found = -1;
    br_query_walk(root < 0 ? w_doc : root, root, sel, slen(sel), arr, first, &found);
    if (first) return br_elem(found);
    return arr;
}
static void br_bytag_walk(int n, const char *tag, struct jv arr) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (!kstrcmp(tag, "*") || w_ceq(wp + wn[c].no, wn[c].nl, tag)) js_arr_push(arr, br_elem(c));
        br_bytag_walk(c, tag, arr);
    }
}
static int br_hascls(int n, const char *cls) { int l; const char *a = w_at(n, "class", &l); return a && w_hastok(a, l, cls, slen(cls)); }
static void br_bycls_walk(int n, const char *cls, struct jv arr) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (br_hascls(c, cls)) js_arr_push(arr, br_elem(c));
        br_bycls_walk(c, cls, arr);
    }
}
static void br_class_edit(int n, const char *cls, int mode, int *has) {       /* 0 add 1 remove 2 toggle 3 test */
    char out[300]; int o = 0, found = 0, cl = slen(cls);
    int l; const char *cur = w_at(n, "class", &l); if (!cur) { cur = ""; l = 0; }
    for (int i = 0; i < l;) {
        while (i < l && w_isws(cur[i])) i++;
        int st = i; while (i < l && !w_isws(cur[i])) i++;
        int tl = i - st; if (!tl) break;
        if (tl == cl && !kmemcmp(cur + st, cls, (size_t)cl)) { found = 1; if (mode == 1 || mode == 2) continue; }
        if (o + tl + 1 < (int)sizeof out) { memcpy(out + o, cur + st, (size_t)tl); o += tl; out[o++] = ' '; }
    }
    if (!found && (mode == 0 || mode == 2) && o + cl + 1 < (int)sizeof out) { memcpy(out + o, cls, (size_t)cl); o += cl; out[o++] = ' '; }
    while (o && out[o - 1] == ' ') o--;
    *has = found;
    if (mode == 3) return;
    w_at_set(n, "class", out, o); br_dirty = 1;
}
static void br_camel_to_css(char *dst, int max, const char *src) {
    int o = 0;
    for (int i = 0; src[i] && o < max - 2; i++) {
        if (src[i] >= 'A' && src[i] <= 'Z') { dst[o++] = '-'; dst[o++] = (char)(src[i] + 32); } else dst[o++] = src[i];
    }
    dst[o] = 0;
}
/* inline style kept as the style attribute: "prop:value;" list */
static void br_style_set(int n, const char *prop, const char *val) {
    char out[400]; int o = 0, pl = slen(prop), l; const char *cur = w_at(n, "style", &l); if (!cur) { cur = ""; l = 0; }
    for (int i = 0; i < l;) {
        int st = i; while (i < l && cur[i] != ';') i++;
        int tl = i - st; if (i < l) i++;
        int k = 0; while (k < tl && w_isws(cur[st + k])) k++;
        if (tl - k > pl && !kmemcmp(cur + st + k, prop, (size_t)pl) && (cur[st + k + pl] == ':' || cur[st + k + pl] == ' ')) continue;
        if (tl > 0 && o + tl + 1 < (int)sizeof out) { memcpy(out + o, cur + st, (size_t)tl); o += tl; out[o++] = ';'; }
    }
    if (val[0]) { int al = ksnprintf(out + o, (int)sizeof out - o, "%s:%s;", prop, val); if (al > 0 && o + al < (int)sizeof out) o += al; }
    w_at_set(n, "style", out, o); br_dirty = 1;
}
static int br_style_get(int n, const char *prop, const char **v) {
    int l; const char *cur = w_at(n, "style", &l); int pl = slen(prop);
    if (!cur) return 0;
    for (int i = 0; i < l;) {
        int st = i; while (i < l && cur[i] != ';') i++;
        int tl = i - st; if (i < l) i++;
        int k = 0; while (k < tl && w_isws(cur[st + k])) k++;
        if (tl - k > pl && !kmemcmp(cur + st + k, prop, (size_t)pl) && cur[st + k + pl] == ':') { int a = st + k + pl + 1; while (a < st + tl && w_isws(cur[a])) a++; *v = cur + a; return st + tl - a; }
    }
    return 0;
}
static void br_nav_to(const char *u) { kstrcpy(br_nav, u, sizeof br_nav); }
static void br_set_attr(int n, const char *k, const char *v, int vl) {
    w_at_set(n, k, v, vl);
    if (!kstrcmp(k, "checked")) wn[n].fl |= WF_CHECKED;
    if (!kstrcmp(k, "disabled")) wn[n].fl |= WF_DISABLED;
    br_dirty = 1;
}
static int br_clone(int n, int deep) {
    if (wn[n].ty == 2) return w_mktext(wp + wn[n].no, wn[n].nl, 0);
    int c = w_mkel(wn[n].tag, wp + wn[n].no, wn[n].nl);
    if (c < 0) return -1;
    for (int a = wn[n].at; a >= 0; a = wat_[a].next) {
        int dup = 0; for (int b = wn[n].at; b != a; b = wat_[b].next) if (wat_[b].nlen == wat_[a].nlen && !kmemcmp(wp + wat_[b].noff, wp + wat_[a].noff, (size_t)wat_[a].nlen)) dup = 1;
        if (!dup) w_at_add(c, wp + wat_[a].noff, wat_[a].nlen, wp + wat_[a].voff, wat_[a].vlen, 0);
    }
    wn[c].fl = wn[n].fl;
    if (deep) for (int k = wn[n].fc; k >= 0; k = wn[k].nx) { int d = br_clone(k, 1); if (d >= 0) w_append(c, d); }
    return c;
}
static int br_title_node(void) { for (int n = 1; n < wnn; n++) if (wn[n].ty == 1 && wn[n].tag == T_title && br_attached(n)) return n; return -1; }

/* dispatch an event to a node and its ancestors; returns 1 if a handler prevented the default action */
static int br_js_busy;
static int br_fire(int node, int type, int keych) {
    if (!br_js_on || node < 0 || br_js_busy) return 0;
    int prevented = 0;
    br_js_busy = 1;
    struct jv ev = js_new_obj();
    js_obj_set(ev, js_intern_c("target"), br_elem(node)); js_obj_set(ev, js_intern_c("type"), js_s(br_evname[type]));
    if (keych) {
        char kb[12];
        if (keych >= 32 && keych < 127) { kb[0] = (char)keych; kb[1] = 0; } else kstrcpy(kb, keych == '\n' ? "Enter" : keych == '\b' ? "Backspace" : keych == K_UP ? "ArrowUp" : keych == K_DOWN ? "ArrowDown" : keych == K_LEFT ? "ArrowLeft" : keych == K_RIGHT ? "ArrowRight" : keych == K_ESC ? "Escape" : keych == '\t' ? "Tab" : "Unidentified", sizeof kb);
        js_obj_set(ev, js_intern_c("key"), js_str(kb));
    }
    int bubbles = type != BE_FOCUS && type != BE_BLUR;
    for (int n = node; n >= 0; n = bubbles ? wn[n].par : -1) {
        if (wn[n].ty != 1) continue;
        struct jv self = br_elem(n);
        char an[12]; ksnprintf(an, sizeof an, "on%s", br_evname[type]);
        int cl; const char *code = w_at(n, an, &cl);
        if (code && cl) { js_prevent = 0; if (js_run_handler_code(code, cl, self)) br_jserror(); if (js_prevent) prevented = 1; br_dirty = 1; }
        for (int i = 0; i < br_nevh; i++) if (br_evh[i].node == n && br_evh[i].type == type) {
            struct jv args[1]; args[0] = ev;
            if (js_call_handler(br_evh[i].fn, self, args, 1)) br_jserror();
            if (js_prevent) prevented = 1;
            br_dirty = 1;
        }
    }
    br_js_busy = 0;
    return prevented;
}
static void br_add_listener(int node, int type, struct jv fn) {
    if (type < 0 || !js_is_fn(fn)) return;
    for (int i = 0; i < br_nevh; i++) if (br_evh[i].node == node && br_evh[i].type == type && br_evh[i].fn.n == fn.n) return;
    if (br_nevh < BR_EVH) { br_evh[br_nevh].node = node; br_evh[br_nevh].type = (u8)type; br_evh[br_nevh].fn = fn; br_nevh++; }
}
static void br_scroll_to_node(int n);
static int br_js_get(struct jv o, const char *p, struct jv *out) {
    int idx = (int)o.n; char tmp[600];
    if (o.t == JT_ELEM) {
        if (!br_node_ok(idx)) return 0;
        struct wn *e = &wn[idx];
        if (e->ty == 2) {
            if (!kstrcmp(p, "textContent") || !kstrcmp(p, "nodeValue") || !kstrcmp(p, "data") || !kstrcmp(p, "innerText")) { br_jv_str(out, wp + e->no, e->nl); return 1; }
            if (!kstrcmp(p, "parentNode") || !kstrcmp(p, "parentElement")) { *out = br_elem(e->par); return 1; }
            if (!kstrcmp(p, "nodeName")) { br_jv_str(out, "#text", 5); return 1; }
            return 0;
        }
        if (!kstrcmp(p, "id") || !kstrcmp(p, "className") || !kstrcmp(p, "href") || !kstrcmp(p, "src") || !kstrcmp(p, "title") || !kstrcmp(p, "type") || !kstrcmp(p, "name") ||
            !kstrcmp(p, "placeholder") || !kstrcmp(p, "alt") || !kstrcmp(p, "action") || !kstrcmp(p, "method") || !kstrcmp(p, "htmlFor") || !kstrcmp(p, "target") || !kstrcmp(p, "rel")) {
            const char *k = !kstrcmp(p, "className") ? "class" : !kstrcmp(p, "htmlFor") ? "for" : p;
            int l; const char *a = w_at(idx, k, &l); br_jv_str(out, a ? a : "", a ? l : 0); return 1;
        }
        if (!kstrcmp(p, "tagName") || !kstrcmp(p, "nodeName")) { char t[24]; int l = e->nl > 22 ? 22 : e->nl; for (int i = 0; i < l; i++) { char c = wp[e->no + i]; t[i] = (c >= 'a' && c <= 'z') ? (char)(c - 32) : c; } t[l] = 0; br_jv_str(out, t, l); return 1; }
        if (!kstrcmp(p, "innerHTML")) { static char hb[8192]; int l = br_ser_children(idx, hb, 0, (int)sizeof hb); br_jv_str(out, hb, l); return 1; }
        if (!kstrcmp(p, "outerHTML")) { static char hb[8192]; int l = br_ser(idx, hb, 0, (int)sizeof hb); br_jv_str(out, hb, l); return 1; }
        if (!kstrcmp(p, "textContent") || !kstrcmp(p, "innerText")) { static char tb[4096]; int l = br_text_raw(idx, tb, 0, (int)sizeof tb); br_jv_str(out, tb, l); return 1; }
        if (!kstrcmp(p, "value")) { int l; const char *v = w_get_value(idx, &l); br_jv_str(out, v, l); return 1; }
        if (!kstrcmp(p, "checked")) { *out = js_bool((e->fl & WF_CHECKED) != 0); return 1; }
        if (!kstrcmp(p, "disabled")) { *out = js_bool(w_disabled(idx)); return 1; }
        if (!kstrcmp(p, "hidden")) { *out = js_bool(w_has(idx, "hidden")); return 1; }
        if (!kstrcmp(p, "selectedIndex")) { *out = js_num_i(e->tag == T_select ? w_sel_cur(idx) : -1); return 1; }
        if (!kstrcmp(p, "style")) { *out = js_mk(JT_STYLE, idx); return 1; }
        if (!kstrcmp(p, "classList")) { *out = js_mk(JT_STYLE, ((js_s64)1 << 24) | idx); return 1; }
        if (!kstrcmp(p, "parentNode") || !kstrcmp(p, "parentElement")) { *out = br_elem(e->par == w_doc ? -1 : e->par); return 1; }
        if (!kstrcmp(p, "children") || !kstrcmp(p, "childNodes")) {
            struct jv arr = js_new_arr(8); int el = p[1] == 'h';
            for (int c = e->fc; c >= 0; c = wn[c].nx) if (!el || wn[c].ty == 1) js_arr_push(arr, br_elem(c));
            *out = arr; return 1;
        }
        if (!kstrcmp(p, "firstChild") || !kstrcmp(p, "firstElementChild")) { int c = e->fc; if (p[5] == 'E') while (c >= 0 && wn[c].ty != 1) c = wn[c].nx; *out = br_elem(c); return 1; }
        if (!kstrcmp(p, "lastChild") || !kstrcmp(p, "lastElementChild")) { int c = e->lc; if (p[4] == 'E') while (c >= 0 && wn[c].ty != 1) c = wn[c].pv; *out = br_elem(c); return 1; }
        if (!kstrcmp(p, "nextSibling") || !kstrcmp(p, "nextElementSibling")) { int c = e->nx; if (p[4] == 'E') while (c >= 0 && wn[c].ty != 1) c = wn[c].nx; *out = br_elem(c); return 1; }
        if (!kstrcmp(p, "previousSibling") || !kstrcmp(p, "previousElementSibling")) { int c = e->pv; if (p[8] == 'E') while (c >= 0 && wn[c].ty != 1) c = wn[c].pv; *out = br_elem(c); return 1; }
        if (!kstrcmp(p, "offsetWidth") || !kstrcmp(p, "clientWidth")) { *out = js_num_i(e->w); return 1; }
        if (!kstrcmp(p, "offsetHeight") || !kstrcmp(p, "clientHeight")) { *out = js_num_i(e->h); return 1; }
        if (!kstrcmp(p, "offsetTop")) { *out = js_num_i(e->y); return 1; }
        if (!kstrcmp(p, "offsetLeft")) { *out = js_num_i(e->x); return 1; }
        if (!kstrcmp(p, "scrollTop")) { *out = js_num_i(idx == w_html || idx == w_body ? br_scroll : 0); return 1; }
        if (!kstrcmp(p, "onclick") || !kstrcmp(p, "oninput") || !kstrcmp(p, "onchange") || !kstrcmp(p, "onsubmit")) {
            int t = br_evtype(p); *out = js_mk(JT_NULL, 0);
            for (int i = 0; i < br_nevh; i++) if (br_evh[i].node == idx && br_evh[i].type == t) { *out = br_evh[i].fn; break; }
            return 1;
        }
        if (!kstrcmp(p, "options")) { struct jv arr = js_new_arr(8); int cnt = w_sel_count(idx); for (int i = 0; i < cnt; i++) js_arr_push(arr, br_elem(w_sel_opt(idx, i))); *out = arr; return 1; }
        (void)tmp;
        return 0;
    }
    if (o.t == JT_STYLE) {
        int kind = (int)(o.n >> 24), id2 = (int)(o.n & 0xFFFFFF);
        if (kind) { if (!kstrcmp(p, "length")) { *out = js_num_i(0); return 1; } return 0; }
        char prop[48]; br_camel_to_css(prop, sizeof prop, p);
        const char *v; int l = br_style_get(id2, prop, &v);
        br_jv_str(out, l ? v : "", l); return 1;
    }
    if (o.t == JT_DOC) {
        if (!kstrcmp(p, "title")) { int t = br_title_node(); static char tb[200]; int l = t >= 0 ? br_text_raw(t, tb, 0, (int)sizeof tb) : 0; br_jv_str(out, tb, l); return 1; }
        if (!kstrcmp(p, "body")) { *out = br_elem(w_body); return 1; }
        if (!kstrcmp(p, "documentElement")) { *out = br_elem(w_html); return 1; }
        if (!kstrcmp(p, "head")) { for (int c = wn[w_html].fc; c >= 0; c = wn[c].nx) if (wn[c].tag == T_head) { *out = br_elem(c); return 1; } *out = js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(p, "readyState")) { br_jv_str(out, "complete", 8); return 1; }
        if (!kstrcmp(p, "cookie") || !kstrcmp(p, "referrer")) { br_jv_str(out, "", 0); return 1; }
        if (!kstrcmp(p, "URL") || !kstrcmp(p, "documentURI")) { br_jv_str(out, br_page_url, slen(br_page_url)); return 1; }
        if (!kstrcmp(p, "location")) { *out = js_mk(JT_LOC, 0); return 1; }
        if (!kstrcmp(p, "activeElement")) { *out = br_elem(w_foc >= 0 ? w_foc : w_body); return 1; }
        return 0;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(p, "innerWidth") || !kstrcmp(p, "outerWidth")) { *out = js_num_i(br_vieww()); return 1; }
        if (!kstrcmp(p, "innerHeight") || !kstrcmp(p, "outerHeight")) { *out = js_num_i(br_viewh()); return 1; }
        if (!kstrcmp(p, "scrollY") || !kstrcmp(p, "pageYOffset")) { *out = js_num_i(br_scroll); return 1; }
        if (!kstrcmp(p, "location")) { *out = js_mk(JT_LOC, 0); return 1; }
        if (!kstrcmp(p, "document")) { *out = js_mk(JT_DOC, 0); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        const char *u = br_page_url; int https = n_starts(u, "https://"); const char *h = u + (https ? 8 : n_starts(u, "http://") ? 7 : 0);
        int hl = 0; while (h[hl] && h[hl] != '/' && h[hl] != '?' && h[hl] != '#') hl++;
        const char *pa = h + hl; int pl = 0; while (pa[pl] && pa[pl] != '?' && pa[pl] != '#') pl++;
        const char *se = pa + pl; int sl = 0; while (se[sl] && se[sl] != '#') sl++;
        if (!kstrcmp(p, "href")) { br_jv_str(out, u, slen(u)); return 1; }
        if (!kstrcmp(p, "host") || !kstrcmp(p, "hostname")) { int l = hl; if (!kstrcmp(p, "hostname")) for (int k = 0; k < hl; k++) if (h[k] == ':') { l = k; break; } br_jv_str(out, h, l); return 1; }
        if (!kstrcmp(p, "pathname")) { if (pl) br_jv_str(out, pa, pl); else br_jv_str(out, "/", 1); return 1; }
        if (!kstrcmp(p, "search")) { br_jv_str(out, se, sl); return 1; }
        if (!kstrcmp(p, "protocol")) { br_jv_str(out, https ? "https:" : "http:", https ? 6 : 5); return 1; }
        if (!kstrcmp(p, "origin")) { ksnprintf(tmp, sizeof tmp, "%s//", https ? "https:" : "http:"); int o2 = slen(tmp); memcpy(tmp + o2, h, (size_t)hl); tmp[o2 + hl] = 0; br_jv_str(out, tmp, slen(tmp)); return 1; }
        return 0;
    }
    return 0;
}
static int br_js_set(struct jv o, const char *p, struct jv v) {
    int idx = (int)o.n;
    if (o.t == JT_ELEM) {
        if (!br_node_ok(idx)) return 0;
        struct wn *e = &wn[idx];
        struct jv sv = (v.t == JT_STR) ? v : js_tostr(v);
        const char *s = js_cs(sv); int sl = slen(s);
        if (e->ty == 2) { if (!kstrcmp(p, "textContent") || !kstrcmp(p, "nodeValue") || !kstrcmp(p, "data")) { int o2 = w_pool_add(s, sl); if (o2 >= 0) { e->no = o2; e->nl = sl; } br_dirty = 1; } return 1; }
        if (!kstrcmp(p, "innerHTML")) { br_set_inner(idx, s, sl); return 1; }
        if (!kstrcmp(p, "textContent") || !kstrcmp(p, "innerText")) { br_set_text(idx, s, sl); return 1; }
        if (!kstrcmp(p, "className")) { br_set_attr(idx, "class", s, sl); return 1; }
        if (!kstrcmp(p, "htmlFor")) { br_set_attr(idx, "for", s, sl); return 1; }
        if (!kstrcmp(p, "value")) { w_set_value(idx, s, sl); br_dirty = 1; return 1; }
        if (!kstrcmp(p, "checked")) { if (js_truthy(v)) e->fl |= WF_CHECKED; else e->fl &= (u8)~WF_CHECKED; br_dirty = 1; return 1; }
        if (!kstrcmp(p, "disabled")) { if (js_truthy(v)) { e->fl |= WF_DISABLED; w_at_set(idx, "disabled", "", 0); } else { e->fl &= (u8)~WF_DISABLED; w_at_del(idx, "disabled"); } br_dirty = 1; return 1; }
        if (!kstrcmp(p, "hidden")) { if (js_truthy(v)) w_at_set(idx, "hidden", "", 0); else w_at_del(idx, "hidden"); br_dirty = 1; return 1; }
        if (!kstrcmp(p, "selectedIndex")) { e->ex = (int)(v.n / JS_ONE) + 1; br_dirty = 1; return 1; }
        if (!kstrcmp(p, "style")) { w_at_set(idx, "style", s, sl); br_dirty = 1; return 1; }
        if (!kstrcmp(p, "onclick") || !kstrcmp(p, "oninput") || !kstrcmp(p, "onchange") || !kstrcmp(p, "onsubmit") || !kstrcmp(p, "onkeydown")) {
            int t = br_evtype(p);
            for (int i = 0; i < br_nevh; i++) if (br_evh[i].node == idx && br_evh[i].type == t) { br_evh[i].node = -1; }
            if (js_is_fn(v)) br_add_listener(idx, t, v);
            return 1;
        }
        if (!kstrcmp(p, "id") || !kstrcmp(p, "href") || !kstrcmp(p, "src") || !kstrcmp(p, "title") || !kstrcmp(p, "type") || !kstrcmp(p, "name") || !kstrcmp(p, "placeholder") ||
            !kstrcmp(p, "alt") || !kstrcmp(p, "action") || !kstrcmp(p, "method") || !kstrcmp(p, "target") || !kstrcmp(p, "rel")) { br_set_attr(idx, p, s, sl); return 1; }
        return 1;
    }
    if (o.t == JT_STYLE) {
        int kind = (int)(o.n >> 24), id2 = (int)(o.n & 0xFFFFFF);
        if (kind) return 1;
        struct jv sv = (v.t == JT_STR) ? v : js_tostr(v);
        if (!kstrcmp(p, "cssText")) { w_at_set(id2, "style", js_cs(sv), slen(js_cs(sv))); br_dirty = 1; return 1; }
        char prop[48]; br_camel_to_css(prop, sizeof prop, p);
        br_style_set(id2, prop, js_cs(sv)); return 1;
    }
    if (o.t == JT_DOC) {
        if (!kstrcmp(p, "title")) {
            struct jv sv = js_tostr(v); kstrcpy(br_title, js_cs(sv), sizeof br_title); kstrcpy(br_jstitle, js_cs(sv), sizeof br_jstitle); br_set_title();
            int t = br_title_node(); if (t >= 0) br_set_text(t, js_cs(sv), slen(js_cs(sv)));
            return 1;
        }
        return 1;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(p, "onload")) { if (js_is_fn(v) && br_loadq_n < 8) br_loadq[br_loadq_n++] = v; return 1; }
        if (!kstrcmp(p, "location")) { struct jv sv = js_tostr(v); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        if (!kstrcmp(p, "href") || !kstrcmp(p, "pathname") || !kstrcmp(p, "search")) { struct jv sv = js_tostr(v); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); }
        return 1;
    }
    return 0;
}
static void br_do_click(int target);
static int br_js_call(struct jv o, const char *m, struct jv *a, int n, struct jv *res) {
    char tmp[1200]; *res = js_undef;
    if (o.t == JT_DOC) {
        if (!kstrcmp(m, "getElementById") && n) { struct jv sv = js_tostr(a[0]); *res = br_elem(br_find_id(js_cs(sv))); return 1; }
        if (!kstrcmp(m, "querySelector") && n) { struct jv sv = js_tostr(a[0]); *res = br_query(-1, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "querySelectorAll") && n) { struct jv sv = js_tostr(a[0]); *res = br_query(-1, js_cs(sv), 0); return 1; }
        if (!kstrcmp(m, "getElementsByClassName") && n) { struct jv sv = js_tostr(a[0]); struct jv arr = js_new_arr(8); br_bycls_walk(w_doc, js_cs(sv), arr); *res = arr; return 1; }
        if (!kstrcmp(m, "getElementsByTagName") && n) { struct jv sv = js_tostr(a[0]); struct jv arr = js_new_arr(8); br_bytag_walk(w_doc, js_cs(sv), arr); *res = arr; return 1; }
        if (!kstrcmp(m, "createElement")) {
            struct jv sv = n ? js_tostr(a[0]) : js_s("div"); const char *t = js_cs(sv);
            int e = w_mkel(w_tagid(t, slen(t)), t, slen(t));
            if (e < 0) { js_throw_err("RangeError", "too many elements"); return 1; }
            *res = br_elem(e); return 1;
        }
        if (!kstrcmp(m, "createTextNode")) {
            struct jv sv = n ? js_tostr(a[0]) : js_s(""); int t = w_mktext(js_cs(sv), slen(js_cs(sv)), 0);
            if (t < 0) { js_throw_err("RangeError", "too many elements"); return 1; }
            *res = br_elem(t); return 1;
        }
        if (!kstrcmp(m, "write") || !kstrcmp(m, "writeln")) {
            for (int i = 0; i < n; i++) { struct jv sv = js_tostr(a[i]); int l = slen(js_cs(sv)); if (br_wn + l + 2 < (int)sizeof br_wbuf) { memcpy(br_wbuf + br_wn, js_cs(sv), (size_t)l); br_wn += l; } }
            if (m[5] == 'l' && br_wn + 1 < (int)sizeof br_wbuf) br_wbuf[br_wn++] = '\n';
            if (br_swrite_after_load) { br_insert_html(w_body, -1, br_wbuf, br_wn); br_wn = 0; }
            return 1;
        }
        if (!kstrcmp(m, "addEventListener") && n > 1) {
            struct jv t = js_tostr(a[0]);
            if ((!kstrcmp(js_cs(t), "DOMContentLoaded") || !kstrcmp(js_cs(t), "load")) && js_is_fn(a[1]) && br_loadq_n < 8) br_loadq[br_loadq_n++] = a[1];
            else br_add_listener(w_body, br_evtype(js_cs(t)), a[1]);
            return 1;
        }
        if (!kstrcmp(m, "removeEventListener") || !kstrcmp(m, "hasFocus")) return 1;
        return 0;
    }
    if (o.t == JT_WIN) {
        if (!kstrcmp(m, "addEventListener") && n > 1) {
            struct jv t = js_tostr(a[0]);
            if ((!kstrcmp(js_cs(t), "DOMContentLoaded") || !kstrcmp(js_cs(t), "load")) && js_is_fn(a[1]) && br_loadq_n < 8) br_loadq[br_loadq_n++] = a[1];
            return 1;
        }
        if (!kstrcmp(m, "scrollTo") && n) { br_scroll = (int)(a[n > 1 ? 1 : 0].n / JS_ONE); br_dirty = 1; return 1; }
        if (!kstrcmp(m, "removeEventListener") || !kstrcmp(m, "focus") || !kstrcmp(m, "blur") || !kstrcmp(m, "close")) return 1;
        if (!kstrcmp(m, "open") && n) { struct jv sv = js_tostr(a[0]); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_LOC) {
        if (!kstrcmp(m, "reload")) { br_nav_to(br_page_url); return 1; }
        if ((!kstrcmp(m, "assign") || !kstrcmp(m, "replace")) && n) { struct jv sv = js_tostr(a[0]); char u[330]; url_join(br_page_url, js_cs(sv), u, sizeof u); br_nav_to(u); return 1; }
        return 0;
    }
    if (o.t == JT_STYLE && (o.n >> 24) == 1) {                      /* element.classList */
        int idx = (int)(o.n & 0xFFFFFF), has = 0;
        if (n < 1) return 1;
        struct jv sv = js_tostr(a[0]);
        if (!kstrcmp(m, "add")) { br_class_edit(idx, js_cs(sv), 0, &has); return 1; }
        if (!kstrcmp(m, "remove")) { br_class_edit(idx, js_cs(sv), 1, &has); return 1; }
        if (!kstrcmp(m, "toggle")) { br_class_edit(idx, js_cs(sv), 2, &has); *res = js_bool(!has); return 1; }
        if (!kstrcmp(m, "contains")) { br_class_edit(idx, js_cs(sv), 3, &has); *res = js_bool(has); return 1; }
        return 0;
    }
    if (o.t == JT_ELEM) {
        int idx = (int)o.n;
        if (!br_node_ok(idx)) return 0;
        if (wn[idx].ty == 2) return 0;
        if (!kstrcmp(m, "getAttribute") && n) { struct jv sv = js_tostr(a[0]); char k[40]; kstrcpy(k, js_cs(sv), sizeof k); for (char *c = k; *c; c++) *c = klower(*c); int l; const char *v = w_at(idx, k, &l); if (v) br_jv_str(res, v, l); else *res = js_mk(JT_NULL, 0); return 1; }
        if (!kstrcmp(m, "hasAttribute") && n) { struct jv sv = js_tostr(a[0]); *res = js_bool(w_has(idx, js_cs(sv))); return 1; }
        if (!kstrcmp(m, "setAttribute") && n > 1) { struct jv k = js_tostr(a[0]), v = js_tostr(a[1]); char kk[40]; kstrcpy(kk, js_cs(k), sizeof kk); for (char *c = kk; *c; c++) *c = klower(*c); br_set_attr(idx, kk, js_cs(v), slen(js_cs(v))); return 1; }
        if (!kstrcmp(m, "removeAttribute") && n) { struct jv k = js_tostr(a[0]); w_at_del(idx, js_cs(k)); if (!kstrcmp(js_cs(k), "checked")) wn[idx].fl &= (u8)~WF_CHECKED; if (!kstrcmp(js_cs(k), "disabled")) wn[idx].fl &= (u8)~WF_DISABLED; br_dirty = 1; return 1; }
        if (!kstrcmp(m, "addEventListener") && n > 1) { struct jv t = js_tostr(a[0]); br_add_listener(idx, br_evtype(js_cs(t)), a[1]); return 1; }
        if (!kstrcmp(m, "removeEventListener") && n > 1) { struct jv t = js_tostr(a[0]); int ty = br_evtype(js_cs(t)); for (int i = 0; i < br_nevh; i++) if (br_evh[i].node == idx && br_evh[i].type == ty && br_evh[i].fn.n == a[1].n) br_evh[i].node = -1; return 1; }
        if (!kstrcmp(m, "appendChild") || !kstrcmp(m, "append") || !kstrcmp(m, "prepend") || !kstrcmp(m, "insertBefore") || !kstrcmp(m, "replaceChild")) {
            int ins = !kstrcmp(m, "insertBefore"), rep = !kstrcmp(m, "replaceChild"), pre = !kstrcmp(m, "prepend");
            int cnt = (ins || rep) ? (n ? 1 : 0) : n;
            for (int i = 0; i < cnt; i++) {
                int c = -1;
                if (a[i].t == JT_ELEM) c = (int)a[i].n;
                else if (a[i].t == JT_STR) c = w_mktext(js_cs(a[i]), slen(js_cs(a[i])), 0);
                if (!br_node_ok(c) || c == idx || br_in_subtree(c, idx)) continue;
                int ref = -1;
                if (ins && n > 1 && a[1].t == JT_ELEM) ref = (int)a[1].n;
                if (rep && n > 1 && a[1].t == JT_ELEM) { ref = (int)a[1].n; int c2 = ref; ref = wn[c2].nx; w_unlink(c2); }
                if (pre) ref = wn[idx].fc;
                w_unlink(c);
                if (ref >= 0 && wn[ref].par == idx) w_insert_before(idx, c, ref); else w_append(idx, c);
            }
            br_dirty = 1;
            if (n) *res = (rep && n > 1) ? a[1] : a[0];
            return 1;
        }
        if (!kstrcmp(m, "remove")) { if (wn[idx].par >= 0) w_unlink(idx); br_dirty = 1; return 1; }
        if (!kstrcmp(m, "removeChild") && n && a[0].t == JT_ELEM) { int c = (int)a[0].n; if (br_node_ok(c) && wn[c].par == idx) w_unlink(c); br_dirty = 1; *res = a[0]; return 1; }
        if (!kstrcmp(m, "cloneNode")) { int c = br_clone(idx, n && js_truthy(a[0])); *res = br_elem(c); return 1; }
        if (!kstrcmp(m, "contains") && n && a[0].t == JT_ELEM) { *res = js_bool(br_in_subtree(idx, (int)a[0].n)); return 1; }
        if (!kstrcmp(m, "matches") && n) { struct jv sv = js_tostr(a[0]); *res = js_bool(br_match1(idx, js_cs(sv), slen(js_cs(sv)))); return 1; }
        if (!kstrcmp(m, "closest") && n) { struct jv sv = js_tostr(a[0]); int c = idx; while (c >= 0 && wn[c].ty == 1 && !br_match1(c, js_cs(sv), slen(js_cs(sv)))) c = wn[c].par; *res = br_elem(c >= 0 && wn[c].ty == 1 ? c : -1); return 1; }
        if (!kstrcmp(m, "click")) { br_do_click(idx); return 1; }
        if (!kstrcmp(m, "focus")) { if (w_is_focusable(idx)) { w_set_focus(idx); br_dirty = 1; } return 1; }
        if (!kstrcmp(m, "blur")) { if (w_foc == idx) { w_set_focus(-1); br_dirty = 1; } return 1; }
        if (!kstrcmp(m, "select")) return 1;
        if (!kstrcmp(m, "scrollIntoView")) { br_scroll_to_node(idx); return 1; }
        if (!kstrcmp(m, "submit")) { int f = idx; if (wn[f].tag != T_form) f = w_form_of(f); if (f >= 0) { char url[330], q[1100]; int post = 0; w_act_kind = WA_NONE; int k = w_submit_form(f, url, sizeof url, q, sizeof q, &post); if (k == WA_SUBMIT) { char full[420]; url_join(br_page_url, url, full, sizeof full); if (!post) { int l = slen(full); ksnprintf(full + l, (int)sizeof full - l, "%s%s", kmemcmp("?", "?", 1) || 1 ? (full[0] && 0 ? "" : "") : "", ""); } kstrcpy(br_nav, full, sizeof br_nav); } } return 1; }
        if (!kstrcmp(m, "reset")) { if (wn[idx].tag == T_form) { w_form_reset(idx); br_dirty = 1; } return 1; }
        if (!kstrcmp(m, "getBoundingClientRect")) {
            struct jv r = js_new_obj(); struct wn *e = &wn[idx];
            js_obj_set(r, js_intern_c("left"), js_num_i(e->x)); js_obj_set(r, js_intern_c("top"), js_num_i(e->y - br_scroll));
            js_obj_set(r, js_intern_c("width"), js_num_i(e->w)); js_obj_set(r, js_intern_c("height"), js_num_i(e->h));
            js_obj_set(r, js_intern_c("right"), js_num_i(e->x + e->w)); js_obj_set(r, js_intern_c("bottom"), js_num_i(e->y + e->h - br_scroll));
            *res = r; return 1;
        }
        if (!kstrcmp(m, "querySelector") && n) { struct jv sv = js_tostr(a[0]); *res = br_query(idx, js_cs(sv), 1); return 1; }
        if (!kstrcmp(m, "querySelectorAll") && n) { struct jv sv = js_tostr(a[0]); *res = br_query(idx, js_cs(sv), 0); return 1; }
        if (!kstrcmp(m, "getElementsByClassName") && n) { struct jv sv = js_tostr(a[0]); struct jv arr = js_new_arr(8); br_bycls_walk(idx, js_cs(sv), arr); *res = arr; return 1; }
        if (!kstrcmp(m, "getElementsByTagName") && n) { struct jv sv = js_tostr(a[0]); struct jv arr = js_new_arr(8); br_bytag_walk(idx, js_cs(sv), arr); *res = arr; return 1; }
        if (!kstrcmp(m, "insertAdjacentHTML") && n > 1) {
            struct jv w = js_tostr(a[0]), h = js_tostr(a[1]); const char *where = js_cs(w);
            int par = idx, ref = -1;
            if (!kstrcmp(where, "beforebegin")) { par = wn[idx].par; ref = idx; } else if (!kstrcmp(where, "afterbegin")) ref = wn[idx].fc;
            else if (!kstrcmp(where, "afterend")) { par = wn[idx].par; ref = wn[idx].nx; }
            if (par >= 0) br_insert_html(par, ref, js_cs(h), slen(js_cs(h)));
            return 1;
        }
        (void)tmp;
        return 0;
    }
    return 0;
}
static void br_h_console(const char *s) { tputs(s); tputs("\n"); }
static void br_h_alert(const char *s) { kstrcpy(br_alert, s, sizeof br_alert); tputs("[alert] "); tputs(s); tputs("\n"); ksnprintf(br_status, sizeof br_status, "Alert: %s", s); }
static u32 br_h_now(void) { return ticks * 10u; }
static u32 br_h_rnd(void) { return net_rand(); }
static int br_h_date(int *f) {
    struct rtc t; rtc_read(&t);
    static const int tb[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    int y = t.y; if (t.mo < 3) y--;
    f[0] = t.y; f[1] = t.mo; f[2] = t.d; f[3] = t.h; f[4] = t.m; f[5] = t.s;
    f[6] = (y + y / 4 - y / 100 + y / 400 + tb[(t.mo >= 1 && t.mo <= 12 ? t.mo : 1) - 1] + t.d) % 7;
    return 1;
}
static struct jshost br_host = { br_js_get, br_js_set, br_js_call, br_h_console, br_h_alert, br_h_now, br_h_rnd, br_h_date };

/* ---------------------------- style sheets and layout ---------------------------- */
static int br_res_of_node(int n) { for (int i = 0; i < br_nres; i++) if (br_res[i].node == n && br_res[i].kind != 2) return i; return -1; }
static void br_sheets_walk(int n) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (wn[c].tag == T_style) {
            int l; const char *m = w_at(c, "media", &l);
            if (m && w_ci_find(m, l, 0, "print") >= 0 && w_ci_find(m, l, 0, "screen") < 0) continue;
            for (int t = wn[c].fc; t >= 0; t = wn[t].nx) if (wn[t].ty == 2) w_css_parse(wp + wn[t].no, wn[t].nl, 1);
        } else if (wn[c].tag == T_link) {
            int r = br_res_of_node(c);
            if (r >= 0 && br_res[r].state == 1) w_css_parse((const char *)br_resbuf + br_res[r].off, (int)br_res[r].len, 1);
        }
        br_sheets_walk(c);
    }
}
static void br_build_css(void) { w_load_ua(); br_sheets_walk(w_doc); }
static int br_maxscroll(void) { int m = w_doc_h - br_viewh(); return m < 0 ? 0 : m; }
static void br_clamp_scroll(void) {
    int mx = w_doc_h - br_viewh(); if (mx < 0) mx = 0;
    if (br_scroll > mx) br_scroll = mx;
    if (br_scroll < 0) br_scroll = 0;
}
static void br_layout(int reparse) {
    br_lw = br_vieww(); br_lvh = br_viewh();
    if (reparse) br_build_css();
    w_vw = br_lw; w_vh = br_lvh;
    w_cascade_all(); w_wrap_flex_text();
    w_layout_doc(br_lw, br_lvh);
    br_clamp_scroll();
    br_dirty = 0; w_restyle = 0;
}
static void br_apply_title(void) {
    int t = br_title_node(); static char tb[100];
    br_title[0] = 0;
    if (t >= 0) { int l = br_text_raw(t, tb, 0, (int)sizeof tb); tb[l] = 0; int o = 0, sp = 0; for (int i = 0; i < l && o < 62; i++) { if (w_isws(tb[i])) { sp = 1; continue; } if (sp && o) br_title[o++] = ' '; sp = 0; br_title[o++] = tb[i]; } br_title[o] = 0; }
    if (br_jstitle[0]) kstrcpy(br_title, br_jstitle, sizeof br_title);
    br_set_title();
}
static void br_relayout(void) {
    char keep[80]; kstrcpy(keep, br_status, sizeof keep);
    br_layout(1);
    kstrcpy(br_status, keep, sizeof br_status);
}
static void br_after_js(void) {
    if (br_nav[0]) { char u[330]; kstrcpy(u, br_nav, sizeof u); br_nav[0] = 0; br_js_on = 0; br_go(u, 1); return; }
    if (br_dirty) br_relayout();
}

/* ---------------------------- loading a page ---------------------------- */
static void br_scan_res(int n) {
    for (int c = wn[n].fc; c >= 0; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        int l; const char *a;
        if (wn[c].tag == T_link && br_nres < BR_RES) {
            const char *rel = w_at(c, "rel", &l); const char *h = w_at(c, "href", 0);
            if (rel && h && w_ci_find(rel, l, 0, "stylesheet") >= 0) {
                const char *md = w_at(c, "media", &l);
                if (!(md && w_ci_find(md, l, 0, "print") >= 0 && w_ci_find(md, l, 0, "screen") < 0)) {
                    url_join(br_page_url, h, br_res[br_nres].url, sizeof br_res[0].url); br_res[br_nres].state = 0; br_res[br_nres].kind = 0; br_res[br_nres].node = c; br_nres++;
                }
            }
        } else if (wn[c].tag == T_script && br_js_on && br_nres < BR_RES) {
            a = w_at(c, "src", 0);
            const char *ty = w_at(c, "type", &l);
            int ok = !ty || w_ceq(ty, l, "") || n_starts(ty, "text/javascript") || n_starts(ty, "application/javascript") || n_starts(ty, "text/ecmascript");
            if (a && ok) { url_join(br_page_url, a, br_res[br_nres].url, sizeof br_res[0].url); br_res[br_nres].state = 0; br_res[br_nres].kind = 1; br_res[br_nres].node = c; br_nres++; }
        } else if (wn[c].tag == T_img && br_nres < BR_RES) {
            a = w_at(c, "src", &l);
            if (a && l && !n_starts(a, "data:")) { url_join(br_page_url, a, br_res[br_nres].url, sizeof br_res[0].url); br_res[br_nres].state = 0; br_res[br_nres].kind = 2; br_res[br_nres].node = c; br_nres++; }
        }
        br_scan_res(c);
    }
}
static void br_run_scripts_walk(int n) {
    for (int c = wn[n].fc; c >= 0 && !br_nav[0]; c = wn[c].nx) {
        if (wn[c].ty != 1) continue;
        if (wn[c].tag == T_script) {
            int l; const char *ty = w_at(c, "type", &l);
            int ok = !ty || w_ceq(ty, l, "") || n_starts(ty, "text/javascript") || n_starts(ty, "application/javascript") || n_starts(ty, "text/ecmascript");
            if (!ok) continue;
            const char *src = 0; int len = 0;
            if (w_has(c, "src")) {
                int r = br_res_of_node(c);
                if (r >= 0 && br_res[r].state == 1) { src = (const char *)br_resbuf + br_res[r].off; len = (int)br_res[r].len; }
                else { kstrcpy(br_jserr, "could not load a script", sizeof br_jserr); continue; }
            } else if (wn[c].fc >= 0 && wn[wn[c].fc].ty == 2) { src = wp + wn[wn[c].fc].no; len = wn[wn[c].fc].nl; }
            if (!src || !len) continue;
            br_wn = 0; br_script_node = c;
            if (js_run(src, len)) br_jserror();
            if (br_wn) { int p = wn[c].par; br_insert_html(p, wn[c].nx, br_wbuf, br_wn); br_wn = 0; }
        } else br_run_scripts_walk(c);
    }
}
static void br_page_finish(void) {
    br_jserr[0] = 0; br_nav[0] = 0; br_dirty = 0; br_finished = 1;
    if (br_js_on) {
        br_swrite_after_load = 0; br_wn = 0;
        br_run_scripts_walk(w_doc);
        br_script_node = -1; br_swrite_after_load = 1; br_wn = 0;
        if (!br_nav[0]) for (int i = 0; i < br_loadq_n; i++) if (js_call_handler(br_loadq[i], js_mk(JT_WIN, 0), NULL, 0)) br_jserror();
    }
    if (br_nav[0]) { char u[330]; kstrcpy(u, br_nav, sizeof u); br_nav[0] = 0; br_js_on = 0; br_go(u, 1); return; }
    w_init_state();
    br_apply_title();
    br_layout(1);
    kstrcpy(br_status, br_done_status, sizeof br_status);
    if (br_jserr[0]) ksnprintf(br_status, sizeof br_status, "Script error: %s", br_jserr);
}
static void br_res_next(void) {
    for (int i = 0; i < br_nres; i++) if (br_res[i].state == 0 && br_res[i].kind != 2) {
        br_res_cur = i; http_start(br_res[i].url); br_wait = 2;
        ksnprintf(br_status, sizeof br_status, "Loading %s", br_res[i].url);
        return;
    }
    if (!br_finished) { br_page_finish(); if (br_wait == 1) return; }
    for (int i = 0; i < br_nres; i++) if (br_res[i].state == 0 && br_res[i].kind == 2) {
        br_res_cur = i; http_start(br_res[i].url); br_wait = 2;
        ksnprintf(br_status, sizeof br_status, "Loading image %s", br_res[i].url);
        return;
    }
    br_wait = 0;
}
static void br_load_page(const u8 *d, u32 n, const char *url, int use_js) {
    if (n > HTTP_MAX) n = HTTP_MAX;
    if (d != br_page) memcpy(br_page, d, n);
    br_page[n] = 0; br_page_n = n;
    kstrcpy(br_page_url, url, sizeof br_page_url);
    br_resused = 0; br_nres = 0; br_loadq_n = 0; br_jstitle[0] = 0; br_nevh = 0; br_finished = 0;
    br_wn = 0; br_swrite_after_load = 0; br_scroll = 0; br_nav[0] = 0; br_hover_url[0] = 0;
    br_js_on = use_js;
    w_foc = w_hov = w_act = -1; w_popup = -1; w_act_kind = WA_NONE;
    if (use_js) js_init(&br_host);
    img_reset();
    w_parse((const char *)br_page, (int)n);
    w_init_state();
    br_scan_res(w_doc);
    br_res_next();
}
static void br_show_html(const char *html, const char *url) {
    br_trunc = 0; br_done_status[0] = 0;
    br_load_page((const u8 *)html, (u32)slen(html), url, 0);
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
}
static void br_show_home(void) {
    static const char home[] =
        "<html><head><title>LeactedOS Browser</title><style>"
        "body{background:#eef2f7;margin:0}.hero{background:linear-gradient(#2b5797,#1e3c72);color:#fff;padding:18px 20px}"
        ".hero h1{margin:0;font-size:28px}.hero p{margin:6px 0 0}.wrap{padding:12px 16px}"
        ".card{background:#fff;border:1px solid #cfd6e0;border-radius:6px;padding:10px 14px;margin-bottom:10px}"
        ".card h2{margin:0 0 6px;font-size:18px;color:#1e3c72}.grid{display:flex;gap:8px;flex-wrap:wrap}"
        ".site{display:block;background:#0078d4;color:#fff;border-radius:4px;padding:6px 12px;text-decoration:none}"
        ".site.alt{background:#2e7d32}.site.dark{background:#555}code{background:#e8e8e8;padding:0 4px}</style></head><body>"
        "<div class=hero><h1>LeactedOS Browser</h1><p>Type an address above and press Enter. Words without a dot are searched for.</p></div>"
        "<div class=wrap><div class=card><h2>Sites to try</h2><div class=grid>"
        "<a class=site href=\"https://example.com/\">example.com (https)</a>"
        "<a class='site alt' href=\"http://neverssl.com/\">neverssl.com</a>"
        "<a class='site dark' href=\"http://info.cern.ch/\">info.cern.ch</a>"
        "<a class=site href=\"http://frogfind.com/\">frogfind.com</a></div></div>"
        "<div class=card><h2>What works</h2><ul><li>Boxes, colours, borders, rounded corners, flexbox and tables</li>"
        "<li>Buttons, text boxes, checkboxes, radio buttons, drop-down lists and forms</li>"
        "<li>JavaScript that changes the page, https:// with a built-in certificate list</li></ul></div>"
        "<div class=card><h2>Keys</h2><p><code>Up</code> <code>Down</code> <code>PgUp</code> <code>PgDn</code> scroll, "
        "<code>Tab</code> next control, <code>Backspace</code> back, <code>Esc</code> stop loading.</p></div></div></body></html>";
    br_show_html(home, "about:home");
    kstrcpy(br_status, "Welcome", sizeof br_status);
}
static void br_show_message(const char *head, const char *msg, const char *url) {
    char tmp[700];
    ksnprintf(tmp, sizeof tmp, "<html><head><title>%s</title></head><body style=\"background:#fff4f4\"><div style=\"margin:20px;padding:14px;border:1px solid #d33;border-radius:6px;background:#fff\"><h2 style=\"margin-top:0;color:#b00\">%s</h2><p>%s</p><p>%s</p></div></body></html>", head, head, msg, url);
    br_show_html(tmp, "about:error");
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
}
static int br_is_text_type(const char *ct) {
    return !ct[0] || n_starts(ct, "text/") || n_starts(ct, "application/xhtml") || n_starts(ct, "application/json") ||
           n_starts(ct, "application/xml") || n_starts(ct, "application/javascript");
}
static void br_show_text(const u8 *d, u32 n, const char *url) {          /* plain text: shown in a <pre> */
    static char buf[HTTP_MAX + 200]; u32 o = 0;
    const char *pre = "<html><body style=\"margin:6px\"><pre style=\"margin:0\">";
    for (const char *c = pre; *c; c++) buf[o++] = *c;
    for (u32 i = 0; i < n && o < sizeof buf - 40; i++) {
        char c = (char)d[i];
        if (c == '<') { memcpy(buf + o, "&lt;", 4); o += 4; } else if (c == '&') { memcpy(buf + o, "&amp;", 5); o += 5; } else buf[o++] = c;
    }
    memcpy(buf + o, "</pre></body></html>", 20); o += 20;
    br_load_page((const u8 *)buf, o, url, 0);
}
static void br_show_http(void) {
    char url[320]; kstrcpy(url, http_url, sizeof url);
    http_body[http_len] = 0;
    if (!br_is_text_type(http_ctype)) {
        char nm[24], msg[100], page[400];
        dl_name(nm, sizeof nm, url, 0);
        dl_save(nm, msg, sizeof msg);
        ksnprintf(page, sizeof page, "<h2>Download</h2><p>This is not a web page (%s).</p><p>%s</p><p>Open it from the File Manager.</p>", http_ctype, msg);
        br_show_html(page, "about:download");
        kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
        kstrcpy(br_status, msg, sizeof br_status);
        return;
    }
    int html = n_starts(http_ctype, "text/html") || n_starts(http_ctype, "application/xhtml");
    if (!html && !n_starts(http_ctype, "text/plain") && http_ctype[0] == 0) {
        for (u32 i = 0; i < http_len && i < 512; i++) { if (http_body[i] == '<') { html = 1; break; } if (http_body[i] > ' ') break; }
    }
    br_trunc = http_trunc;
    if (http_code >= 400) ksnprintf(br_done_status, sizeof br_done_status, "Server says %d  (%u bytes)", http_code, http_len);
    else ksnprintf(br_done_status, sizeof br_done_status, "Done  (%u bytes)%s", http_len, br_trunc ? " - cut off" : "");
    kstrcpy(br_url, url, sizeof br_url); kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
    if (html) br_load_page(http_body, http_len, url, 1);
    else { br_js_on = 0; br_show_text(http_body, http_len, url); kstrcpy(br_url, url, sizeof br_url); }
}
static void br_search_url(char *out, int max, const char *q) {
    int o = 0; const char *pre = "http://frogfind.com/?q=";
    while (*pre && o < max - 1) out[o++] = *pre++;
    for (; *q && o < max - 4; q++) {
        char c = *q;
        if (c == ' ') out[o++] = '+';
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.') out[o++] = c;
        else { out[o++] = '%'; out[o++] = "0123456789ABCDEF"[(u8)c >> 4]; out[o++] = "0123456789ABCDEF"[(u8)c & 15]; }
    }
    out[o] = 0;
}
static char br_post_buf[1100]; static int br_post_n;
static void br_go_ex(const char *in, int push, const char *post, int pl) {
    char url[330];
    while (*in == ' ') in++;
    if (!*in) return;
    if (!kstrcmp(in, "about:home")) { br_show_home(); br_focus = 1; br_sel = 1; return; }
    int img_phase = br_wait == 2 && br_finished;
    if (img_phase) { http_cancel(); br_wait = 0; }
    if (tjob || http_active()) { kstrcpy(br_status, "The network is busy - wait or press Esc", sizeof br_status); return; }
    if (!net_have_nic) { br_show_message("No network", "No network card was found. Start QEMU with:  -nic user,model=rtl8139", in); br_focus = 1; return; }
    int scheme = 0, dot = 0, sp = 0;
    for (const char *c = in; *c; c++) { if (c[0] == ':' && c[1] == '/' && c[2] == '/') scheme = 1; if (*c == '.' || *c == ':') dot = 1; if (*c == ' ') sp = 1; }
    if (scheme) kstrcpy(url, in, sizeof url);
    else if (sp || !dot) br_search_url(url, sizeof url, in);
    else { kstrcpy(url, "http://", sizeof url); kstrcpy(url + 7, in, (int)sizeof url - 7); }
    if (push && br_url[0] && br_nh < 12) kstrcpy(br_hist[br_nh++], br_url, sizeof br_hist[0]);
    else if (push && br_url[0]) { memmove(br_hist[0], br_hist[1], 11 * sizeof br_hist[0]); kstrcpy(br_hist[11], br_url, sizeof br_hist[0]); }
    kstrcpy(br_addr, url, sizeof br_addr); br_alen = slen(br_addr);
    if (post && pl > 0) http_start_post(url, post, pl); else http_start(url);
    br_wait = 1; br_focus = 0; br_sel = 0;
    kstrcpy(br_status, "Starting...", sizeof br_status);
}
static void br_go(const char *in, int push) { br_go_ex(in, push, 0, 0); }
static void br_back(void) {
    if (!br_nh) return;
    char u[320]; kstrcpy(u, br_hist[--br_nh], sizeof u);
    br_go(u, 0);
}
static void br_stop(void) {
    if (br_wait == 2) {
        http_cancel(); br_wait = 0;
        for (int i = 0; i < br_nres; i++) if (br_res[i].state == 0) br_res[i].state = 2;
        if (!br_finished) br_page_finish();
        kstrcpy(br_status, "Stopped (some files were not loaded)", sizeof br_status);
        return;
    }
    if (br_wait) { http_cancel(); br_wait = 0; kstrcpy(br_status, "Stopped", sizeof br_status); }
}
/* images: hook for the decoders (set by imgdec); a loaded image gives the element its size and pixels */
static int br_image_loaded(int node, const u8 *d, u32 n) {
    int slot = img_decode(d, n); if (!slot) return 0;
    if (node < 1 || node >= WN_MAX || wn[node].ty == 0) return 0;
    wn[node].ex = slot; wn[node].cwid = id_w; wn[node].chei = id_h; return 1;
}
static void br_check(void) {                    /* called every frame */
    if (br_wait == 2) {
        if (http_active()) return;
        struct brres *r = &br_res[br_res_cur];
        if (http_st == H_DONE && http_code < 400 && br_resused + http_len <= BR_RESBUF) {
            if (r->kind == 2) { r->state = br_image_loaded(r->node, http_body, http_len) ? 1 : 2; if (r->state == 1) { br_dirty = 1; br_relayout(); } }
            else { memcpy(br_resbuf + br_resused, http_body, http_len); r->off = br_resused; r->len = http_len; r->state = 1; br_resused += http_len; }
        } else r->state = 2;
        br_wait = 0; br_res_next();
        if (!br_wait && br_finished) { if (br_jserr[0]) ksnprintf(br_status, sizeof br_status, "Script error: %s", br_jserr); else kstrcpy(br_status, br_done_status, sizeof br_status); }
        return;
    }
    if (!br_wait) {
        if (br_js_on && js_timers_active() && js_poll()) br_after_js();
        else if (w_restyle && w_html >= 0) { br_layout(0); }
        return;
    }
    if (http_active()) return;
    br_wait = 0;
    if (http_st == H_DONE) br_show_http();
    else {
        char u[320]; kstrcpy(u, http_url, sizeof u);
        if (!kstrcmp(http_msg, "Stopped")) { kstrcpy(br_status, "Stopped", sizeof br_status); return; }
        br_show_message("Cannot open this page", http_msg, u);
        kstrcpy(br_status, http_msg, sizeof br_status);
    }
}
static void br_open(void) {
    w_img_px = img_pixels;
    br_nh = 0; br_wait = 0; br_url[0] = 0; br_focus = 1; br_sel = 1;
    br_show_home();
}

/* ---------------------------- scrolling ---------------------------- */
static void br_scrollby(int d) {
    br_scroll += d;
    br_clamp_scroll();
}
static void br_scroll_to_node(int n) {
    int x, y; if (!w_anchor(n, &x, &y)) return;
    int vh = br_viewh();
    if (y < br_scroll + 8) br_scroll = y - 24;
    else if (y > br_scroll + vh - 24) br_scroll = y - vh + 40;
    br_clamp_scroll();
}

/* ---------------------------- input ---------------------------- */
/* run the click handlers of 'target' and then the default action (toggles were done by w_click_at) */
static void br_default_action(void) {
    char url[330], q[1100]; int post = 0;
    int kind = w_activate(url, sizeof url, q, sizeof q, &post);
    if (kind == WA_NAV) {
        if (url[0] == '#') { int t = br_find_id(url + 1); if (t >= 0) br_scroll_to_node(t); return; }
        if (n_starts(url, "javascript:")) { if (br_js_on) { if (js_run_handler_code(url + 11, slen(url + 11), js_mk(JT_WIN, 0))) br_jserror(); br_dirty = 1; } return; }
        if (!url[0]) return;
        char full[330]; url_join(br_page_url, url, full, sizeof full); br_nav_to(full);
    } else if (kind == WA_SUBMIT) {
        int form = w_form_of(w_act_node >= 0 ? w_act_node : -1);
        (void)form;
        char full[420]; url_join(br_page_url, url[0] ? url : br_page_url, full, sizeof full);
        if (post) { memcpy(br_post_buf, q, (size_t)slen(q) + 1); br_post_n = slen(q); br_nav_to(full); br_nav[0] = br_nav[0]; kstrcpy(br_hover_url, "", 1); }
        else { int l = slen(full); char *qm = full; int has = 0; for (; *qm; qm++) if (*qm == '?') has = 1; ksnprintf(full + l, (int)sizeof full - l, "%s%s", has ? "&" : "?", q); br_post_n = 0; br_nav_to(full); }
    }
}
static void br_fire_changes(void) {
    if (w_inputed >= 0) { int n = w_inputed; w_inputed = -1; br_fire(n, BE_INPUT, 0); }
    if (w_changed >= 0) { int n = w_changed; w_changed = -1; br_fire(n, BE_CHANGE, 0); if (wn[n].tag == T_input) br_fire(n, BE_INPUT, 0); }
}
static void br_do_click(int target) {
    if (target < 0) return;
    int pv = br_fire(target, BE_CLICK, 0);
    br_fire_changes();
    if (!pv) {
        /* form submission fires the submit event first */
        if (w_act_kind == WA_SUBMIT) { int f = w_form_of(w_act_node); if (f >= 0 && br_fire(f, BE_SUBMIT, 0)) { w_act_kind = WA_NONE; } }
        br_default_action();
    } else w_act_kind = WA_NONE;
}
static void br_go_nav(void) {
    if (!br_nav[0]) return;
    char u[330]; kstrcpy(u, br_nav, sizeof u); br_nav[0] = 0;
    int pn = br_post_n; br_post_n = 0;
    br_js_on = 0;
    br_go_ex(u, 1, br_post_buf, pn);
}
static void br_key(int k) {
    if (k == K_ESC || k == 3) {
        if (br_wait) { br_stop(); return; }
        if (w_popup >= 0) { w_popup = -1; return; }
        if (w_foc >= 0) { w_set_focus(-1); br_layout(0); return; }
        if (br_focus) { br_focus = 0; return; }
    }
    if (br_focus) {
        if (k >= 32 && k < 127) { if (br_sel) { br_alen = 0; br_addr[0] = 0; br_sel = 0; } if (br_alen < 300) { br_addr[br_alen++] = (char)k; br_addr[br_alen] = 0; } }
        else if (k == '\b') { if (br_sel) { br_alen = 0; br_addr[0] = 0; br_sel = 0; } else if (br_alen) br_addr[--br_alen] = 0; }
        else if (k == '\n') { char u[320]; kstrcpy(u, br_addr, sizeof u); br_go(u, 1); }
        else if (k == '\t') { br_focus = 0; }
        else if (k == K_PGUP) br_scrollby(-(br_viewh() - 24));
        else if (k == K_PGDN) br_scrollby(br_viewh() - 24);
        else if (k == K_UP) br_scrollby(-24);
        else if (k == K_DOWN) br_scrollby(24);
        return;
    }
    if (k == '\t') { w_focus_next(1); if (w_foc >= 0) br_scroll_to_node(w_foc); br_layout(0); return; }
    if (w_foc >= 0 && (w_is_edit(w_foc) || wn[w_foc].tag == T_select || w_popup >= 0 || k == '\n' || k == ' ')) {
        int f = w_foc;
        if (br_js_on) br_fire(f, BE_KEYDOWN, k);
        char url[330], q[1100]; int post = 0;
        int r = w_key(k);
        if (r) {
            br_fire_changes();
            if (r == 3) {                              /* Enter in a text field: submit its form */
                int form = w_form_of(f);
                if (form >= 0 && !br_fire(form, BE_SUBMIT, 0)) {
                    int kind = w_submit_form(form, url, sizeof url, q, sizeof q, &post);
                    if (kind == WA_SUBMIT) {
                        char full[420]; url_join(br_page_url, url[0] ? url : br_page_url, full, sizeof full);
                        if (post) { memcpy(br_post_buf, q, (size_t)slen(q) + 1); br_post_n = slen(q); br_nav_to(full); }
                        else { int l = slen(full), has = 0; for (const char *qm = full; *qm; qm++) if (*qm == '?') has = 1; ksnprintf(full + l, (int)sizeof full - l, "%s%s", has ? "&" : "?", q); br_post_n = 0; br_nav_to(full); }
                    }
                }
            } else if (r == 2) {
                int pv = br_fire(f, BE_CLICK, 0);
                if (!pv) br_default_action();
            }
            br_dirty = 1;
        }
        if (br_nav[0] || br_dirty || w_restyle) { if (br_nav[0]) br_go_nav(); else br_relayout(); }
        else br_layout(0);
        br_scroll_to_node(f);
        return;
    }
    if (k == K_UP) br_scrollby(-24);
    else if (k == K_DOWN) br_scrollby(24);
    else if (k == K_PGUP) br_scrollby(-(br_viewh() - 24));
    else if (k == K_PGDN || k == ' ') br_scrollby(br_viewh() - 24);
    else if (k == K_HOME) br_scrollby(-100000);
    else if (k == K_END) br_scrollby(100000);
    else if (k == '\b') br_back();
    else if (k == 12 || k == '/') { br_focus = 1; br_sel = 1; }
    else if (w_foc >= 0 && br_js_on) br_fire(w_foc, BE_KEYDOWN, k);
}
static int br_page_x(int rx) { return rx; }
static int br_page_y(int ry) { return ry - BR_TB + br_scroll; }
static void br_click(int rx, int ry) {
    int w = CW(A_BROWSER);
    if (ry < BR_TB) {
        if (inrect(rx, ry, 4, 4, 26, 22)) br_back();
        else if (inrect(rx, ry, w - 56, 4, 52, 22)) { if (br_wait) br_stop(); else { char u[320]; kstrcpy(u, br_addr, sizeof u); br_go(u, 1); } }
        else if (inrect(rx, ry, 36, 4, w - 36 - 62, 22)) { if (!br_focus) br_sel = 1; br_focus = 1; }
        return;
    }
    br_focus = 0;
    int vh = br_viewh() + 2, vw = br_vieww();
    if (rx >= vw) {                                              /* scrollbar */
        int th = vh - 4; if (w_doc_h > vh) { th = (vh - 4) * vh / w_doc_h; if (th < 14) th = 14; }
        int mx = w_doc_h - vh; if (mx < 1) mx = 1;
        int ty = BR_TB + 2 + (vh - 4 - th) * br_scroll / mx;
        if (ry < ty) br_scrollby(-(br_viewh() - 24)); else if (ry > ty + th) br_scrollby(br_viewh() - 24);
        return;
    }
    if (ry >= BR_TB + vh) return;
    int target = w_click_at(br_page_x(rx), br_page_y(ry));
    if (target >= 0) br_do_click(target);
    if (br_nav[0]) br_go_nav();
    else if (br_dirty || w_restyle) br_relayout();
    else br_layout(0);
}
/* mouse over the page: hover styles and the link address in the status bar; returns 1 over something clickable */
static int br_hover(int rx, int ry) {
    if (ry < BR_TB || rx >= br_vieww() || ry >= BR_TB + br_viewh() + 2 || w_html < 0) { if (w_hov >= 0) { w_hov = -1; if (w_has_hover_rules) w_restyle = 1; } br_hover_url[0] = 0; return 0; }
    int c = w_mouse_move(br_page_x(rx), br_page_y(ry));
    br_hover_url[0] = 0;
    if (w_hov >= 0) { int l = w_link_of(w_hov); if (l >= 0) { int al; const char *h = w_at(l, "href", &al); if (h) { char t[200]; if (al > 190) al = 190; memcpy(t, h, (size_t)al); t[al] = 0; url_join(br_page_url, t, br_hover_url, sizeof br_hover_url); } } }
    br_hovercur = c;
    return c;
}

/* ---------------------------- drawing ---------------------------- */
static void br_draw(int x, int y, int w, int h) {
    button(x + 4, y + 4, 26, 22, "<", 0);
    int fx = x + 36, fw = w - 36 - 62;
    rect(fx, y + 4, fw, 22, C_LIGHT); frame(fx - 1, y + 3, fw + 2, 24, C_DARK);
    int maxc = (fw - 8) / 8;
    const char *shown = br_addr;
    if (br_alen > maxc) shown = br_addr + br_alen - maxc;
    int ex;
    if (br_focus && br_sel && br_alen) { rect(fx + 2, y + 7, br_alen * 8 + 4 > fw - 4 ? fw - 4 : br_alen * 8 + 4, 14, RGB(49, 106, 197)); ex = draw_str(fx + 4, y + 11, shown, C_LIGHT); }
    else { ex = draw_str(fx + 4, y + 11, shown, C_BLACK); if (br_focus && ((ticks / 50) & 1)) rect(ex, y + 9, 2, 12, C_BLACK); }
    button(x + w - 56, y + 4, 52, 22, br_wait ? "Stop" : "Go", 0);
    int vy = y + BR_TB, vh = br_viewh() + 2, vw = br_vieww();
    if (w_html >= 0 && (br_lw != vw || br_lvh != br_viewh())) br_layout(0);
    if (w_html >= 0) {
        w_focus_caret = (ticks / 50) & 1;
        w_paint(x, vy, vw, vh, br_scroll);
        w_popup_paint(x, vy, br_scroll);
    } else rect(x, vy, vw, vh, C_LIGHT);
    int sx = x + vw;
    rect(sx, vy, 14, vh, RGB(220, 220, 214)); frame(sx, vy, 14, vh, C_DARK);
    {
        int th = vh - 4, mx = w_doc_h - vh;
        if (w_doc_h > vh) { th = (vh - 4) * vh / w_doc_h; if (th < 14) th = 14; if (th > vh - 4) th = vh - 4; }
        int ty = vy + 2 + (mx > 0 ? (vh - 4 - th) * br_scroll / mx : 0);
        bevel(sx + 1, ty, 12, th, 0);
    }
    int sy = y + h - BR_SB;
    rect(x, sy, w, BR_SB, C_FACE); rect(x, sy, w, 1, C_DARK);
    char st[200];
    if (br_wait) ksnprintf(st, sizeof st, "%s  %u KB", http_msg, http_len / 1024);
    else if (br_hover_url[0]) kstrcpy(st, br_hover_url, sizeof st);
    else kstrcpy(st, br_status, sizeof st);
    clip_set(x, sy, w, BR_SB);
    draw_str(x + 6, sy + 5, st, C_BLACK);
    if (tjob) draw_str(x + w - 140, sy + 5, "(terminal busy)", RGB(160, 60, 0));
}

#endif
