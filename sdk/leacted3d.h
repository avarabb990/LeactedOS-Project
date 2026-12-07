/*
 * leacted3d.h - small integer-only 3D software rasterizer for LeactOS apps
 *
 * Fixed point is signed 16.16.  The implementation is header-only and uses
 * no floating-point operations or 64-bit division.
 */
#ifndef LEACTED3D_H
#define LEACTED3D_H

#include <stdint.h>

typedef int32_t l3d_fixed;
typedef l3d_fixed l3d_fixed_t;

#define L3D_FIXED_SHIFT 16
#define L3D_FIXED_ONE ((l3d_fixed)65536)
#define L3D_FIXED_HALF ((l3d_fixed)32768)
#define L3D_FONE L3D_FIXED_ONE
#define L3D_ONE L3D_FIXED_ONE

typedef struct l3d_vec3 {
    l3d_fixed x, y, z;
} l3d_vec3;

typedef struct l3d_vertex {
    l3d_fixed x, y, z;
    l3d_fixed u, v;
} l3d_vertex;
typedef l3d_vertex l3d_vert;

typedef struct l3d_texture {
    const uint32_t *pixels;
    int width, height;
} l3d_texture;

typedef struct l3d_framebuffer {
    int width, height;
    uint32_t *color;
    l3d_fixed *depth;
} l3d_framebuffer;

typedef struct l3d_context {
    l3d_framebuffer frame;
    l3d_fixed cx, cy;
    l3d_fixed focal_x, focal_y;
    l3d_fixed near_z;
    l3d_fixed fog_near, fog_far;
    uint32_t fog_color;
} l3d_context;

#ifndef L3D_CLIP_MAX
#define L3D_CLIP_MAX 5
#endif

static inline l3d_fixed l3d_int(int v) { return (l3d_fixed)v * L3D_FIXED_ONE; }
static inline l3d_fixed l3d_from_int(int v) { return (l3d_fixed)v * L3D_FIXED_ONE; }
static inline int l3d_to_int(l3d_fixed v) { return v / L3D_FIXED_ONE; }
static inline int l3d_floor(l3d_fixed v) { return v >= 0 ? v / L3D_FIXED_ONE : -(((-v) + L3D_FIXED_ONE - 1) / L3D_FIXED_ONE); }
static inline l3d_fixed l3d_frac(int n, int d) {
    if (!d) return 0;
    return (l3d_fixed)((n * L3D_FIXED_ONE) / d);
}

static inline l3d_fixed l3d_saturate_u32(uint32_t v) {
    return v > 0x7FFFFFFFu ? (l3d_fixed)0x7FFFFFFF : (l3d_fixed)v;
}

static inline l3d_fixed l3d_fixed_add(l3d_fixed a, l3d_fixed b) {
    uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
    uint32_t r = ua + ub;
    if (((ua ^ r) & (ub ^ r) & 0x80000000u) != 0)
        return (a >= 0) ? (l3d_fixed)0x7FFFFFFF : (l3d_fixed)0x80000000;
    return (l3d_fixed)r;
}

static inline l3d_fixed l3d_fixed_sub(l3d_fixed a, l3d_fixed b) {
    uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
    uint32_t r = ua - ub;
    if (((ua ^ ub) & (ua ^ r) & 0x80000000u) != 0)
        return (a >= 0) ? (l3d_fixed)0x7FFFFFFF : (l3d_fixed)0x80000000;
    return (l3d_fixed)r;
}

