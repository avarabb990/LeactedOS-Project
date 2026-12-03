/* webpaint.h - LeactWeb part 4: painting into the host framebuffer (back[], W, H, clx0.. from the host). */
#ifndef WEBPAINT_H
#define WEBPAINT_H

static int pc0, pc1, pc2, pc3;                 /* active clip in screen coords */
static int p_ox, p_oy;                         /* document -> screen offset */
static const u32 *(*w_img_px)(int slot, int *w, int *h);   /* host hook: decoded image pixels (ARGB) */

static int p_isqrt(int n) { int r = 0; while ((r + 1) * (r + 1) <= n) r++; return r; }
static inline void p_px(int x, int y, u32 c) {
    if (x < pc0 || x >= pc2 || y < pc1 || y >= pc3) return;
    u32 a = c >> 24;
    if (a == 0) return;
    if (a == 255) { back[y * W + x] = c & 0xFFFFFF; return; }
    u32 d = back[y * W + x];
    u32 r = (((c >> 16) & 255) * a + ((d >> 16) & 255) * (255 - a)) / 255;
    u32 g = (((c >> 8) & 255) * a + ((d >> 8) & 255) * (255 - a)) / 255;
    u32 b = ((c & 255) * a + (d & 255) * (255 - a)) / 255;
    back[y * W + x] = (r << 16) | (g << 8) | b;
}
static void p_rect(int x, int y, int w, int h, u32 c) {
    if ((c >> 24) == 0 || w <= 0 || h <= 0) return;
    int x0 = x < pc0 ? pc0 : x, y0 = y < pc1 ? pc1 : y, x1 = x + w > pc2 ? pc2 : x + w, y1 = y + h > pc3 ? pc3 : y + h;
    if ((c >> 24) == 255) {
        for (int j = y0; j < y1; j++) { u32 *row = &back[j * W]; for (int i = x0; i < x1; i++) row[i] = c & 0xFFFFFF; }
        return;
    }
    for (int j = y0; j < y1; j++) for (int i = x0; i < x1; i++) p_px(i, j, c);
}
static u32 p_mix(u32 a, u32 b, int t, int max) {
    if (max <= 0) return a;
    int r = 0;
    u32 o = 0;
    for (int sh = 0; sh < 32; sh += 8) {
        int ca = (a >> sh) & 255, cb = (b >> sh) & 255;
        r = ca + (cb - ca) * t / max;
        o |= (u32)r << sh;
    }
    return o;
}
static int p_inset(int j, int h, int r) {                     /* horizontal inset of row j for corner radius r */
    if (r <= 0) return 0;
    int d;
    if (j < r) d = r - j; else if (j >= h - r) d = j - (h - r) + 1; else return 0;
    int v = 4 * r * r - (2 * d - 1) * (2 * d - 1);
    if (v < 0) v = 0;
    return r - (p_isqrt(v) + 1) / 2;
}
static int p_clamp_r(int r, int w, int h) { int m = (w < h ? w : h) / 2; return r > m ? m : r < 0 ? 0 : r; }
static void p_fillrr(int x, int y, int w, int h, int r, u32 c1, u32 c2, int gdir) {
    if (w <= 0 || h <= 0) return;
    r = p_clamp_r(r, w, h);
    for (int j = 0; j < h; j++) {
        int ins = p_inset(j, h, r);
        if (!gdir) { p_rect(x + ins, y + j, w - 2 * ins, 1, c1); continue; }
        if (gdir == 1) { p_rect(x + ins, y + j, w - 2 * ins, 1, p_mix(c1, c2, j, h > 1 ? h - 1 : 1)); continue; }
        for (int i = ins; i < w - ins; i++) p_px(x + i, y + j, p_mix(c1, c2, i, w > 1 ? w - 1 : 1));
    }
}
static void p_ring(int x, int y, int w, int h, int r, int bt, int br, int bb, int bl, u32 c) {   /* border ring between outer and inner shapes */
    r = p_clamp_r(r, w, h);
    int iw = w - bl - br, ih = h - bt - bb;
    int ir = r > 0 ? (r - (bt + bl) / 2 > 0 ? r - (bt + bl) / 2 : 0) : 0;
    for (int j = 0; j < h; j++) {
        int o = p_inset(j, h, r);
        int ij = j - bt;
        if (ij < 0 || ij >= ih || iw <= 0) { p_rect(x + o, y + j, w - 2 * o, 1, c); continue; }
        int in = bl + p_inset(ij, ih, ir), inr = br + p_inset(ij, ih, ir);
        if (in > o) p_rect(x + o, y + j, in - o, 1, c);
        if (inr > o) p_rect(x + w - inr, y + j, inr - o, 1, c);
    }
}
static void p_border(int x, int y, int w, int h, const struct wst *s) {
    int bt = s->bw[0], br = s->bw[1], bb = s->bw[2], bl = s->bw[3];
    if (!(bt | br | bb | bl)) return;
    int same = s->bc[0] == s->bc[1] && s->bc[1] == s->bc[2] && s->bc[2] == s->bc[3] && s->bs[0] <= 1 && s->bs[1] <= 1 && s->bs[2] <= 1 && s->bs[3] <= 1;
    if (s->rad > 0 && same) { p_ring(x, y, w, h, s->rad, bt, br, bb, bl, s->bc[0]); return; }
    if (s->rad > 0) {                       /* rounded with differing sides: approximate with top colour ring */
        p_ring(x, y, w, h, s->rad, bt, br, bb, bl, s->bc[0] ? s->bc[0] : s->bc[2]); return;
    }
    for (int side = 0; side < 4; side++) {
        int bwv = s->bw[side]; if (!bwv) continue;
        u32 c = s->bc[side]; int st = s->bs[side];
        int rx, ry, rw, rh;
        if (side == 0) { rx = x; ry = y; rw = w; rh = bwv; }
        else if (side == 2) { rx = x; ry = y + h - bwv; rw = w; rh = bwv; }
        else if (side == 1) { rx = x + w - bwv; ry = y + bt; rw = bwv; rh = h - bt - bb; }
        else { rx = x; ry = y + bt; rw = bwv; rh = h - bt - bb; }
        if (st == 2 || st == 3) {            /* dashed / dotted */
            int len = st == 2 ? bwv * 3 : bwv;
            if (len < 2) len = st == 2 ? 3 : 1;
            if (side == 0 || side == 2) for (int i = 0; i < rw; i += len * 2) p_rect(rx + i, ry, w_min(len, rw - i), rh, c);
            else for (int i = 0; i < rh; i += len * 2) p_rect(rx, ry + i, rw, w_min(len, rh - i), c);
        } else if (st == 4 && bwv >= 3) {    /* double */
            int t = bwv / 3;
            if (side == 0 || side == 2) { p_rect(rx, ry, rw, t, c); p_rect(rx, ry + rh - t, rw, t, c); }
            else { p_rect(rx, ry, t, rh, c); p_rect(rx + rw - t, ry, t, rh, c); }
        } else p_rect(rx, ry, rw, rh, c);
    }
}
static void p_shadow(int x, int y, int w, int h, const struct wst *s) {
    if (!(s->shc >> 24) || (!s->shx && !s->shy && !s->shb)) return;
    int a = s->shc >> 24, bl = s->shb > 20 ? 20 : s->shb;
    if (bl == 0) { p_fillrr(x + s->shx, y + s->shy, w, h, s->rad, s->shc, 0, 0); return; }
    int steps = bl < 4 ? bl : 4;
    for (int k = steps; k >= 0; k--) {
        int e = bl * k / steps - bl / 2;
        int al = a * (steps - k + 1) / (steps + 1) / 3 + 1;
        u32 c = ((u32)al << 24) | (s->shc & 0xFFFFFF);
        p_fillrr(x + s->shx - e, y + s->shy - e, w + 2 * e, h + 2 * e, s->rad + (e > 0 ? e : 0), c, 0, 0);
    }
}

