/* imgdec.h - image decoders for the browser: BMP, GIF (first frame), PNG, JPEG (baseline + progressive-less).
 * Integer only, static memory. Output is ARGB pixels in a shared pool, subsampled if the image is huge. */
#ifndef IMGDEC_H
#define IMGDEC_H

#define IMG_SLOTS 48
#define IMG_POOL 1000000            /* pixels (4 MB) */
#define IMG_MAXPX 420000            /* biggest stored image */
#define IMG_RAW 3145728             /* PNG: inflated data buffer */
static u32 img_pool[IMG_POOL];
static int img_pool_used, img_nslots;
static struct { int w, h; u32 off; } img_slot[IMG_SLOTS];
static u8 img_raw[IMG_RAW];

/* ---- sink ---- */
static u32 *id_dst; static int id_f, id_dw, id_dh, id_w, id_h;
static int id_begin(int w, int h) {
    if (w < 1 || h < 1 || w > 8192 || h > 8192 || img_nslots >= IMG_SLOTS) return 0;
    int f = 1; while ((w / f) * (h / f) > IMG_MAXPX) f++;
    int dw = (w + f - 1) / f, dh = (h + f - 1) / f;
    if (img_pool_used + dw * dh > IMG_POOL) return 0;
    id_dst = img_pool + img_pool_used; id_f = f; id_dw = dw; id_dh = dh; id_w = w; id_h = h;
    for (int i = 0; i < dw * dh; i++) id_dst[i] = 0;
    return 1;
}
static inline void id_put(int x, int y, u32 c) {
    if (id_f > 1) { if ((x % id_f) | (y % id_f)) return; x /= id_f; y /= id_f; }
    if (x < id_dw && y < id_dh) id_dst[y * id_dw + x] = c;
}
static int id_end(void) {
    img_slot[img_nslots].w = id_dw; img_slot[img_nslots].h = id_dh; img_slot[img_nslots].off = (u32)img_pool_used;
    img_pool_used += id_dw * id_dh;
    return ++img_nslots;                  /* slot number + 1 */
}
static inline u32 id_le16(const u8 *p) { return p[0] | (u32)p[1] << 8; }
static inline u32 id_le32(const u8 *p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
static inline u32 id_be32(const u8 *p) { return (u32)p[0] << 24 | (u32)p[1] << 16 | (u32)p[2] << 8 | p[3]; }

/* ---- BMP ---- */
static int id_bmp(const u8 *d, u32 n) {
    if (n < 54 || d[0] != 'B' || d[1] != 'M') return 0;
    u32 off = id_le32(d + 10), hs = id_le32(d + 14);
    int w = (int)id_le32(d + 18), h = (int)id_le32(d + 22), bpp = (int)id_le16(d + 28); u32 comp = id_le32(d + 30);
    if (hs < 40) return 0;
    int top = 0; if (h < 0) { h = -h; top = 1; }
    if (comp != 0 && comp != 3) return 0;
    if (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 24 && bpp != 32) return 0;
    u32 pal[256]; int np = 0;
    if (bpp <= 8) { np = (int)id_le32(d + 46); if (!np || np > (1 << bpp)) np = 1 << bpp; u32 po = 14 + hs;
        for (int i = 0; i < np; i++) { if (po + 4 * (u32)i + 3 >= n) return 0; const u8 *q = d + po + 4 * i; pal[i] = 0xFF000000u | (u32)q[2] << 16 | (u32)q[1] << 8 | q[0]; } }
    u32 stride = (((u32)w * (u32)bpp + 31) / 32) * 4;
    if (!id_begin(w, h)) return 0;
    for (int y = 0; y < h; y++) {
        u32 ro = off + (u32)(top ? y : h - 1 - y) * stride; if (ro + stride > n) break;
        const u8 *r = d + ro;
        for (int x = 0; x < w; x++) {
            u32 c;
            if (bpp == 24) c = 0xFF000000u | (u32)r[x * 3 + 2] << 16 | (u32)r[x * 3 + 1] << 8 | r[x * 3];
            else if (bpp == 32) { c = 0xFF000000u | (u32)r[x * 4 + 2] << 16 | (u32)r[x * 4 + 1] << 8 | r[x * 4]; }
            else if (bpp == 8) c = r[x] < np ? pal[r[x]] : 0xFF000000u;
            else if (bpp == 4) { int v = (x & 1) ? r[x >> 1] & 15 : r[x >> 1] >> 4; c = v < np ? pal[v] : 0xFF000000u; }
            else { int v = (r[x >> 3] >> (7 - (x & 7))) & 1; c = v < np ? pal[v] : 0xFF000000u; }
            id_put(x, y, c);
        }
    }
    return 1;
}

/* ---- GIF (first frame) ---- */
static int id_gif(const u8 *d, u32 n) {
    if (n < 13 || d[0] != 'G' || d[1] != 'I' || d[2] != 'F') return 0;
    int sw = (int)id_le16(d + 6), sh = (int)id_le16(d + 8); u32 flags = d[10]; u32 p = 13;
    u32 gpal[256]; int gn = 0;
    if (flags & 0x80) { gn = 2 << (flags & 7); if (p + 3 * (u32)gn > n) return 0; for (int i = 0; i < gn; i++) gpal[i] = 0xFF000000u | (u32)d[p + 3 * i] << 16 | (u32)d[p + 3 * i + 1] << 8 | d[p + 3 * i + 2]; p += 3 * (u32)gn; }
    int trans = -1;
    while (p < n) {
        u8 b = d[p++];
        if (b == 0x21) {
            if (p >= n) return 0; u8 lab = d[p++];
            if (lab == 0xF9 && p + 5 < n && d[p] >= 4) { if (d[p + 1] & 1) trans = d[p + 4]; }
            while (p < n && d[p]) p += (u32)d[p] + 1; p++;
        } else if (b == 0x2C) {
            if (p + 9 > n) return 0;
            int ix = (int)id_le16(d + p), iy = (int)id_le16(d + p + 2), iw = (int)id_le16(d + p + 4), ih = (int)id_le16(d + p + 6); u32 lf = d[p + 8]; p += 9;
            u32 lpal[256]; u32 *pal = gpal; int pn = gn;
            if (lf & 0x80) { pn = 2 << (lf & 7); if (p + 3 * (u32)pn > n) return 0; for (int i = 0; i < pn; i++) lpal[i] = 0xFF000000u | (u32)d[p + 3 * i] << 16 | (u32)d[p + 3 * i + 1] << 8 | d[p + 3 * i + 2]; p += 3 * (u32)pn; pal = lpal; }
            if (p >= n) return 0;
            int mc = d[p++]; if (mc < 2 || mc > 8) return 0;
            if (sw < ix + iw) sw = ix + iw; if (sh < iy + ih) sh = iy + ih;
            if (!id_begin(sw, sh)) return 0;
            int il = (lf & 0x40) != 0;
            static u16 prefix[4096]; static u8 suffix[4096], stack[4097];
            int clear = 1 << mc, eoi = clear + 1, next = eoi + 1, bits = mc + 1, old = -1; u32 acc = 0; int nb = 0;
            u8 first = 0; int x = 0, y = 0, pass = 0, total = iw * ih, outn = 0;
            for (int i = 0; i < clear; i++) { prefix[i] = 0; suffix[i] = (u8)i; }
            u32 blk_end = p; int blk_left = 0;
            while (outn < total) {
                while (nb < bits) {
                    if (blk_left == 0) { if (blk_end >= n) goto done; blk_left = d[blk_end++]; if (!blk_left) goto done; }
                    if (blk_end >= n) goto done;
                    acc |= (u32)d[blk_end++] << nb; nb += 8; blk_left--;
                }
                int code = (int)(acc & ((1u << bits) - 1)); acc >>= bits; nb -= bits;
                if (code == clear) { next = eoi + 1; bits = mc + 1; old = -1; continue; }
                if (code == eoi) break;
                int sp = 0, cur = code;
                if (old < 0) { if (code >= clear) goto done; stack[sp++] = suffix[code]; first = suffix[code]; old = code;
                } else {
                    if (code >= next) { if (code > next) goto done; stack[sp++] = first; cur = old; }
                    while (cur >= clear) { if (sp >= 4096) goto done; stack[sp++] = suffix[cur]; cur = prefix[cur]; }
                    stack[sp++] = suffix[cur]; first = suffix[cur];
                    if (next < 4096) { prefix[next] = (u16)old; suffix[next] = first; next++; if (next == (1 << bits) && bits < 12) bits++; }
                    old = code;
                }
                while (sp > 0 && outn < total) {
                    u8 ci = stack[--sp]; outn++;
                    if ((int)ci != trans && ci < pn) id_put(ix + x, iy + y, pal[ci]);
                    if (++x >= iw) { x = 0;
                        if (il) { static const int st[4] = { 8, 8, 4, 2 }, sy0[4] = { 0, 4, 2, 1 }; y += st[pass]; while (y >= ih && pass < 3) { pass++; y = sy0[pass]; } }
                        else y++; }
                }
            }
        done:
            return id_end();
        } else break;
    }
    return 0;
}

/* ---- inflate ---- */
struct idinf { const u8 *s; u32 n, pos; u32 bb; int bc; u8 *o; u32 on, ocap; int err; };
static int idi_bit(struct idinf *z) { if (!z->bc) { if (z->pos >= z->n) { z->err = 1; return 0; } z->bb = z->s[z->pos++]; z->bc = 8; } int b = (int)(z->bb & 1); z->bb >>= 1; z->bc--; return b; }
static u32 idi_bits(struct idinf *z, int k) { u32 v = 0; for (int i = 0; i < k; i++) v |= (u32)idi_bit(z) << i; return v; }
struct idhuf { u16 cnt[16], sym[320]; };
static void idi_build(struct idhuf *h, const u8 *len, int n) {
    for (int i = 0; i < 16; i++) h->cnt[i] = 0;
    for (int i = 0; i < n; i++) h->cnt[len[i]]++;
    h->cnt[0] = 0; u16 offs[16]; offs[1] = 0;
    for (int i = 1; i < 15; i++) offs[i + 1] = (u16)(offs[i] + h->cnt[i]);
    for (int i = 0; i < n; i++) if (len[i]) h->sym[offs[len[i]]++] = (u16)i;
}
static int idi_dec(struct idinf *z, struct idhuf *h) {
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        code |= idi_bit(z); int c = h->cnt[l];
        if (code - c < first) return h->sym[index + (code - first)];
        index += c; first += c; first <<= 1; code <<= 1;
        if (z->err) return -1;
    }
    return -1;
}
static int idi_run(struct idinf *z) {
    static const u16 lb[29] = { 3,4,5,6,7,8,9,10,11,13,15,17,19,23,27,31,35,43,51,59,67,83,99,115,131,163,195,227,258 };
    static const u8 le[29] = { 0,0,0,0,0,0,0,0,1,1,1,1,2,2,2,2,3,3,3,3,4,4,4,4,5,5,5,5,0 };
    static const u16 db[30] = { 1,2,3,4,5,7,9,13,17,25,33,49,65,97,129,193,257,385,513,769,1025,1537,2049,3073,4097,6145,8193,12289,16385,24577 };
    static const u8 de[30] = { 0,0,0,0,1,1,2,2,3,3,4,4,5,5,6,6,7,7,8,8,9,9,10,10,11,11,12,12,13,13 };
    static struct idhuf lit, dist; u8 len[320];
    int fin;
    do {
        fin = idi_bit(z); int t = (int)idi_bits(z, 2);
        if (t == 0) {
            z->bc = 0; if (z->pos + 4 > z->n) return 0;
            u32 l = z->s[z->pos] | (u32)z->s[z->pos + 1] << 8; z->pos += 4;
            if (z->pos + l > z->n || z->on + l > z->ocap) return 0;
            for (u32 i = 0; i < l; i++) z->o[z->on++] = z->s[z->pos++];
        } else if (t == 1 || t == 2) {
            if (t == 1) {
                for (int i = 0; i < 144; i++) len[i] = 8; for (int i = 144; i < 256; i++) len[i] = 9;
                for (int i = 256; i < 280; i++) len[i] = 7; for (int i = 280; i < 288; i++) len[i] = 8;
                idi_build(&lit, len, 288); for (int i = 0; i < 30; i++) len[i] = 5; idi_build(&dist, len, 30);
            } else {
                int nl = (int)idi_bits(z, 5) + 257, nd = (int)idi_bits(z, 5) + 1, nc = (int)idi_bits(z, 4) + 4;
                static const u8 ord[19] = { 16,17,18,0,8,7,9,6,10,5,11,4,12,3,13,2,14,1,15 };
                u8 cl[19]; for (int i = 0; i < 19; i++) cl[i] = 0;
                for (int i = 0; i < nc; i++) cl[ord[i]] = (u8)idi_bits(z, 3);
                struct idhuf ch; idi_build(&ch, cl, 19);
                int i = 0; u8 all[320];
                while (i < nl + nd) {
                    int s = idi_dec(z, &ch); if (s < 0 || z->err) return 0;
                    if (s < 16) all[i++] = (u8)s;
                    else { int rep, v = 0; if (s == 16) { if (!i) return 0; v = all[i - 1]; rep = 3 + (int)idi_bits(z, 2); } else if (s == 17) rep = 3 + (int)idi_bits(z, 3); else rep = 11 + (int)idi_bits(z, 7);
                        if (i + rep > nl + nd) return 0; while (rep--) all[i++] = (u8)v; }
                }
                idi_build(&lit, all, nl); idi_build(&dist, all + nl, nd);
            }
            for (;;) {
                int s = idi_dec(z, &lit); if (s < 0 || z->err) return 0;
                if (s < 256) { if (z->on >= z->ocap) return 0; z->o[z->on++] = (u8)s; }
                else if (s == 256) break;
                else {
                    s -= 257; if (s >= 29) return 0;
                    u32 l = lb[s] + idi_bits(z, le[s]);
                    int ds = idi_dec(z, &dist); if (ds < 0 || ds >= 30) return 0;
                    u32 dd = db[ds] + idi_bits(z, de[ds]);
                    if (dd > z->on || z->on + l > z->ocap) return 0;
                    for (u32 i = 0; i < l; i++) { z->o[z->on] = z->o[z->on - dd]; z->on++; }
                }
            }
        } else return 0;
    } while (!fin);
    return !z->err;
}

