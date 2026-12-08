/* leacted3d.h - Leacted3D: a small software 3D renderer for LeactedOS apps (and anything else that is freestanding).
 *
 *  - integer maths only (apps cannot use the FPU); the only 64-bit tricks are multiplies and one 64/32 division
 *  - perspective-correct textured triangles with a depth buffer, near/side clipping, alpha test, flat tint and distance fog
 *  - you give it two buffers (colour and depth, w*h each); show the colour buffer with api->blit_scaled
 *
 * Coordinates: world units are 1/1024 of a block ("Q10"), left-handed: at yaw 0 +x is to the right, +y up and +z straight ahead.
 * Camera angles are in quarter degrees (1440 = a full turn): yaw 0 looks along +z, positive yaw turns right;
 * pitch > 0 looks up. Texture coordinates are in 1/256 texel ("Q8"). Valid input is any coordinate within +-2^20 (1024 blocks);
 * anything bigger is clamped, never crashes.
 *
 * Usage:   static struct l3d g;
 *          l3d_init(&g, colour, depth, 320, 200);   l3d_clear(&g, 0x87CEEB);
 *          l3d_camera(&g, x, y, z, yaw, pitch, 90);   [90 = degrees across]
 *          l3d_texture(&g, texels, 4, 4);  l3d_flags(&g, L3D_TEX | L3D_FOG | L3D_CULL);  l3d_tint(&g, 256, 256, 256);
 *          l3d_quad(&g, a, b, c, d);       // corners in clockwise order as seen from the front side
 */
#ifndef LEACTED3D_H
#define LEACTED3D_H
#include <stdint.h>
#include <stddef.h>

#define L3D_TEX   1      /* sample the bound texture (otherwise the tint is a flat colour 0..255 per channel) */
#define L3D_ALPHA 2      /* skip texels whose alpha is below 128 */
#define L3D_FOG   4      /* blend towards the fog colour with distance */
#define L3D_CULL  8      /* drop triangles that are not clockwise on the screen (back faces) */
#define L3D_NOZ   16     /* no depth test and no depth write */

typedef struct { int x, y, z; int u, v; } l3d_vert;        /* world Q10, texture Q8 */

struct l3d {
    uint32_t *col, *dep;                 /* w*h each; colour 0xFFRRGGBB, depth = 1/z (bigger is nearer) */
    int w, h, F, cx16, cy16;             /* size, focal length in pixels, screen centre in 1/16 pixel */
    int px, py, pz, ys, yc, ps, pc;      /* camera position (Q10); sin/cos of yaw and pitch (Q12) */
    const uint32_t *tex; int tw, th;     /* bound texture (any size, coordinates clamp to the edge) */
    int flags, tr, tg, tb;               /* flags; tint 0..256 per channel */
    uint32_t fogc; int fog_near, fog_far;
    uint8_t fogtab[16384];               /* fog amount 0..255 by depth */
    uint32_t tris, pixels;               /* statistics, reset by l3d_clear */
};

#define L3D_NEAR 64                      /* near plane: 1/16 block */
#define L3D_UNUSED __attribute__((unused))

/* ------------------------------ maths -------------------------------- */
static int l3d_sin_t[1440];
static int l3d_sin_ready;
L3D_UNUSED static void l3d_tables(void) {                  /* first quadrant by the 2cos recurrence in Q30 (stored as Q12), the rest by symmetry */
    if (l3d_sin_ready) return;
    const int64_t C = 1073731603LL, S1 = 4685068LL;
    int64_t a = 0, b = S1;
    l3d_sin_t[0] = 0; l3d_sin_t[1] = (int)((b + (1 << 17)) >> 18);
    for (int i = 2; i <= 360; i++) {
        int64_t n = ((2 * C * b) >> 30) - a;
        a = b; b = n;
        l3d_sin_t[i] = (int)((b + (1 << 17)) >> 18);
    }
    l3d_sin_t[360] = 4096;
    for (int i = 361; i <= 720; i++) l3d_sin_t[i] = l3d_sin_t[720 - i];
    for (int i = 721; i < 1440; i++) l3d_sin_t[i] = -l3d_sin_t[i - 720];
    l3d_sin_ready = 1;
}
L3D_UNUSED static int l3d_sinq(int a) { a %= 1440; if (a < 0) a += 1440; return l3d_sin_t[a]; }       /* Q12 */
L3D_UNUSED static int l3d_cosq(int a) { return l3d_sinq(a + 360); }

