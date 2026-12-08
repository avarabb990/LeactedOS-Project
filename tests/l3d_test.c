/* Native tests for sdk/leacted3d.h (built with ASan/UBSan). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "../sdk/leacted3d.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define W 160
#define H 100
static uint32_t col[W * H], dep[W * H];
static struct l3d g;

/* a wall at depth z; clockwise as seen from the camera (looking along +z, y up) */
static void wall(int x0, int y0, int x1, int y1, int z, int u1, int v1) {
    l3d_vert a = { x0, y1, z, 0, 0 }, b = { x1, y1, z, u1, 0 }, c = { x1, y0, z, u1, v1 }, d = { x0, y0, z, 0, v1 };
    l3d_quad(&g, &a, &b, &c, &d);
}
static int count(uint32_t c) { int n = 0; for (int i = 0; i < W * H; i++) if (col[i] == c) n++; return n; }
static uint32_t rnd_s = 12345;
static uint32_t rnd(void) { rnd_s = rnd_s * 1664525u + 1013904223u; return rnd_s >> 8; }

int main(void) {
    l3d_init(&g, col, dep, W, H);

    /* sine table against a Taylor series */
    int maxerr = 0;
    for (int a = 0; a < 1440; a++) {
        double sum = sin(a * 3.14159265358979323846 / 720.0);
        int e = l3d_sinq(a) - (int)(sum * 4096 + (sum >= 0 ? 0.5 : -0.5));
        if (e < 0) e = -e;
        if (e > maxerr) maxerr = e;
    }
    CHECK(maxerr <= 1, "sine table error %d", maxerr);
    CHECK(l3d_sinq(0) == 0 && l3d_sinq(360) == 4096 && l3d_sinq(720) == 0 && l3d_sinq(1080) == -4096, "sine key points");
    CHECK(l3d_sinq(-360) == -4096 && l3d_sinq(1440 * 5 + 360) == 4096, "sine wraps");

    /* division helper */
    CHECK(l3d_div(100, 7) == 14 && l3d_div(-100, 7) == -14 && l3d_div(100, -7) == -14 && l3d_div(-100, -7) == 14, "div signs");
    CHECK(l3d_div((int64_t)1 << 40, 1 << 10) == (1 << 30), "div big");
    CHECK(l3d_div(5, 0) == 0xFFFFFFFFLL && l3d_div(-5, 0) == -0xFFFFFFFFLL, "div by zero clamps");
    CHECK(l3d_div((int64_t)1 << 62, 3) == 0xFFFFFFFFLL, "div overflow clamps");

    /* a flat red wall straight ahead: 2x2 blocks at 2 blocks, 90 degrees => F = 80 px => 80x80 px */
    l3d_clear(&g, 0x000000);
    l3d_camera(&g, 0, 0, 0, 0, 0, 90);
    CHECK(g.F >= 78 && g.F <= 82, "focal length %d", g.F);
    l3d_flags(&g, L3D_CULL);
    l3d_tint(&g, 255, 0, 0);
    wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
    int red = count(0xFFFF0000u);
    CHECK(red >= 6200 && red <= 6600, "red wall pixels %d (expect about 6400)", red);
    CHECK(col[(H / 2) * W + W / 2] == 0xFFFF0000u, "centre is red");
    CHECK(col[0] == 0xFF000000u && col[W - 1] == 0xFF000000u, "corners untouched");
    CHECK(dep[(H / 2) * W + W / 2] == (uint32_t)((1 << 30) / 2048), "depth at centre %u", dep[(H / 2) * W + W / 2]);
    CHECK(g.tris == 2, "two triangles drawn (%u)", g.tris);

    /* no pixel is drawn twice across the shared diagonal (top-left rule): pixel count equals the covered area */
    CHECK(g.pixels == (uint32_t)red, "pixels %u vs red %d (no double hits, no holes)", g.pixels, red);

    /* the back side is culled; with culling off it is drawn */
    l3d_clear(&g, 0);
    {
        l3d_vert a = { -1024, 1024, 2048, 0, 0 }, b = { 1024, 1024, 2048, 0, 0 }, c = { 1024, -1024, 2048, 0, 0 }, d = { -1024, -1024, 2048, 0, 0 };
        l3d_quad(&g, &d, &c, &b, &a);
        CHECK(count(0xFFFF0000u) == 0, "back face culled");
        l3d_flags(&g, 0);
        l3d_quad(&g, &d, &c, &b, &a);
        CHECK(count(0xFFFF0000u) > 6000, "back face drawn without CULL");
    }

    /* depth test: far green wall drawn after the near red one must not overwrite, and the reverse order gives the same picture */
    l3d_flags(&g, L3D_CULL);
    l3d_clear(&g, 0);
    l3d_tint(&g, 255, 0, 0);   wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
    l3d_tint(&g, 0, 255, 0);   wall(-4096, -4096, 4096, 4096, 4096, 0, 0);
    static uint32_t pic1[W * H];
    memcpy(pic1, col, sizeof col);
    l3d_clear(&g, 0);
    l3d_tint(&g, 0, 255, 0);   wall(-4096, -4096, 4096, 4096, 4096, 0, 0);
    l3d_tint(&g, 255, 0, 0);   wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
    CHECK(memcmp(pic1, col, sizeof col) == 0, "draw order does not matter with the depth buffer");
    CHECK(count(0xFF00FF00u) > 3000 && count(0xFFFF0000u) > 6000, "both walls visible");

    /* NOZ: painter's order wins */
    l3d_clear(&g, 0);
    l3d_flags(&g, L3D_CULL | L3D_NOZ);
    l3d_tint(&g, 255, 0, 0);   wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
    l3d_tint(&g, 0, 255, 0);   wall(-4096, -4096, 4096, 4096, 4096, 0, 0);
    CHECK(col[(H / 2) * W + W / 2] == 0xFF00FF00u, "NOZ: later draw wins");

    /* texture: 2x2 checker, one texel is 1/256 * 256 = 1 unit; mapping a 2-block wall to u 0..2 texels gives left/right halves */
    {
        static const uint32_t tx[4] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u };
        l3d_clear(&g, 0);
        l3d_flags(&g, L3D_CULL | L3D_TEX);
        l3d_tint(&g, 256, 256, 256);
        l3d_texture(&g, tx, 2, 2);
        wall(-1024, -1024, 1024, 1024, 2048, 2 * 256, 2 * 256);
        CHECK(col[(H / 2 - 20) * W + W / 2 - 20] == tx[0], "texel 0 top-left (%08x)", col[(H / 2 - 20) * W + W / 2 - 20]);
        CHECK(col[(H / 2 - 20) * W + W / 2 + 20] == tx[1], "texel 1 top-right (%08x)", col[(H / 2 - 20) * W + W / 2 + 20]);
        CHECK(col[(H / 2 + 20) * W + W / 2 - 20] == tx[2], "texel 2 bottom-left (%08x)", col[(H / 2 + 20) * W + W / 2 - 20]);
        CHECK(col[(H / 2 + 20) * W + W / 2 + 20] == tx[3], "texel 3 bottom-right (%08x)", col[(H / 2 + 20) * W + W / 2 + 20]);
        /* tint darkens */
        l3d_clear(&g, 0);
        l3d_tint(&g, 128, 128, 128);
        wall(-1024, -1024, 1024, 1024, 2048, 2 * 256, 2 * 256);
        CHECK(col[(H / 2 - 20) * W + W / 2 - 20] == 0xFF7F0000u, "tint halves the colour (%08x)", col[(H / 2 - 20) * W + W / 2 - 20]);
        /* alpha test */
        static const uint32_t ta[2] = { 0x00FF0000u, 0xFF00FF00u };
        l3d_clear(&g, 0x112233);
        l3d_flags(&g, L3D_CULL | L3D_TEX | L3D_ALPHA);
        l3d_tint(&g, 256, 256, 256);
        l3d_texture(&g, ta, 2, 1);
        wall(-1024, -1024, 1024, 1024, 2048, 2 * 256, 256);
        CHECK(col[(H / 2) * W + W / 2 - 20] == 0xFF112233u, "alpha 0 texel is skipped");
        CHECK(col[(H / 2) * W + W / 2 + 20] == 0xFF00FF00u, "opaque texel drawn");
    }

    /* perspective correctness: a floor receding into the distance keeps the texture stripes straight (compare with exact maths) */
    {
        static uint32_t stripe[16];
        for (int i = 0; i < 16; i++) stripe[i] = (i & 1) ? 0xFFFFFFFFu : 0xFF000000u;
        l3d_clear(&g, 0x404040);
        l3d_camera(&g, 0, 1024, 0, 0, 0, 90);
        l3d_flags(&g, L3D_CULL | L3D_TEX);
        l3d_texture(&g, stripe, 16, 1);
        l3d_vert a = { -1024, 0, 1024, 0, 0 }, b = { 1024, 0, 1024, 0, 0 }, c = { 1024, 0, 17408, 0, 0 }, d = { -1024, 0, 17408, 0, 0 };
        /* floor from z = 1 block to 17 blocks; u runs with z (16 texels over 16 blocks) */
        a.u = 1 * 256; b.u = 1 * 256; c.u = 17 * 256; d.u = 17 * 256;
        l3d_quad(&g, &d, &c, &b, &a);                   /* seen from above looking forward: far-left, far-right, near-right, near-left is clockwise */
        int bad = 0, seen = 0;
        for (int y = 0; y < H; y++) {
            int dy = 8 + y * 16 - g.cy16;                /* 1/16 px below the horizon */
            if (dy <= 32) continue;
            int64_t z = (int64_t)1024 * g.F * 16 / dy;   /* camera is 1 block above the floor */
            int expect = (int)((z >> 10) % 16);
            if (z < 1024 || z > 17 * 1024 - 64) continue;
            expect = (int)(z * 1 / 1024);                /* texel index along u (1 texel per block) */
            uint32_t t = col[y * W + W / 2];
            if (t == 0xFF404040u) continue;
            seen++;
            int want = (expect & 1) ? 0xFFFFFFFF : 0xFF000000;
            /* tolerate the boundary rows */
            int64_t zf = z - (int64_t)expect * 1024;
            if (zf < 80 || zf > 1024 - 80) continue;
            if ((int)t != want) bad++;
        }
        CHECK(seen > 30, "floor rows seen %d", seen);
        CHECK(bad == 0, "perspective-correct floor stripes: %d wrong rows", bad);
    }

    /* fog: far pixel ends up the fog colour, near one stays clean */
    {
        l3d_clear(&g, 0);
        l3d_camera(&g, 0, 0, 0, 0, 0, 90);
        l3d_fog(&g, 0x0000FFu, 4, 8);
        l3d_flags(&g, L3D_CULL | L3D_FOG);
        l3d_tint(&g, 255, 0, 0);
        wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
        CHECK(col[(H / 2) * W + W / 2] == 0xFFFF0000u, "near is not fogged (%08x)", col[(H / 2) * W + W / 2]);
        l3d_clear(&g, 0);
        wall(-8192, -8192, 8192, 8192, 12 * 1024, 0, 0);
        CHECK(col[(H / 2) * W + W / 2] == 0xFF0000FFu, "far is fully fogged (%08x)", col[(H / 2) * W + W / 2]);
        l3d_clear(&g, 0);
        wall(-8192, -8192, 8192, 8192, 6 * 1024, 0, 0);
        uint32_t m = col[(H / 2) * W + W / 2];
        CHECK(((m >> 16) & 255) > 90 && ((m >> 16) & 255) < 165 && (m & 255) > 90 && (m & 255) < 165, "middle fog is a mix (%08x)", m);
    }

    /* clipping: geometry crossing and behind the camera draws sanely, nothing outside the buffer */
    {
        l3d_flags(&g, L3D_NOZ);
        l3d_clear(&g, 0);
        l3d_tint(&g, 255, 255, 255);
        l3d_vert a = { -100000, -1024, -100000, 0, 0 }, b = { 100000, -1024, -100000, 0, 0 }, c = { 100000, -1024, 100000, 0, 0 }, d = { -100000, -1024, 100000, 0, 0 };
        l3d_quad(&g, &d, &c, &b, &a);                    /* a huge floor under the camera, half of it behind */
        CHECK(col[(H - 1) * W + W / 2] == 0xFFFFFFFFu, "huge floor reaches the bottom row");
        CHECK(col[0] == 0xFF000000u, "sky stays empty");
        l3d_clear(&g, 0);
        l3d_vert e = { 0, 0, -5000, 0, 0 }, f = { 1000, 0, -5000, 0, 0 }, k = { 0, 1000, -5000, 0, 0 };
        l3d_tri(&g, &e, &f, &k);
        l3d_tri(&g, &e, &k, &f);
        CHECK(g.pixels == 0, "triangles behind the camera draw nothing");
    }

    /* camera turns: yaw 360 (90 degrees right) sees what was on the +x side */
    {
        l3d_flags(&g, L3D_CULL);
        l3d_clear(&g, 0);
        l3d_camera(&g, 0, 0, 0, 360, 0, 90);
        l3d_tint(&g, 255, 0, 0);
        /* wall at x = 2 blocks, clockwise as seen from the origin looking towards +x (y up): z from +1 to -1 runs left to right */
        l3d_vert a = { 2048, 1024, 1024, 0, 0 }, b = { 2048, 1024, -1024, 0, 0 }, c = { 2048, -1024, -1024, 0, 0 }, d = { 2048, -1024, 1024, 0, 0 };
        l3d_quad(&g, &a, &b, &c, &d);
        CHECK(col[(H / 2) * W + W / 2] == 0xFFFF0000u, "yaw 90 degrees looks along +x");
        l3d_clear(&g, 0);
        l3d_camera(&g, 0, 0, 0, 0, 0, 90);
        l3d_quad(&g, &a, &b, &c, &d);
        CHECK(count(0xFFFF0000u) == 0, "same wall is not in front at yaw 0");
        /* pitch up moves a wall straight ahead down on the screen */
        l3d_clear(&g, 0);
        l3d_camera(&g, 0, 0, 0, 0, 90, 90);
        wall(-1024, -1024, 1024, 1024, 2048, 0, 0);
        CHECK(col[(H / 2 + 20) * W + W / 2] == 0xFFFF0000u && col[(H / 4) * W + W / 2] == 0xFF000000u, "pitch up pushes the wall down");
    }

    /* fuzz: random triangles with wild coordinates, flags, cameras and textures must never touch memory outside the buffers */
    {
        static uint32_t tex[64 * 64];
        for (int i = 0; i < 64 * 64; i++) tex[i] = rnd() | ((rnd() & 1) ? 0xFF000000u : 0);
        for (int it = 0; it < 30000; it++) {
            int big = (it & 3) == 0;
            int span = big ? 0x7fffffff : (1 << 14);
            l3d_camera(&g, (int)(rnd() % 4096) - 2048, (int)(rnd() % 4096) - 2048, (int)(rnd() % 4096) - 2048, (int)(rnd() % 4000) - 1000, (int)(rnd() % 1200) - 600, (int)(rnd() % 300));
            l3d_flags(&g, (int)(rnd() & 31));
            l3d_tint(&g, (int)(rnd() % 400), (int)(rnd() % 400), (int)(rnd() % 400));
            l3d_texture(&g, tex, 1 + (int)(rnd() % 64), 1 + (int)(rnd() % 64));
            l3d_vert v[3];
            for (int i = 0; i < 3; i++) {
                int sp = (int)((rnd() | (rnd() << 12)) % (unsigned)span);
                v[i].x = (int)(rnd() % (unsigned)(sp + 1)) - sp / 2; v[i].y = (int)(rnd() % (unsigned)(sp + 1)) - sp / 2; v[i].z = (int)(rnd() % (unsigned)(sp + 1)) - sp / 2;
                v[i].u = (int)(rnd() << 8) ; v[i].v = (int)(rnd() << 8);
            }
            l3d_tri(&g, &v[0], &v[1], &v[2]);
        }
        CHECK(1, "fuzz survived");
    }

    /* odd buffer sizes */
    {
        static uint32_t c2[1], d2[1];
        struct l3d s;
        l3d_init(&s, c2, d2, 1, 1);
        l3d_camera(&s, 0, 0, 0, 0, 0, 90);
        s.flags = L3D_NOZ; s.tr = 255; s.tg = 255; s.tb = 255;
        l3d_vert a = { -1024, 1024, 2048, 0, 0 }, b = { 1024, 1024, 2048, 0, 0 }, c = { 1024, -1024, 2048, 0, 0 };
        l3d_tri(&s, &a, &b, &c);
        l3d_init(&s, c2, d2, 0, -5);
        l3d_tri(&s, &a, &b, &c);
        CHECK(1, "1x1 and zero-size buffers are fine");
    }

    printf("l3d: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