static inline l3d_fixed l3d_fixed_mul(l3d_fixed a, l3d_fixed b) {
    int negative = (a < 0) ^ (b < 0);
    uint32_t ua = a < 0 ? (uint32_t)(-(int64_t)a) : (uint32_t)a;
    uint32_t ub = b < 0 ? (uint32_t)(-(int64_t)b) : (uint32_t)b;
    uint32_t ai = ua >> 16, af = ua & 65535u;
    uint32_t bi = ub >> 16, bf = ub & 65535u;
    if (ai && bi && ai > 32767u / bi) return negative ? (l3d_fixed)0x80000000 : (l3d_fixed)0x7FFFFFFF;
    uint32_t mag = (ai * bi) << 16;
    uint32_t terms = ai * bf;
    if (0xFFFFFFFFu - mag < terms) mag = 0xFFFFFFFFu;
    else mag += terms;
    terms = af * bi;
    if (0xFFFFFFFFu - mag < terms) mag = 0xFFFFFFFFu;
    else mag += terms;
    terms = (af * bf) >> 16;
    if (0xFFFFFFFFu - mag < terms) mag = 0xFFFFFFFFu;
    else mag += terms;
    if (mag > 0x80000000u) mag = negative ? 0x80000000u : 0x7FFFFFFFu;
    if (negative) {
        return mag == 0x80000000u ? (l3d_fixed)0x80000000 : -(l3d_fixed)mag;
    }
    return (l3d_fixed)mag;
}

static inline l3d_fixed l3d_fadd(l3d_fixed a, l3d_fixed b) { return l3d_fixed_add(a, b); }
static inline l3d_fixed l3d_fsub(l3d_fixed a, l3d_fixed b) { return l3d_fixed_sub(a, b); }
static inline l3d_fixed l3d_fmul(l3d_fixed a, l3d_fixed b) { return l3d_fixed_mul(a, b); }
static inline l3d_fixed l3d_mul(l3d_fixed a, l3d_fixed b) { return l3d_fixed_mul(a, b); }

/* Unsigned 64-bit / 32-bit long division.  It intentionally contains no
 * 64-bit divide instruction or division helper call. */
static inline uint64_t l3d_udiv64(uint64_t n, uint32_t d) {
    uint64_t q = 0, rem = 0;
    int i;
    if (!d) return 0;
    for (i = 63; i >= 0; --i) {
        rem = (rem << 1) | ((n >> i) & 1u);
        if (rem >= d) {
            rem -= d;
            q |= ((uint64_t)1 << i);
        }
    }
    return q;
}

static inline l3d_fixed l3d_fixed_div(l3d_fixed a, l3d_fixed b) {
    int negative;
    uint64_t n;
    uint64_t q;
    uint32_t ua, ub;
    if (!b) return a >= 0 ? (l3d_fixed)0x7FFFFFFF : (l3d_fixed)0x80000000;
    negative = (a < 0) ^ (b < 0);
    ua = a < 0 ? (uint32_t)(-(int64_t)a) : (uint32_t)a;
    ub = b < 0 ? (uint32_t)(-(int64_t)b) : (uint32_t)b;
    n = (uint64_t)ua << 16;
    q = l3d_udiv64(n, ub);
    if (q > 0x7FFFFFFFu) q = negative ? 0x80000000u : 0x7FFFFFFFu;
    if (negative) return q == 0x80000000u ? (l3d_fixed)0x80000000 : -(l3d_fixed)q;
    return (l3d_fixed)q;
}

static inline l3d_fixed l3d_fdiv(l3d_fixed a, l3d_fixed b) { return l3d_fixed_div(a, b); }
static inline l3d_fixed l3d_div(l3d_fixed a, l3d_fixed b) { return l3d_fixed_div(a, b); }
static inline l3d_fixed l3d_recip(l3d_fixed v) { return l3d_fixed_div(L3D_FIXED_ONE, v); }