/* signed 64/32 division with the x86 DIV instruction (no libgcc); the quotient is clamped to 32 bits */
static int64_t l3d_div(int64_t n, int32_t d) {
    if (d == 0) return n < 0 ? -(int64_t)0xFFFFFFFFu : (int64_t)0xFFFFFFFFu;
    int neg = 0; uint64_t un; uint32_t ud;
    if (n < 0) { neg = 1; un = 0 - (uint64_t)n; } else un = (uint64_t)n;
    if (d < 0) { neg ^= 1; ud = 0u - (uint32_t)d; } else ud = (uint32_t)d;
    uint32_t hi = (uint32_t)(un >> 32), lo = (uint32_t)un, q;
    if (hi >= ud) q = 0xFFFFFFFFu;
    else { uint32_t r; __asm__("divl %4" : "=a"(q), "=d"(r) : "a"(lo), "d"(hi), "r"(ud) : "cc"); }
    return neg ? -(int64_t)q : (int64_t)q;
}
static int l3d_clamp(int64_t v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : (int)v; }

/* ------------------------------ set-up ------------------------------- */
L3D_UNUSED static void l3d_fog(struct l3d *g, uint32_t rgb, int near_blocks, int far_blocks) {
    g->fogc = rgb; g->fog_near = near_blocks * 1024; g->fog_far = far_blocks * 1024;
    if (g->fog_far <= g->fog_near) g->fog_far = g->fog_near + 1;
    for (int i = 0; i < 16384; i++) {                    /* index = (1/z) >> 10 */
        int64_t z = i ? l3d_div((int64_t)1 << 30, i << 10) : 0x7fffffff;
        int f = z <= g->fog_near ? 0 : z >= g->fog_far ? 255 : (int)l3d_div((z - g->fog_near) * 255, g->fog_far - g->fog_near);
        g->fogtab[i] = (uint8_t)f;
    }
}
L3D_UNUSED static void l3d_init(struct l3d *g, uint32_t *col, uint32_t *dep, int w, int h) {
    l3d_tables();
    g->col = col; g->dep = dep; g->w = w < 1 ? 1 : w; g->h = h < 1 ? 1 : h;
    g->cx16 = g->w * 8; g->cy16 = g->h * 8;
    g->F = g->w / 2; g->px = g->py = g->pz = 0; g->ys = 0; g->yc = 4096; g->ps = 0; g->pc = 4096;
    g->tex = 0; g->tw = g->th = 1; g->flags = 0; g->tr = g->tg = g->tb = 256; g->tris = g->pixels = 0;
    l3d_fog(g, 0x808080, 16, 32);
}
L3D_UNUSED static void l3d_camera(struct l3d *g, int x, int y, int z, int yaw, int pitch, int fov_degrees) {
    g->px = x; g->py = y; g->pz = z;
    if (pitch > 350) pitch = 350;                        /* +-87.5 degrees */
    if (pitch < -350) pitch = -350;
    g->ys = l3d_sinq(yaw); g->yc = l3d_cosq(yaw); g->ps = l3d_sinq(pitch); g->pc = l3d_cosq(pitch);
    if (fov_degrees < 20) fov_degrees = 20;
    if (fov_degrees > 150) fov_degrees = 150;
    int half = fov_degrees * 2;                          /* half the angle in quarter degrees */
    int t = l3d_sinq(half) , c = l3d_cosq(half);         /* tan = sin/cos */
    g->F = c > 8 ? (int)l3d_div((int64_t)(g->w / 2) * c, t) : g->w * 8;
    if (g->F < 1) g->F = 1;
}
L3D_UNUSED static void l3d_texture(struct l3d *g, const uint32_t *argb, int w, int h) { g->tex = argb; g->tw = w < 1 ? 1 : w; g->th = h < 1 ? 1 : h; }
L3D_UNUSED static void l3d_flags(struct l3d *g, int f) { g->flags = f; }
L3D_UNUSED static void l3d_tint(struct l3d *g, int r, int gg, int b) { g->tr = r; g->tg = gg; g->tb = b; }
L3D_UNUSED static void l3d_clear(struct l3d *g, uint32_t rgb) {
    uint32_t c = 0xFF000000u | rgb; int n = g->w * g->h;
    for (int i = 0; i < n; i++) { g->col[i] = c; g->dep[i] = 0; }
    g->tris = g->pixels = 0;
}

/* --------------------------- triangle setup -------------------------- */
struct l3d_sv { int x, y, z, u, v; };                  /* camera space (Q10), texture Q8 */
struct l3d_pv { int sx, sy; int iz; int uz, vz; };     /* screen 1/16 pixel, 1/z, u/z, v/z */