/* ---------- text ---------- */
static void p_glyph(int x, int y, int ch, int gw, int gh, u32 col, int bold, int it) {
    if (ch == 1) return;
    if (ch < 32 || ch > 127) ch = '?';
    const unsigned char *g = font8[ch - 32];
    for (int ry = 0; ry < gh; ry++) {
        int row = g[ry * 8 / gh];
        if (!row) continue;
        int sh = it ? (gh - 1 - ry) / 4 : 0;
        for (int rx = 0; rx < gw; rx++) {
            if (row & (0x80 >> (rx * 8 / gw))) { p_px(x + rx + sh, y + ry, col); if (bold) p_px(x + rx + sh + 1, y + ry, col); }
        }
    }
}
static int p_text(int x, int y, const char *t, int len, const struct wst *s, u32 col, int fs) {
    int gw = w_gw(fs), gh = w_gh(fs);
    for (int i = 0; i < len; i++) {
        int ch = (u8)t[i];
        if (s->up == 1 && ch >= 'a' && ch <= 'z') ch -= 32;
        else if (s->up == 2 && ch >= 'A' && ch <= 'Z') ch += 32;
        else if (s->up == 3 && i == 0 && ch >= 'a' && ch <= 'z') ch -= 32;
        p_glyph(x + i * gw, y, ch, gw, gh, col, s->bold, s->it);
    }
    if (s->ul) p_rect(x, y + gh * 7 / 8 + 1, len * gw, 1, col);
    if (s->st) p_rect(x, y + gh / 2, len * gw, 1, col);
    return len * gw;
}