static inline l3d_fixed l3d_clamp(l3d_fixed v, l3d_fixed lo, l3d_fixed hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline l3d_vec3 l3d_vec(l3d_fixed x, l3d_fixed y, l3d_fixed z) {
    l3d_vec3 v = { x, y, z };
    return v;
}

static inline l3d_vertex l3d_make_vertex(l3d_fixed x, l3d_fixed y, l3d_fixed z, l3d_fixed u, l3d_fixed v) {
    l3d_vertex r = { x, y, z, u, v };
    return r;
}

static inline uint32_t l3d_rgb(uint32_t r, uint32_t g, uint32_t b) {
    r &= 255u; g &= 255u; b &= 255u;
    return (r << 16) | (g << 8) | b;
}

static inline void l3d_frame_init(l3d_framebuffer *frame, int width, int height,
                                  uint32_t *color, l3d_fixed *depth) {
    frame->width = width;
    frame->height = height;
    frame->color = color;
    frame->depth = depth;
}

static inline void l3d_context_init(l3d_context *ctx, l3d_framebuffer *frame,
                                    l3d_fixed focal_x, l3d_fixed focal_y,
                                    l3d_fixed near_z) {
    ctx->frame = *frame;
    ctx->cx = (l3d_fixed)frame->width * L3D_FIXED_HALF;
    ctx->cy = (l3d_fixed)frame->height * L3D_FIXED_HALF;
    ctx->focal_x = focal_x;
    ctx->focal_y = focal_y;
    ctx->near_z = near_z;
    ctx->fog_near = (l3d_fixed)(16 * L3D_FIXED_ONE);
    ctx->fog_far = (l3d_fixed)(64 * L3D_FIXED_ONE);
    ctx->fog_color = 0x7A8290u;
}

static inline void l3d_clear(l3d_context *ctx, uint32_t color) {
    int i, n = ctx->frame.width * ctx->frame.height;
    for (i = 0; i < n; ++i) ctx->frame.color[i] = color;
    if (ctx->frame.depth) {
        for (i = 0; i < n; ++i) ctx->frame.depth[i] = 0;
    }
}

static inline void l3d_zclear(l3d_context *ctx) {
    int i, n = ctx->frame.width * ctx->frame.height;
    if (ctx->frame.depth) for (i = 0; i < n; ++i) ctx->frame.depth[i] = 0;
}

static inline l3d_vertex l3d_clip_lerp(l3d_vertex a, l3d_vertex b, l3d_fixed t) {
    l3d_fixed mt = L3D_FIXED_ONE - t;
    l3d_vertex r;
    r.x = l3d_fixed_add(l3d_fixed_mul(a.x, mt), l3d_fixed_mul(b.x, t));
    r.y = l3d_fixed_add(l3d_fixed_mul(a.y, mt), l3d_fixed_mul(b.y, t));
    r.z = l3d_fixed_add(l3d_fixed_mul(a.z, mt), l3d_fixed_mul(b.z, t));
    r.u = l3d_fixed_add(l3d_fixed_mul(a.u, mt), l3d_fixed_mul(b.u, t));
    r.v = l3d_fixed_add(l3d_fixed_mul(a.v, mt), l3d_fixed_mul(b.v, t));
    return r;
}

static inline int l3d_clip_near(l3d_context *ctx, l3d_vertex a,
                                l3d_vertex b, l3d_vertex c,
                                l3d_vertex out[L3D_CLIP_MAX]) {
    l3d_vertex in[3], temp[L3D_CLIP_MAX];
    int ni = 3, nt = 0, i;
    in[0] = a; in[1] = b; in[2] = c;
    for (i = 0; i < ni; ++i) {
        l3d_vertex s = in[i];
        l3d_vertex e = in[(i + 1) % ni];
        int si = s.z >= ctx->near_z;
        int ei = e.z >= ctx->near_z;
        if (si != ei) {
            l3d_fixed den = l3d_fixed_sub(e.z, s.z);
            l3d_fixed t = den ? l3d_fixed_div(l3d_fixed_sub(ctx->near_z, s.z), den) : 0;
            l3d_vertex cross = l3d_clip_lerp(s, e, t);
            cross.z = ctx->near_z;
            temp[nt++] = cross;
        }
        if (ei) temp[nt++] = e;
    }
    for (i = 0; i < nt && i < L3D_CLIP_MAX; ++i) out[i] = temp[i];
    return nt > L3D_CLIP_MAX ? L3D_CLIP_MAX : nt;
}

static inline int l3d_clip_triangle(l3d_context *ctx, l3d_vertex a,
                                    l3d_vertex b, l3d_vertex c,
                                    l3d_vertex out[L3D_CLIP_MAX]) {
    return l3d_clip_near(ctx, a, b, c, out);
}

static inline uint32_t l3d_texture_sample(const l3d_texture *tex, l3d_fixed u, l3d_fixed v) {
    int tx, ty;
    if (!tex || !tex->pixels || tex->width <= 0 || tex->height <= 0) return 0xFFFFFFFFu;
    tx = u / L3D_FIXED_ONE;
    ty = v / L3D_FIXED_ONE;
    tx %= tex->width; if (tx < 0) tx += tex->width;
    ty %= tex->height; if (ty < 0) ty += tex->height;
    return tex->pixels[ty * tex->width + tx] & 0xFFFFFFu;
}

static inline uint32_t l3d_fog_blend(uint32_t color, uint32_t fog, l3d_fixed amount) {
    l3d_fixed one = L3D_FIXED_ONE - amount;
    uint32_t cr = (color >> 16) & 255u, cg = (color >> 8) & 255u, cb = color & 255u;
    uint32_t fr = (fog >> 16) & 255u, fg = (fog >> 8) & 255u, fb = fog & 255u;
    uint32_t r = (uint32_t)(((int32_t)cr * (int32_t)one + (int32_t)fr * (int32_t)amount) >> 16);
    uint32_t g = (uint32_t)(((int32_t)cg * (int32_t)one + (int32_t)fg * (int32_t)amount) >> 16);
    uint32_t b = (uint32_t)(((int32_t)cb * (int32_t)one + (int32_t)fb * (int32_t)amount) >> 16);
    if (r > 255u) r = 255u;
    if (g > 255u) g = 255u;
    if (b > 255u) b = 255u;
    return (r << 16) | (g << 8) | b;
}

static inline l3d_fixed l3d_screen_x(l3d_context *ctx, l3d_vertex v) {
    l3d_fixed rx = l3d_fixed_div(v.x, v.z);
    return l3d_fixed_add(ctx->cx, l3d_fixed_mul(rx, ctx->focal_x));
}

static inline l3d_fixed l3d_screen_y(l3d_context *ctx, l3d_vertex v) {
    l3d_fixed ry = l3d_fixed_div(v.y, v.z);
    return l3d_fixed_sub(ctx->cy, l3d_fixed_mul(ry, ctx->focal_y));
}

typedef struct l3d_screen_vertex {
    int x, y;
    l3d_fixed z, u, v;
} l3d_screen_vertex;

static inline l3d_fixed l3d_abs_fixed(l3d_fixed v) {
    return v < 0 ? (v == (l3d_fixed)0x80000000 ? (l3d_fixed)0x7FFFFFFF : -v) : v;
}

static inline int l3d_point_to_x(l3d_fixed v) { return v / L3D_FIXED_ONE; }
static inline int l3d_point_to_y(l3d_fixed v) { return v / L3D_FIXED_ONE; }

static inline l3d_screen_vertex l3d_project(l3d_context *ctx, l3d_vertex v) {
    l3d_screen_vertex r;
    r.x = l3d_point_to_x(l3d_screen_x(ctx, v));
    r.y = l3d_point_to_y(l3d_screen_y(ctx, v));
    r.z = v.z;
    r.u = v.u;
    r.v = v.v;
    return r;
}

static inline void l3d_draw_textured_triangle(l3d_context *ctx,
                                               const l3d_texture *tex,
                                               l3d_vertex a,
                                               l3d_vertex b,
                                               l3d_vertex c) {
    l3d_vertex clipped[L3D_CLIP_MAX];
    int nc = l3d_clip_triangle(ctx, a, b, c, clipped);
    int fan;
    if (nc < 3) return;

    for (fan = 1; fan + 1 < nc; ++fan) {
        l3d_vertex va = clipped[0], vb = clipped[fan], vc = clipped[fan + 1];
        l3d_screen_vertex sa = l3d_project(ctx, va);
        l3d_screen_vertex sb = l3d_project(ctx, vb);
        l3d_screen_vertex sc = l3d_project(ctx, vc);
        int area = (sb.x - sa.x) * (sc.y - sa.y) - (sb.y - sa.y) * (sc.x - sa.x);
        int minx, miny, maxx, maxy, x, y;
        if (!area) continue;
        if (area < 0) {
            l3d_screen_vertex tmp = sb; sb = sc; sc = tmp;
            area = -area;
        }
        minx = sa.x < sb.x ? sa.x : sb.x; if (sc.x < minx) minx = sc.x;
        miny = sa.y < sb.y ? sa.y : sb.y; if (sc.y < miny) miny = sc.y;
        maxx = sa.x > sb.x ? sa.x : sb.x; if (sc.x > maxx) maxx = sc.x;
        maxy = sa.y > sb.y ? sa.y : sb.y; if (sc.y > maxy) maxy = sc.y;
        if (minx < 0) minx = 0;
        if (miny < 0) miny = 0;
        if (maxx >= ctx->frame.width) maxx = ctx->frame.width - 1;
        if (maxy >= ctx->frame.height) maxy = ctx->frame.height - 1;

        for (y = miny; y <= maxy; ++y) for (x = minx; x <= maxx; ++x) {
            int w0 = (sb.y - sc.y) * (x - sc.x) + (sc.x - sb.x) * (y - sc.y);
            int w1 = (sc.y - sa.y) * (x - sa.x) + (sa.x - sc.x) * (y - sa.y);
            int w2 = area - w0 - w1;
            if (w0 < 0 || w1 < 0 || w2 < 0) continue;

            l3d_fixed la = l3d_fixed_div((l3d_fixed)w0, (l3d_fixed)area);
            l3d_fixed lb = l3d_fixed_div((l3d_fixed)w1, (l3d_fixed)area);
            l3d_fixed lc = l3d_fixed_sub(L3D_FIXED_ONE, l3d_fixed_add(la, lb));
            l3d_fixed qa = l3d_fixed_div(L3D_FIXED_ONE, sa.z);
            l3d_fixed qb = l3d_fixed_div(L3D_FIXED_ONE, sb.z);
            l3d_fixed qc = l3d_fixed_div(L3D_FIXED_ONE, sc.z);
            l3d_fixed q = l3d_fixed_add(l3d_fixed_add(l3d_fixed_mul(la, qa),
                                                       l3d_fixed_mul(lb, qb)),
                                        l3d_fixed_mul(lc, qc));
            int off;
            l3d_fixed uq, vq, u, v, z;
            uint32_t ccol;
            if (q <= 0) continue;
            uq = l3d_fixed_add(l3d_fixed_add(l3d_fixed_mul(la, l3d_fixed_mul(sa.u, qa)),
                                               l3d_fixed_mul(lb, l3d_fixed_mul(sb.u, qb))),
                                l3d_fixed_mul(lc, l3d_fixed_mul(sc.u, qc)));
            vq = l3d_fixed_add(l3d_fixed_add(l3d_fixed_mul(la, l3d_fixed_mul(sa.v, qa)),
                                               l3d_fixed_mul(lb, l3d_fixed_mul(sb.v, qb))),
                                l3d_fixed_mul(lc, l3d_fixed_mul(sc.v, qc)));
            u = l3d_fixed_div(uq, q);
            v = l3d_fixed_div(vq, q);
            z = l3d_fixed_div(L3D_FIXED_ONE, q);
            off = y * ctx->frame.width + x;

            if (ctx->frame.depth) {
                if (ctx->frame.depth[off] && q <= ctx->frame.depth[off]) continue;
                ctx->frame.depth[off] = q;
            }
            ccol = l3d_texture_sample(tex, u, v);
            if (ctx->fog_far > ctx->fog_near) {
                l3d_fixed fog;
                if (z <= ctx->fog_near) fog = 0;
                else if (z >= ctx->fog_far) fog = L3D_FIXED_ONE;
                else fog = l3d_fixed_div(l3d_fixed_sub(z, ctx->fog_near),
                                         l3d_fixed_sub(ctx->fog_far, ctx->fog_near));
                ccol = l3d_fog_blend(ccol, ctx->fog_color, fog);
            }
            ctx->frame.color[off] = ccol;
        }
    }
}

/* Short names for callers that prefer concise rasterizer APIs. */
#define l3d_framebuffer_clear(ctx, color) l3d_clear((ctx), (color))
#define l3d_draw_triangle(ctx, tex, a, b, c) l3d_draw_textured_triangle((ctx), (tex), (a), (b), (c))
#define l3d_rasterize_triangle(ctx, tex, a, b, c) l3d_draw_textured_triangle((ctx), (tex), (a), (b), (c))
#define l3d_vertex_clip(ctx, a, b, c, out) l3d_clip_triangle((ctx), (a), (b), (c), (out))

#endif