static void l3d_raster(struct l3d *g, const struct l3d_pv *a, const struct l3d_pv *b, const struct l3d_pv *c) {
    int64_t area = (int64_t)(b->sx - a->sx) * (c->sy - a->sy) - (int64_t)(c->sx - a->sx) * (b->sy - a->sy);
    if (area < 0) {
        if (g->flags & L3D_CULL) return;
        const struct l3d_pv *t = b; b = c; c = t; area = -area;
    }
    if (area < 16) return;                              /* too thin to see */
    g->tris++;
    int minx = a->sx, maxx = a->sx, miny = a->sy, maxy = a->sy;
    if (b->sx < minx) { minx = b->sx; }
    if (c->sx < minx) { minx = c->sx; }
    if (b->sx > maxx) { maxx = b->sx; }
    if (c->sx > maxx) { maxx = c->sx; }
    if (b->sy < miny) { miny = b->sy; }
    if (c->sy < miny) { miny = c->sy; }
    if (b->sy > maxy) { maxy = b->sy; }
    if (c->sy > maxy) { maxy = c->sy; }
    int x0 = (minx - 8 + 15) >> 4, x1 = (maxx - 8) >> 4, y0 = (miny - 8 + 15) >> 4, y1 = (maxy - 8) >> 4;   /* pixel centres inside the box */
    if (x0 < 0) { x0 = 0; }
    if (y0 < 0) { y0 = 0; }
    if (x1 > g->w - 1) { x1 = g->w - 1; }
    if (y1 > g->h - 1) { y1 = g->h - 1; }
    if (x0 > x1 || y0 > y1) return;

    /* edge functions: e(a,b,p) = (b.x-a.x)(p.y-a.y) - (b.y-a.y)(p.x-a.x), positive inside; top/left edges include their pixels */
    const struct l3d_pv *v[3] = { a, b, c };
    int ex[3], ey[3], bias[3];                           /* e(X,Y) = ex*(Y - ya) ... kept as dx,dy increments */
    int64_t e0[3];
    int dxs[3], dys[3];
    int px16 = x0 * 16 + 8, py16 = y0 * 16 + 8;
    for (int i = 0; i < 3; i++) {
        const struct l3d_pv *p = v[(i + 1) % 3], *q = v[(i + 2) % 3];      /* edge opposite vertex i: p -> q */
        int dx = q->sx - p->sx, dy = q->sy - p->sy;
        ex[i] = dx; ey[i] = dy;
        bias[i] = (dy < 0 || (dy == 0 && dx > 0)) ? 0 : -1;
        e0[i] = (int64_t)dx * (py16 - p->sy) - (int64_t)dy * (px16 - p->sx) + bias[i];
        dxs[i] = -dy * 16;                               /* change of e per pixel step in x */
        dys[i] = dx * 16;                                /* ... and in y */
    }
    /* plane equations for 1/z, u/z, v/z: value = A0 + gx*(X-a.sx) + gy*(Y-a.sy), Q12 per 1/16 pixel */
    int64_t base[3], gx[3], gy[3];
    int A0[3] = { a->iz, a->uz, a->vz }, A1[3] = { b->iz, b->uz, b->vz }, A2[3] = { c->iz, c->uz, c->vz };
    int bx = b->sx - a->sx, by = b->sy - a->sy, cx = c->sx - a->sx, cy = c->sy - a->sy;
    int32_t area32 = area > 0x7fffffff ? 0x7fffffff : (int32_t)area;
    for (int k = 0; k < 3; k++) {
        int64_t d1 = (int64_t)A1[k] - A0[k], d2 = (int64_t)A2[k] - A0[k];
        int64_t nx = (d1 * cy - d2 * by) * 4096, ny = (d2 * bx - d1 * cx) * 4096;
        gx[k] = l3d_div(nx, area32); gy[k] = l3d_div(ny, area32);
        base[k] = ((int64_t)A0[k] * 4096) + gx[k] * (px16 - a->sx) + gy[k] * (py16 - a->sy);
    }
    const int tex = (g->flags & L3D_TEX) && g->tex, alpha = g->flags & L3D_ALPHA, fog = g->flags & L3D_FOG, noz = g->flags & L3D_NOZ;
    const int tr = g->tr, tg = g->tg, tb = g->tb;
    const uint32_t fc = g->fogc;
    const int fr = (fc >> 16) & 255, fgc = (fc >> 8) & 255, fb = fc & 255;
    const int tw = g->tw, th = g->th;
    for (int y = y0; y <= y1; y++) {
        int64_t E0 = e0[0], E1 = e0[1], E2 = e0[2];
        int64_t Z = base[0], U = base[1], V = base[2];
        int entered = 0;
        uint32_t *crow = g->col + (size_t)y * g->w, *drow = g->dep + (size_t)y * g->w;
        int x = x0;
        int tu = 0, tv = 0, du = 0, dv = 0, chunk = 0;
        for (; x <= x1; x++) {
            if ((E0 | E1 | E2) >= 0) {
                entered = 1;
                int32_t iz = (int32_t)(Z >> 12);
                if (iz < 1) iz = 1;
                if (noz || (uint32_t)iz > drow[x]) {
                    int r, gg, bb;
                    if (tex) {
                        if (chunk == 0) {                         /* exact u,v here and 8 pixels on; straight lines in between */
                            int32_t i0 = iz, uz0 = (int32_t)(U >> 12), vz0 = (int32_t)(V >> 12);
                            int64_t Z8 = Z + gx[0] * 128, U8 = U + gx[1] * 128, V8 = V + gx[2] * 128;
                            int32_t i1 = (int32_t)(Z8 >> 12), uz1 = (int32_t)(U8 >> 12), vz1 = (int32_t)(V8 >> 12);
                            if (i1 < 1) i1 = 1;
                            int u0 = l3d_clamp(l3d_div((int64_t)uz0 * 256, i0), -(1 << 22), 1 << 22), v0 = l3d_clamp(l3d_div((int64_t)vz0 * 256, i0), -(1 << 22), 1 << 22);
                            int u1 = l3d_clamp(l3d_div((int64_t)uz1 * 256, i1), -(1 << 22), 1 << 22), v1 = l3d_clamp(l3d_div((int64_t)vz1 * 256, i1), -(1 << 22), 1 << 22);
                            tu = u0 * 16; tv = v0 * 16; du = ((u1 - u0) * 16) / 8; dv = ((v1 - v0) * 16) / 8;
                            chunk = 8;
                        }
                        int ix = tu >> 12, iy = tv >> 12;         /* Q12 -> texel */
                        if (ix < 0) ix = 0; else if (ix >= tw) ix = tw - 1;
                        if (iy < 0) iy = 0; else if (iy >= th) iy = th - 1;
                        uint32_t t = g->tex[(size_t)iy * tw + ix];
                        if (alpha && (t >> 24) < 128) goto skip;
                        r = ((t >> 16) & 255) * tr >> 8; gg = ((t >> 8) & 255) * tg >> 8; bb = (t & 255) * tb >> 8;
                        if (r > 255) { r = 255; }
                        if (gg > 255) { gg = 255; }
                        if (bb > 255) { bb = 255; }
                    } else { r = tr > 255 ? 255 : tr; gg = tg > 255 ? 255 : tg; bb = tb > 255 ? 255 : tb; }
                    if (fog) {
                        int idx = iz >> 10; if (idx > 16383) idx = 16383;
                        int f = g->fogtab[idx];
                        r += (fr - r) * f / 255; gg += (fgc - gg) * f / 255; bb += (fb - bb) * f / 255;
                    }
                    crow[x] = 0xFF000000u | (uint32_t)(r << 16) | (uint32_t)(gg << 8) | (uint32_t)bb;
                    if (!noz) drow[x] = (uint32_t)iz;
                    g->pixels++;
                }
            skip:;
            } else if (entered) break;
            if (chunk) { chunk--; tu += du; tv += dv; }
            E0 += dxs[0]; E1 += dxs[1]; E2 += dxs[2];
            Z += gx[0] * 16; U += gx[1] * 16; V += gx[2] * 16;
        }
        for (int i = 0; i < 3; i++) e0[i] += dys[i];
        base[0] += gy[0] * 16; base[1] += gy[1] * 16; base[2] += gy[2] * 16;
    }
    (void)ex; (void)ey;
}