/* ---------- widgets ---------- */
static const char *w_value(int n, int *len) {
    int l; const char *v = w_at(n, "value", &l);
    if (!v) { if (len) *len = 0; return ""; }
    if (len) *len = l; return v;
}
static int w_focus_caret = 0;                  /* caret blink phase, set by the host */
static void p_widget(int n, int x, int y, int w, int h) {
    struct wn *e = &wn[n]; struct wst *s = &e->s;
    int k = w_replaced(n);
    int bl = s->bw[3], bt = s->bw[0];
    int pl = w_res(s->p[3], 0), pt = w_res(s->p[0], 0), pr = w_res(s->p[1], 0), pb = w_res(s->p[2], 0);
    int cx = x + bl + pl, cy = y + bt + pt, cw = w - bl - s->bw[1] - pl - pr, ch = h - bt - s->bw[2] - pt - pb;
    int fs = s->fs, gw = w_gw(fs), gh = w_gh(fs), L = w_lineh(s);
    int dis = (e->fl & WF_DISABLED) || w_has(n, "disabled");
    int sv0 = pc0, sv1 = pc1, sv2 = pc2, sv3 = pc3;
    u32 col = dis ? 0xFF8A8A8Au : s->color;
    switch (k) {
    case R_TEXT: case R_AREA: {
        if (pc0 < cx) pc0 = cx; if (pc1 < cy) pc1 = cy; if (pc2 > cx + cw) pc2 = cx + cw; if (pc3 > cy + ch) pc3 = cy + ch;
        int vl; const char *v = w_value(n, &vl);
        int pw = k == R_TEXT && w_input_type(n) == 1;
        int ty = cy + (k == R_TEXT ? (ch - L) / 2 : 0) + (L - gh) / 2;
        if (k == R_AREA) {
            char buf[1024]; int bn = 0;
            if (!w_at(n, "value", 0) && e->fc >= 0) { const char *t = wp + wn[e->fc].no; int tl = wn[e->fc].nl; for (int i = 0; i < tl && bn < 1000; i++) buf[bn++] = t[i]; v = buf; vl = bn; }
            int lines = 0, i = 0, cols = cw / gw; if (cols < 1) cols = 1;
            if (vl == 0) { const char *ph = w_at(n, "placeholder", &vl); if (ph) p_text(cx, ty, ph, vl, s, 0xFF8A8A8Au, fs); }
            while (i < vl && lines < 200) {
                int j = i; while (j < vl && v[j] != '\n' && j - i < cols) j++;
                p_text(cx, ty + lines * L, v + i, j - i, s, col, fs);
                i = j; if (i < vl && v[i] == '\n') i++; lines++;
            }
            if (n == w_foc && w_focus_caret) { int cl = 0, cc = 0; for (int q = 0; q < vl; q++) { if (v[q] == '\n' || cc >= cols) { cl++; cc = 0; if (v[q] == '\n') continue; } cc++; } p_rect(cx + cc * gw, ty + cl * L - (L - gh) / 2, 1, L, col); }
            break;
        }
        int shown = vl; const char *txt = v;
        char stars[200];
        if (pw) { shown = w_min(vl, 199); for (int i = 0; i < shown; i++) stars[i] = '*'; txt = stars; }
        int maxc = cw / gw; if (maxc < 1) maxc = 1;
        int start = shown > maxc - 1 && n == w_foc ? shown - (maxc - 1) : 0;
        if (vl == 0 && !(n == w_foc)) { int pl2; const char *ph = w_at(n, "placeholder", &pl2); if (ph) p_text(cx, ty, ph, pl2, s, 0xFF8A8A8Au, fs); }
        else if (vl == 0) { int pl2; const char *ph = w_at(n, "placeholder", &pl2); if (ph) p_text(cx, ty, ph, pl2, s, 0xFFB0B0B0u, fs); }
        else p_text(cx, ty, txt + start, shown - start, s, col, fs);
        if (n == w_foc && w_focus_caret) p_rect(cx + (shown - start) * gw, cy + (ch - L) / 2 + 1, 1, L - 2, col);
    } break;
    case R_CHECK: {
        int t = w_input_type(n), on = (e->fl & WF_CHECKED) != 0;
        int bx = x + (w - 13) / 2, by = y + (h - 13) / 2;
        u32 bc = dis ? 0xFFC8C8C8u : (n == w_hov ? 0xFF4F4F4Fu : 0xFF767676u);
        if (t == 2) {
            p_fillrr(bx, by, 13, 13, 2, bc, 0, 0); p_fillrr(bx + 1, by + 1, 11, 11, 1, dis ? 0xFFF0F0F0u : 0xFFFFFFFFu, 0, 0);
            if (on) {
                u32 c = dis ? 0xFF8A8A8Au : 0xFF0078D4u;
                p_fillrr(bx, by, 13, 13, 2, c, 0, 0);
                int px[7][2] = { {3,6},{4,7},{5,8},{6,7},{7,6},{8,5},{9,4} };
                for (int i = 0; i < 7; i++) { p_rect(bx + px[i][0], by + px[i][1], 1, 3, 0xFFFFFFFFu); p_rect(bx + px[i][0] + (i < 3 ? 0 : 0), by + px[i][1] + 1, 1, 1, 0xFFFFFFFFu); }
            }
        } else {
            p_fillrr(bx, by, 13, 13, 7, bc, 0, 0); p_fillrr(bx + 1, by + 1, 11, 11, 6, dis ? 0xFFF0F0F0u : 0xFFFFFFFFu, 0, 0);
            if (on) { p_fillrr(bx, by, 13, 13, 7, dis ? 0xFF8A8A8Au : 0xFF0078D4u, 0, 0); p_fillrr(bx + 3, by + 3, 7, 7, 4, 0xFFFFFFFFu, 0, 0); }
        }
    } break;
    case R_BTN: {
        int vl; const char *v = w_value(n, &vl);
        if (!w_at(n, "value", 0)) { int t = w_input_type(n); v = t == 6 ? "Reset" : "Submit"; vl = w_len(v); }
        int tx = cx + (cw - vl * gw) / 2, ty = cy + (ch - gh) / 2 + (L - gh) / 2 - (L - gh) / 2;
        p_text(tx, ty, v, vl, s, col, fs);
    } break;
    case R_SEL: {
        if (pc0 < cx) pc0 = cx; if (pc2 > x + w - bl) pc2 = x + w - bl;
        int cur = w_sel_cur(n), o = w_sel_opt(n, cur);
        if (o >= 0) { char b[120]; int l = w_collect_text(o, b, 120); p_text(cx, cy + (ch - gh) / 2, b, l, s, col, fs); }
        pc0 = sv0; pc2 = sv2;
        int ax = x + w - bl - 14, ay = y + h / 2 - 2;
        for (int i = 0; i < 4; i++) p_rect(ax + i, ay + i, 9 - 2 * i, 1, col);
    } break;
    case R_RANGE: {
        int ty = y + h / 2 - 2;
        p_fillrr(x + 2, ty, w - 4, 4, 2, 0xFFB0B0B0u, 0, 0);
        int lo = w_aint(n, "min", 0), hi = w_aint(n, "max", 100), vl; const char *v = w_value(n, &vl);
        int val = vl ? w_atoi(v, vl, lo) : lo + (hi - lo) / 2; if (hi <= lo) hi = lo + 1;
        int tx = x + 2 + (w - 16) * (val - lo) / (hi - lo);
        p_fillrr(x + 2, ty, tx - x, 4, 2, 0xFF0078D4u, 0, 0);
        p_fillrr(tx, y + 1, 12, h - 2, 6, 0xFF0078D4u, 0, 0);
    } break;
    case R_PROG: {
        int mx = w_aint(n, "max", 1), vl; const char *v = w_at(n, "value", &vl);
        p_fillrr(x, y, w, h, 3, 0xFFE6E6E6u, 0, 0);
        int val = v ? w_atoi(v, vl, 0) : 0; if (mx <= 0) mx = 1;
        if (v) p_fillrr(x, y, w * val / mx, h, 3, 0xFF0078D4u, 0, 0);
    } break;
    case R_IMG: {
        int slot = e->ex; int iw = 0, ih = 0;
        const u32 *px = (slot > 0 && w_img_px) ? w_img_px(slot - 1, &iw, &ih) : 0;
        if (px && iw > 0 && ih > 0 && cw > 0 && ch > 0) {
            for (int j = 0; j < ch; j++) {
                int sy = j * ih / ch;
                for (int i = 0; i < cw; i++) { int sx = i * iw / cw; p_px(cx + i, cy + j, px[sy * iw + sx]); }
            }
        } else {
            p_rect(cx, cy, cw, ch, 0xFFF2F2F2u);
            p_border(cx, cy, cw, ch, &(struct wst){ .bw = { 1, 1, 1, 1 }, .bc = { 0xFFB0B0B0u, 0xFFB0B0B0u, 0xFFB0B0B0u, 0xFFB0B0B0u }, .bs = { 1, 1, 1, 1 } });
            int al; const char *a = w_at(n, "alt", &al);
            if (pc0 < cx) pc0 = cx; if (pc2 > cx + cw) pc2 = cx + cw; if (pc1 < cy) pc1 = cy; if (pc3 > cy + ch) pc3 = cy + ch;
            if (a && al) p_text(cx + 4, cy + 3, a, al, s, 0xFF606060u, 13);
        }
    } break;
    }
    pc0 = sv0; pc1 = sv1; pc2 = sv2; pc3 = sv3;
}
static void p_marker(int n) {
    struct wn *e = &wn[n]; struct wst *s = &e->s;
    if (s->lst == 4) return;
    int gh = w_gh(s->fs), L = w_lineh(s);
    int ty = e->y + s->bw[0] + w_res(s->p[0], 0) + (L - gh) / 2;
    if (e->fc >= 0 && e->f1 > e->f0) { for (int i = e->f0; i < e->f1; i++) if (wfr_[i].kind == 0) { ty = wfr_[i].y; break; } }
    int mx = e->x - 6, cy = ty + gh / 2;
    if (s->lst == 0) { p_fillrr(p_ox + mx - 5, p_oy + cy - 3, 6, 6, 3, s->color, 0, 0); }
    else if (s->lst == 1) { p_fillrr(p_ox + mx - 5, p_oy + cy - 3, 6, 6, 3, s->color, 0, 0); p_fillrr(p_ox + mx - 4, p_oy + cy - 2, 4, 4, 2, 0xFFFFFFFFu, 0, 0); }
    else if (s->lst == 2) p_rect(p_ox + mx - 5, p_oy + cy - 3, 6, 6, s->color);
    else {
        int idx = 1;
        for (int c = e->pv; c >= 0; c = wn[c].pv) if (wn[c].ty == 1 && wn[c].s.disp == D_LI) idx++;
        int st = w_aint(e->par, "start", 1); idx += st - 1;
        char b[16]; int bn = 0;
        if (s->lst == 3) { char t[12]; int tn = 0; int v = idx; do { t[tn++] = (char)('0' + v % 10); v /= 10; } while (v); while (tn) b[bn++] = t[--tn]; b[bn++] = '.'; }
        else if (s->lst == 5 || s->lst == 6) { b[bn++] = (char)((s->lst == 5 ? 'a' : 'A') + (idx - 1) % 26); b[bn++] = '.'; }
        else { static const char *r[] = { "i", "ii", "iii", "iv", "v", "vi", "vii", "viii", "ix", "x" }; const char *q = r[(idx - 1) % 10]; while (*q) { b[bn++] = (char)(s->lst == 8 ? *q - 32 : *q); q++; } b[bn++] = '.'; }
        int gw = w_gw(s->fs);
        p_text(p_ox + e->x - 4 - bn * gw, p_oy + ty, b, bn, s, s->color, s->fs);
    }
}

