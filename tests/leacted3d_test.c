#include <stdio.h>
#include <stdlib.h>
#include "../sdk/leacted3d.h"

static int fails;
#define CHECK(c) do { if (!(c)) { fprintf(stderr, "FAIL: %s (line %d)\n", #c, __LINE__); ++fails; } } while (0)

static void test_fixed(void) {
    l3d_fixed a = l3d_from_int(1) + 32768;
    l3d_fixed b = l3d_from_int(2);
    CHECK(l3d_fixed_mul(a, b) == l3d_from_int(3));
    CHECK(l3d_fixed_div(l3d_from_int(1), l3d_from_int(2)) == 32768);
    CHECK(l3d_fixed_div(l3d_from_int(3), l3d_from_int(2)) == 98304);
    CHECK(l3d_fixed_mul(32768, 32768) == 16384);
    CHECK(l3d_fixed_add(l3d_from_int(2), l3d_from_int(3)) == l3d_from_int(5));
}

static void test_clip(void) {
    l3d_context ctx;
    l3d_vertex out[L3D_CLIP_MAX];
    l3d_framebuffer frame;
    uint32_t color[4];
    l3d_fixed depth[4];
    l3d_frame_init(&frame, 2, 2, color, depth);
    l3d_context_init(&ctx, &frame, 65536, 65536, 16384);
    l3d_vertex a = l3d_make_vertex(-65536, 65536, 8192, 0, 0);
    l3d_vertex b = l3d_make_vertex(65536, 65536, 65536, 65536, 0);
    l3d_vertex c = l3d_make_vertex(0, -65536, 65536, 32768, 65536);
    int n = l3d_clip_triangle(&ctx, a, b, c, out);
    CHECK(n >= 3);
    {
        int i;
        for (i = 0; i < n; ++i) CHECK(out[i].z >= 16384);
    }
}

static void test_raster(void) {
    l3d_context ctx;
    l3d_framebuffer frame;
    uint32_t color[64];
    l3d_fixed depth[64];
    uint32_t tex[4] = { 0xff0000, 0x00ff00, 0x0000ff, 0xffff00 };
    l3d_texture texture = { tex, 2, 2 };
    int i;
    l3d_vertex a = l3d_make_vertex(-32768, -32768, 65536, 0, 0);
    l3d_vertex b = l3d_make_vertex(32768, -32768, 65536, 65536, 0);
    l3d_vertex c = l3d_make_vertex(0, 32768, 65536, 32768, 65536);
    l3d_frame_init(&frame, 8, 8, color, depth);
    l3d_context_init(&ctx, &frame, 65536, 65536, 16384);
    ctx.cx = 4 * 65536;
    ctx.cy = 4 * 65536;
    ctx.fog_near = 65536 * 100;
    ctx.fog_far = 65536 * 200;
    l3d_clear(&ctx, 0);
    l3d_draw_textured_triangle(&ctx, &texture, a, b, c);
    CHECK(frame.depth[4 * 8 + 4] > 0);
    CHECK((frame.color[4 * 8 + 4] & 0xffffff) != 0);
    for (i = 0; i < 64; ++i) if (frame.depth[i]) CHECK(frame.depth[i] > 0);
}

static void test_zbuffer(void) {
    l3d_context ctx;
    l3d_framebuffer frame;
    uint32_t color[16];
    l3d_fixed depth[16];
    uint32_t tex[1] = { 0x123456 };
    l3d_texture texture = { tex, 1, 1 };
    l3d_vertex a = l3d_make_vertex(-65536, -65536, 65536, 0, 0);
    l3d_vertex b = l3d_make_vertex(65536, -65536, 65536, 0, 0);
    l3d_vertex c = l3d_make_vertex(0, 65536, 65536, 0, 0);
    l3d_vertex d = l3d_make_vertex(-65536, -65536, 131072, 0, 0);
    l3d_vertex e = l3d_make_vertex(65536, -65536, 131072, 0, 0);
    l3d_vertex f = l3d_make_vertex(0, 65536, 131072, 0, 0);
    l3d_frame_init(&frame, 4, 4, color, depth);
    l3d_context_init(&ctx, &frame, 65536, 65536, 16384);
    ctx.cx = 2 * 65536; ctx.cy = 2 * 65536;
    l3d_clear(&ctx, 0);
    l3d_draw_textured_triangle(&ctx, &texture, a, b, c);
    CHECK(frame.depth[2 * 4 + 2] > 0);
    l3d_draw_textured_triangle(&ctx, &texture, d, e, f);
    CHECK(frame.color[2 * 4 + 2] == 0x123456);
}

int main(void) {
    test_fixed();
    test_clip();
    test_raster();
    test_zbuffer();
    if (fails) return 1;
    puts("leacted3d: ok");
    return 0;
}