static void l3d_project(const struct l3d *g, const struct l3d_sv *s, struct l3d_pv *p) {
    int z = s->z < L3D_NEAR ? L3D_NEAR : s->z;
    int64_t sx = g->cx16 + l3d_div((int64_t)s->x * g->F * 16, z);
    int64_t sy = g->cy16 - l3d_div((int64_t)s->y * g->F * 16, z);
    p->sx = l3d_clamp(sx, -64, g->w * 16 + 64);
    p->sy = l3d_clamp(sy, -64, g->h * 16 + 64);
    int iz = (int)((1 << 30) / z);
    p->iz = iz;
    p->uz = (int)(((int64_t)s->u * iz) >> 8);
    p->vz = (int)(((int64_t)s->v * iz) >> 8);
}

/* distance of a camera-space point to each of the five frustum planes (>= 0 is inside) */
static int64_t l3d_plane(const struct l3d *g, int pl, const struct l3d_sv *s) {
    switch (pl) {
    case 0: return (int64_t)s->z - L3D_NEAR;
    case 1: return (int64_t)s->x * g->F + (int64_t)(g->cx16 >> 4) * s->z;                 /* left   */
    case 2: return (int64_t)((g->w * 16 - g->cx16) >> 4) * s->z - (int64_t)s->x * g->F;     /* right  */
    case 3: return (int64_t)(g->cy16 >> 4) * s->z - (int64_t)s->y * g->F;                 /* top    */
    default: return (int64_t)s->y * g->F + (int64_t)((g->h * 16 - g->cy16) >> 4) * s->z;    /* bottom */
    }
}