/* ---------- painting passes ---------- */
static int p_canvas_skip_body;
static void p_set_clip(int n, int vx, int vy, int vw, int vh, int fixed) {
    struct wn *e = &wn[n];
    int ox = fixed ? p_ox : p_ox, oy = p_oy;
    int x0 = e->cl[0] + ox, y0 = e->cl[1] + oy, x1 = e->cl[2] + ox, y1 = e->cl[3] + oy;
    if (e->cl[2] >= 32000) { x1 = 1 << 20; y1 = 1 << 20; x0 = -(1 << 20); y0 = -(1 << 20); }
    pc0 = x0 > vx ? x0 : vx; pc1 = y0 > vy ? y0 : vy; pc2 = x1 < vx + vw ? x1 : vx + vw; pc3 = y1 < vy + vh ? y1 : vy + vh;
    if (pc0 < clx0) pc0 = clx0; if (pc1 < cly0) pc1 = cly0; if (pc2 > clx1) pc2 = clx1; if (pc3 > cly1) pc3 = cly1;
}
static void p_bg_node(int n, int L, int vx, int vy, int vw, int vh, int fixed) {
    struct wn *e = &wn[n];
    if (e->ty == 3) { for (int c = e->fc; c >= 0; c = wn[c].nx) p_bg_node(c, L, vx, vy, vw, vh, fixed); return; }
    if (e->ty != 1) return;
    struct wst *s = &e->s;
    if (s->disp == D_NONE) return;
    if ((int)e->lay == L && !s->vis && e->w > 0) {
        int x = e->x + p_ox, y = e->y + p_oy, w = e->w, h = e->h;
        if (y + h >= vy - 40 && y <= vy + vh + 40 && !(n == w_html) && !(n == w_body && p_canvas_skip_body)) {
            p_set_clip(n, vx, vy, vw, vh, fixed);
            p_shadow(x, y, w, h, s);
            if (s->bg || s->gdir) p_fillrr(x, y, w, h, s->rad, s->bg, s->bg2, s->gdir);
            if (s->bgu && w_img_px && e->ex2 > 0) {
                int iw = 0, ih = 0; const u32 *px = w_img_px(e->ex2 - 1, &iw, &ih);
                if (px && iw > 0 && ih > 0) { for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) p_px(x + i, y + j, px[(j % ih) * iw + (i % iw)]); }
            }
            p_border(x, y, w, h, s);
            if (s->disp == D_LI) p_marker(n);
            if (w_replaced(n)) p_widget(n, x, y, w, h);
        }
    }
    for (int c = e->fc; c >= 0; c = wn[c].nx) p_bg_node(c, L, vx, vy, vw, vh, fixed);
}
/* paint the laid-out document into the rectangle (vx,vy,vw,vh) of the framebuffer, scrolled by sy */
static void w_paint(int vx, int vy, int vw, int vh, int sy) {
    int sv0 = clx0, sv1 = cly0, sv2 = clx1, sv3 = cly1;
    u32 canvas = 0xFFFFFFFFu, c2 = 0; int gd = 0;
    p_canvas_skip_body = 0;
    if (w_html >= 0 && (wn[w_html].s.bg || wn[w_html].s.gdir)) { canvas = wn[w_html].s.bg; c2 = wn[w_html].s.bg2; gd = wn[w_html].s.gdir; }
    else if (w_body >= 0 && (wn[w_body].s.bg || wn[w_body].s.gdir)) { canvas = wn[w_body].s.bg; c2 = wn[w_body].s.bg2; gd = wn[w_body].s.gdir; p_canvas_skip_body = 1; }
    pc0 = vx > clx0 ? vx : clx0; pc1 = vy > cly0 ? vy : cly0; pc2 = vx + vw < clx1 ? vx + vw : clx1; pc3 = vy + vh < cly1 ? vy + vh : cly1;
    if (!(canvas >> 24)) canvas = 0xFFFFFFFFu;
    if (gd) { for (int j = 0; j < vh; j++) p_rect(vx, vy + j, vw, 1, p_mix(canvas, c2, j + sy, w_doc_h > 1 ? w_doc_h : 1)); }
    else p_rect(vx, vy, vw, vh, canvas);
    /* layer order: z<0, then 0, then ascending z (stable) */
    int order[WLAY_MAX + 1], no = 0;
    for (int i = 1; i <= w_nlayers; i++) if (w_layer_z[i] < 0) order[no++] = i;
    order[no++] = 0;
    for (int i = 1; i <= w_nlayers; i++) if (w_layer_z[i] >= 0) order[no++] = i;
    for (int a = 1; a < no; a++) { int v = order[a], j = a - 1; while (j >= 1 && order[j] != 0 && v != 0 && w_layer_z[order[j]] > w_layer_z[v]) { order[j + 1] = order[j]; j--; } order[j + 1] = v; }
    for (int oi = 0; oi < no; oi++) {
        int L = order[oi], fixed = L > 0 && w_layer_fix[L];
        p_ox = vx; p_oy = vy - (fixed ? 0 : sy);
        p_bg_node(w_doc, L, vx, vy, vw, vh, fixed);
        for (int pass = 1; pass >= 0; pass--) {            /* decorations first, then text */
            for (int i = 0; i < wfn; i++) {
                struct wfr *f = &wfr_[i];
                if (f->kind == 255 || f->kind != pass || (int)wn[f->node].lay != L) continue;
                int x = f->x + p_ox, y = f->y + p_oy;
                if (y + f->h < vy || y > vy + vh) continue;
                struct wn *e = &wn[f->node];
                if (pass == 1) {
                    struct wst *s = &e->s;
                    if (s->vis) continue;
                    p_set_clip(f->node, vx, vy, vw, vh, fixed);
                    p_shadow(x, y, f->w, f->h, s);
                    if (s->bg || s->gdir) p_fillrr(x, y, f->w, f->h, s->rad, s->bg, s->bg2, s->gdir);
                    p_border(x, y, f->w, f->h, s);
                } else {
                    struct wst *s = &wn[e->par].s;
                    if (s->vis) continue;
                    p_set_clip(f->node, vx, vy, vw, vh, fixed);
                    p_text(x, y, wp + f->toff, f->tlen, s, s->color, s->fs);
                }
            }
        }
    }
    clx0 = sv0; cly0 = sv1; clx1 = sv2; cly1 = sv3;
}

#endif