/* ---- PNG ---- */
static int id_paeth(int a, int b, int c) { int p = a + b - c, pa = p > a ? p - a : a - p, pb = p > b ? p - b : b - p, pc = p > c ? p - c : c - p; return (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c); }
static int id_png(const u8 *d, u32 n) {
    static const u8 sig[8] = { 137, 80, 78, 71, 13, 10, 26, 10 };
    if (n < 33) return 0; for (int i = 0; i < 8; i++) if (d[i] != sig[i]) return 0;
    int w = 0, h = 0, bd = 0, ct = 0, il = 0; u32 pal[256]; int np = 0; u8 trn[256]; int nt = 0; for (int i = 0; i < 256; i++) trn[i] = 255;
    int tkey = -1; u32 p = 8; int got_hdr = 0;
    /* collect IDAT into img_raw tail, inflate into img_raw head: use the pool's end area for the compressed copy */
    static u8 comp[196608 * 4]; u32 cn = 0;
    while (p + 12 <= n) {
        u32 len = id_be32(d + p); const u8 *t = d + p + 4; const u8 *c = d + p + 8;
        if (p + 12 + len > n) { if (t[0] == 'I' && t[1] == 'D') { len = n - p - 12; } else break; }
        if (t[0] == 'I' && t[1] == 'H') { w = (int)id_be32(c); h = (int)id_be32(c + 4); bd = c[8]; ct = c[9]; il = c[12]; got_hdr = 1; }
        else if (t[0] == 'P' && t[1] == 'L') { np = (int)len / 3; if (np > 256) np = 256; for (int i = 0; i < np; i++) pal[i] = 0xFF000000u | (u32)c[3 * i] << 16 | (u32)c[3 * i + 1] << 8 | c[3 * i + 2]; }
        else if (t[0] == 't' && t[1] == 'R') {
            if (ct == 3) { nt = (int)len > 256 ? 256 : (int)len; for (int i = 0; i < nt; i++) trn[i] = c[i]; }
            else if (ct == 0 && len >= 2) tkey = (int)(c[0] << 8 | c[1]);
            else if (ct == 2 && len >= 6) tkey = (int)((c[1] << 16) | (c[3] << 8) | c[5]);
        }
        else if (t[0] == 'I' && t[1] == 'D') { if (cn + len > sizeof comp) return 0; for (u32 i = 0; i < len; i++) comp[cn + i] = c[i]; cn += len; }
        else if (t[0] == 'I' && t[1] == 'E') break;
        p += 12 + len;
    }
    (void)nt;
    if (!got_hdr || cn < 6 || w < 1 || h < 1 || il) return 0;
    int ch = ct == 0 ? 1 : ct == 2 ? 3 : ct == 3 ? 1 : ct == 4 ? 2 : ct == 6 ? 4 : 0; if (!ch) return 0;
    if (bd != 1 && bd != 2 && bd != 4 && bd != 8 && bd != 16) return 0;
    u32 bpp = (u32)(ch * bd + 7) / 8, stride = ((u32)w * (u32)ch * (u32)bd + 7) / 8;
    if ((u32)h * (stride + 1) > IMG_RAW) return 0;
    struct idinf z = { comp + 2, cn - 2, 0, 0, 0, img_raw, 0, IMG_RAW, 0 };
    if (!idi_run(&z)) return 0;
    if (z.on < (u32)h * (stride + 1)) return 0;
    if (!id_begin(w, h)) return 0;
    u8 *prev = 0;
    for (int y = 0; y < h; y++) {
        u8 *row = img_raw + (u32)y * (stride + 1); int ft = row[0]; u8 *r = row + 1;
        for (u32 i = 0; i < stride; i++) {
            int a = i >= bpp ? r[i - bpp] : 0, b = prev ? prev[i] : 0, c = (prev && i >= bpp) ? prev[i - bpp] : 0, v = r[i];
            switch (ft) { case 1: v += a; break; case 2: v += b; break; case 3: v += (a + b) >> 1; break; case 4: v += id_paeth(a, b, c); break; }
            r[i] = (u8)v;
        }
        for (int x = 0; x < w; x++) {
            u32 col; int v, g, a = 255;
            #define IDS(i) (bd == 16 ? r[(i) * 2] : r[i])
            if (ct == 3 || ct == 0) {
                if (bd == 16) v = r[x * 2] << 8 | r[x * 2 + 1];
                else if (bd == 8) v = r[x];
                else { int per = 8 / bd, sh = 8 - bd * (x % per + 1); v = (r[x / per] >> sh) & ((1 << bd) - 1); }
                if (ct == 3) { col = v < np ? pal[v] : 0xFF000000u; if (v < 256 && trn[v] != 255) col = (col & 0xFFFFFF) | (u32)trn[v] << 24; }
                else { g = bd == 16 ? v >> 8 : bd == 8 ? v : v * 255 / ((1 << bd) - 1); col = 0xFF000000u | (u32)g << 16 | (u32)g << 8 | (u32)g; if (tkey >= 0 && v == tkey) col = 0; }
            } else if (ct == 4) { g = IDS(x * 2); a = bd == 16 ? r[x * 4 + 2] : r[x * 2 + 1]; col = (u32)a << 24 | (u32)g << 16 | (u32)g << 8 | (u32)g; }
            else {
                int s = ch * (bd == 16 ? 2 : 1); int R = r[x * s], G = r[x * s + (bd == 16 ? 2 : 1)], B = r[x * s + (bd == 16 ? 4 : 2)];
                if (ct == 6) a = r[x * s + (bd == 16 ? 6 : 3)];
                col = (u32)a << 24 | (u32)R << 16 | (u32)G << 8 | (u32)B;
                if (ct == 2 && tkey >= 0 && (R << 16 | G << 8 | B) == tkey && bd == 8) col = 0;
            }
            id_put(x, y, col);
        }
        prev = r;
    }
    return id_end();
}