/* draw one triangle given in world space */
L3D_UNUSED static void l3d_tri(struct l3d *g, const l3d_vert *a, const l3d_vert *b, const l3d_vert *c) {
    struct l3d_sv poly[2][9];
    const l3d_vert *in[3] = { a, b, c };
    int n = 3, cur = 0;
    for (int i = 0; i < 3; i++) {                        /* world -> camera */
        int64_t rx = (int64_t)in[i]->x - g->px, ry = (int64_t)in[i]->y - g->py, rz = (int64_t)in[i]->z - g->pz;
        rx = l3d_clamp(rx, -(1 << 20), 1 << 20); ry = l3d_clamp(ry, -(1 << 20), 1 << 20); rz = l3d_clamp(rz, -(1 << 20), 1 << 20);
        int64_t xc = (rx * g->yc - rz * g->ys) >> 12;
        int64_t zf = (rx * g->ys + rz * g->yc) >> 12;
        int64_t yc = (ry * g->pc - zf * g->ps) >> 12;
        int64_t zc = (ry * g->ps + zf * g->pc) >> 12;
        poly[0][i].x = l3d_clamp(xc, -(1 << 21), 1 << 21); poly[0][i].y = l3d_clamp(yc, -(1 << 21), 1 << 21);
        poly[0][i].z = l3d_clamp(zc, -(1 << 21), 1 << 21);
        poly[0][i].u = l3d_clamp(in[i]->u, -(1 << 24), 1 << 24); poly[0][i].v = l3d_clamp(in[i]->v, -(1 << 24), 1 << 24);
    }
    {   /* trivially outside one plane? */
        for (int pl = 0; pl < 5; pl++) {
            int out = 0;
            for (int i = 0; i < 3; i++) if (l3d_plane(g, pl, &poly[0][i]) < 0) out++;
            if (out == 3) return;
        }
    }
    for (int pl = 0; pl < 5 && n >= 3; pl++) {           /* Sutherland-Hodgman against the five planes */
        struct l3d_sv *src = poly[cur], *dst = poly[cur ^ 1];
        int m = 0;
        for (int i = 0; i < n; i++) {
            const struct l3d_sv *p = &src[i], *q = &src[(i + 1) % n];
            int64_t dp = l3d_plane(g, pl, p), dq = l3d_plane(g, pl, q);
            if (dp >= 0 && m < 9) dst[m++] = *p;
            if ((dp >= 0) != (dq >= 0) && m < 9) {
                int64_t t = l3d_div(dp * 65536, (int32_t)l3d_clamp(dp - dq, -0x7fffffff, 0x7fffffff));    /* 0..65536 */
                struct l3d_sv r;
                r.x = (int)(p->x + (((int64_t)q->x - p->x) * t >> 16)); r.y = (int)(p->y + (((int64_t)q->y - p->y) * t >> 16));
                r.z = (int)(p->z + (((int64_t)q->z - p->z) * t >> 16));
                r.u = (int)(p->u + (((int64_t)q->u - p->u) * t >> 16)); r.v = (int)(p->v + (((int64_t)q->v - p->v) * t >> 16));
                dst[m++] = r;
            }
        }
        n = m; cur ^= 1;
    }
    if (n < 3) return;
    struct l3d_pv pv[9];
    for (int i = 0; i < n; i++) l3d_project(g, &poly[cur][i], &pv[i]);
    for (int i = 1; i + 1 < n; i++) l3d_raster(g, &pv[0], &pv[i], &pv[i + 1]);
}

/* a quad a-b-c-d (clockwise as seen from the front) = two triangles */
L3D_UNUSED static void l3d_quad(struct l3d *g, const l3d_vert *a, const l3d_vert *b, const l3d_vert *c, const l3d_vert *d) {
    l3d_tri(g, a, b, c);
    l3d_tri(g, a, c, d);
}

#endif