/* ---- JPEG (baseline and extended sequential, Huffman) ---- */
struct idjc { int id, h, v, tq, td, ta, dc; };
static const u8 idj_zz[64] = { 0,1,8,16,9,2,3,10,17,24,32,25,18,11,4,5,12,19,26,33,40,48,41,34,27,20,13,6,7,14,21,28,35,42,49,56,57,50,43,36,29,22,15,23,30,37,44,51,58,59,52,45,38,31,39,46,53,60,61,54,47,55,62,63 };
struct idjh { u8 bits[17]; u8 val[256]; u16 mincode[17]; int maxcode[18]; u16 valptr[17]; int ok; };
static const u8 *idj_s; static u32 idj_n, idj_p; static u32 idj_acc; static int idj_nb, idj_eof;
static int idj_getbit(void) {
    if (!idj_nb) {
        if (idj_p >= idj_n) { idj_eof = 1; return 0; }
        u8 b = idj_s[idj_p++];
        if (b == 0xFF) { u8 b2 = idj_p < idj_n ? idj_s[idj_p] : 0; if (b2 == 0) idj_p++; else { idj_p--; idj_eof = 1; return 0; } }
        idj_acc = b; idj_nb = 8;
    }
    idj_nb--; return (int)((idj_acc >> idj_nb) & 1);
}
static int idj_bits(int k) { int v = 0; while (k--) v = v << 1 | idj_getbit(); return v; }
static void idj_mkh(struct idjh *h) {
    int code = 0, k = 0;
    for (int l = 1; l <= 16; l++) { h->valptr[l] = (u16)k; h->mincode[l] = (u16)code; code += h->bits[l]; k += h->bits[l]; h->maxcode[l] = h->bits[l] ? code - 1 : -1; code <<= 1; }
    h->ok = 1;
}
static int idj_dec(struct idjh *h) {
    int code = 0;
    for (int l = 1; l <= 16; l++) { code = code << 1 | idj_getbit(); if (h->maxcode[l] >= 0 && code <= h->maxcode[l] && code >= h->mincode[l]) return h->val[h->valptr[l] + code - h->mincode[l]]; if (idj_eof) return -1; }
    return -1;
}
static int idj_ext(int s, int v) { return (s && v < (1 << (s - 1))) ? v - (1 << s) + 1 : v; }
/* integer IDCT (AAN-free, simple separable with 13-bit constants) */
static void idj_idct(int *b, u8 *out) {
    static const int C[8][8] = { /* cos table * 4096 * (c(u)/2) */
        {1448,1448,1448,1448,1448,1448,1448,1448},{2008,1703,1138,400,-400,-1138,-1703,-2008},{1892,784,-784,-1892,-1892,-784,784,1892},{1703,-400,-2008,-1138,1138,2008,400,-1703},
        {1448,-1448,-1448,1448,1448,-1448,-1448,1448},{1138,-2008,400,1703,-1703,-400,2008,-1138},{784,-1892,1892,-784,-784,1892,-1892,784},{400,-1138,1703,-2008,2008,-1703,1138,-400} };
    int t[64];
    for (int y = 0; y < 8; y++) for (int x = 0; x < 8; x++) { int s = 0; for (int u = 0; u < 8; u++) s += C[u][x] * b[y * 8 + u]; t[y * 8 + x] = s >> 11; }
    for (int x = 0; x < 8; x++) for (int y = 0; y < 8; y++) { int s = 0; for (int v = 0; v < 8; v++) s += C[v][y] * t[v * 8 + x]; s = (s >> 13) + 128; out[y * 8 + x] = (u8)(s < 0 ? 0 : s > 255 ? 255 : s); }
}
static int id_jpg(const u8 *d, u32 n) {
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8) return 0;
    static struct idjh hdc[4], hac[4]; static u16 qt[4][64]; struct idjc cc[4]; int ncomp = 0, w = 0, h = 0, ri = 0, hmax = 1, vmax = 1;
    for (int i = 0; i < 4; i++) { hdc[i].ok = hac[i].ok = 0; for (int k = 0; k < 64; k++) qt[i][k] = 1; }
    u32 p = 2; int sof = 0;
    while (p + 4 <= n) {
        if (d[p] != 0xFF) { p++; continue; }
        int m = d[p + 1]; if (m == 0xFF) { p++; continue; }
        if (m == 0xD8 || (m >= 0xD0 && m <= 0xD7) || m == 0x01 || m == 0) { p += 2; continue; }
        u32 L = (u32)(d[p + 2] << 8 | d[p + 3]); const u8 *s = d + p + 4; if (p + 2 + L > n) return 0;
        if (m == 0xDB) { u32 q = 0; while (q < L - 2) { int pq = s[q] >> 4, tq = s[q] & 3; q++; for (int i = 0; i < 64; i++) { qt[tq][idj_zz[i]] = pq ? (u16)(s[q] << 8 | s[q + 1]) : s[q]; q += pq ? 2 : 1; } } }
        else if (m == 0xC4) { u32 q = 0; while (q + 17 <= L - 2) { int tc = s[q] >> 4, th = s[q] & 3; struct idjh *hh = tc ? &hac[th] : &hdc[th]; int tot = 0; hh->bits[0] = 0; for (int i = 1; i <= 16; i++) { hh->bits[i] = s[q + i]; tot += s[q + i]; } q += 17; if (tot > 256 || q + (u32)tot > L - 2) return 0; for (int i = 0; i < tot; i++) hh->val[i] = s[q + i]; q += (u32)tot; idj_mkh(hh); } }
        else if (m == 0xC0 || m == 0xC1) { sof = 1; h = s[1] << 8 | s[2]; w = s[3] << 8 | s[4]; ncomp = s[5]; if (s[0] != 8 || ncomp < 1 || ncomp > 3 || w < 1 || h < 1) return 0;
            for (int i = 0; i < ncomp; i++) { cc[i].id = s[6 + 3 * i]; cc[i].h = s[7 + 3 * i] >> 4; cc[i].v = s[7 + 3 * i] & 15; cc[i].tq = s[8 + 3 * i] & 3; cc[i].dc = 0; if (cc[i].h < 1 || cc[i].h > 4 || cc[i].v < 1 || cc[i].v > 4) return 0; if (cc[i].h > hmax) hmax = cc[i].h; if (cc[i].v > vmax) vmax = cc[i].v; } }
        else if (m == 0xC2 || (m >= 0xC3 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC)) return 0;   /* progressive, lossless, arithmetic: unsupported */
        else if (m == 0xDD) ri = s[0] << 8 | s[1];
        else if (m == 0xDA) {
            if (!sof) return 0;
            int ns = s[0]; if (ns != ncomp) return 0;
            for (int i = 0; i < ns; i++) { for (int k = 0; k < ncomp; k++) if (cc[k].id == s[1 + 2 * i]) { cc[k].td = s[2 + 2 * i] >> 4 & 3; cc[k].ta = s[2 + 2 * i] & 3; } }
            idj_s = d; idj_n = n; idj_p = p + 2 + L; idj_nb = 0; idj_eof = 0;
            int mcw = 8 * hmax, mch = 8 * vmax, mx = (w + mcw - 1) / mcw, my = (h + mch - 1) / mch;
            if (!id_begin(w, h)) return 0;
            /* component planes for one MCU row: up to 3 comps; keep whole MCU row buffer */
            static u8 plane[3][4][4][64];   /* [comp][v][h][64] */
            int cnt = 0;
            for (int yy = 0; yy < my; yy++) for (int xx = 0; xx < mx; xx++) {
                if (ri && cnt && cnt % ri == 0) {      /* restart */
                    idj_nb = 0; while (idj_p + 1 < n && !(idj_s[idj_p] == 0xFF && idj_s[idj_p + 1] >= 0xD0 && idj_s[idj_p + 1] <= 0xD7)) idj_p++; if (idj_p + 1 < n) idj_p += 2; idj_eof = 0;
                    for (int k = 0; k < ncomp; k++) cc[k].dc = 0;
                }
                cnt++;
                for (int k = 0; k < ncomp; k++) for (int bv = 0; bv < cc[k].v; bv++) for (int bh = 0; bh < cc[k].h; bh++) {
                    int blk[64]; for (int i = 0; i < 64; i++) blk[i] = 0;
                    int t = idj_dec(&hdc[cc[k].td]); if (t < 0 || t > 16) goto fin;
                    cc[k].dc += idj_ext(t, idj_bits(t)); blk[0] = cc[k].dc * qt[cc[k].tq][0];
                    for (int i = 1; i < 64;) {
                        int rs = idj_dec(&hac[cc[k].ta]); if (rs < 0) goto fin;
                        int r = rs >> 4, sz = rs & 15;
                        if (!sz) { if (r == 15) { i += 16; continue; } break; }
                        i += r; if (i > 63) break;
                        blk[idj_zz[i]] = idj_ext(sz, idj_bits(sz)) * qt[cc[k].tq][idj_zz[i]]; i++;
                    }
                    idj_idct(blk, plane[k][bv][bh]);
                }
                /* output the MCU */
                for (int py = 0; py < mch; py++) for (int px = 0; px < mcw; px++) {
                    int X = xx * mcw + px, Y = yy * mch + py; if (X >= w || Y >= h) continue;
                    int comp[3];
                    for (int k = 0; k < ncomp; k++) {
                        int sx = px * cc[k].h / hmax, sy = py * cc[k].v / vmax;
                        comp[k] = plane[k][sy >> 3][sx >> 3][(sy & 7) * 8 + (sx & 7)];
                    }
                    int R, G, B;
                    if (ncomp == 1) R = G = B = comp[0];
                    else { int Y1 = comp[0], cb = comp[1] - 128, cr = comp[2] - 128;
                        R = Y1 + ((91881 * cr) >> 16); G = Y1 - ((22554 * cb + 46802 * cr) >> 16); B = Y1 + ((116130 * cb) >> 16);
                        R = R < 0 ? 0 : R > 255 ? 255 : R; G = G < 0 ? 0 : G > 255 ? 255 : G; B = B < 0 ? 0 : B > 255 ? 255 : B; }
                    id_put(X, Y, 0xFF000000u | (u32)R << 16 | (u32)G << 8 | (u32)B);
                }
            }
        fin:
            return id_end();
        }
        p += 2 + L;
    }
    return 0;
}

/* ---- front end ---- */
static int img_decode(const u8 *d, u32 n) {                 /* returns slot+1, or 0 */
    if (n < 12) return 0;
    if (d[0] == 0x89 && d[1] == 'P') return id_png(d, n);
    if (d[0] == 0xFF && d[1] == 0xD8) return id_jpg(d, n);
    if (d[0] == 'G' && d[1] == 'I') return id_gif(d, n);
    if (d[0] == 'B' && d[1] == 'M') return id_bmp(d, n) ? id_end() : 0;
    return 0;
}
static const u32 *img_pixels(int slot, int *w, int *h) {
    if (slot < 0 || slot >= img_nslots) return 0;
    *w = img_slot[slot].w; *h = img_slot[slot].h; return img_pool + img_slot[slot].off;
}
static void img_reset(void) { img_pool_used = 0; img_nslots = 0; }
#endif
