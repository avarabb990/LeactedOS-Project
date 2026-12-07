/*
 * blockworld.c - fixed-point block world using leacted3d.h.
 * Click to capture the mouse. W/A/S/D move, arrows turn, wheel zoom,
 * Escape or Ctrl+Alt releases the mouse.
 */
#include "../leact_util.h"
#include "../leacted3d.h"

#define WIN_W 512
#define WIN_H 320
#define MAPN 12
#define TURN 1440

static const char *MAP[MAPN] = {
    "111111111111",
    "100000000001",
    "101111110001",
    "100000010001",
    "101100010111",
    "101000000001",
    "101011110001",
    "100010000001",
    "101010111101",
    "101000000001",
    "100000111111",
    "111111111111",
};

static const struct leact_api *A;
static l3d_context Ctx;
static l3d_framebuffer Frame;
static uint32_t pixels[WIN_W * WIN_H];
static l3d_fixed depthbuf[WIN_W * WIN_H];
static uint32_t texture[16 * 16];
static int sin_table[TURN];
static l3d_fixed px = 65536 * 5 / 2, py = 65536, pz = 65536 * 5 / 2;
static int ang, pitch, captured;
static l3d_fixed focal = 350 * 65536;

static int sinq(int a) {
    a %= TURN;
    if (a < 0) a += TURN;
    return sin_table[a];
}
static int cosq(int a) { return sinq(a + TURN / 4); }

static void init_tables(void) {
    int i;
    for (i = 0; i < TURN; ++i) {
        int q = i < TURN / 2 ? i : i - TURN / 2;
        int num = 4 * q * (TURN / 2 - q);
        int den = (TURN / 2) * (TURN / 2) * 5 / 4 - q * (TURN / 2 - q);
        int s = num * 1024 / den;
        sin_table[i] = i < TURN / 2 ? s : -s;
    }
}

static l3d_fixed sq_sin(int a) { return sinq(a) * 64; }
static l3d_fixed sq_cos(int a) { return cosq(a) * 64; }

static int wall_at(l3d_fixed x, l3d_fixed z) {
    int cx = x / 65536, cz = z / 65536;
    if (cx < 0 || cz < 0 || cx >= MAPN || cz >= MAPN) return 1;
    return MAP[cz][cx] != '0';
}

static int blocked(l3d_fixed x, l3d_fixed z) {
    l3d_fixed r = 12000;
    return wall_at(x - r, z - r) || wall_at(x + r, z - r)
        || wall_at(x - r, z + r) || wall_at(x + r, z + r);
}

static void move(l3d_fixed dx, l3d_fixed dz) {
    if (!blocked(px + dx, pz)) px += dx;
    if (!blocked(px, pz + dz)) pz += dz;
}

static l3d_vertex camera_vertex(l3d_fixed wx, l3d_fixed wy, l3d_fixed wz,
                                l3d_fixed u, l3d_fixed v) {
    l3d_fixed dx = wx - px, dy = wy - py, dz = wz - pz;
    l3d_fixed c = sq_cos(ang), s = sq_sin(ang);
    l3d_fixed rx = l3d_fixed_add(l3d_fixed_mul(c, dx), l3d_fixed_mul(s, dz));
    l3d_fixed forward = l3d_fixed_sub(l3d_fixed_mul(c, dz),
                                      l3d_fixed_mul(s, dx));
    l3d_fixed cp = sq_cos(pitch), sp = sq_sin(pitch);
    l3d_fixed ry = l3d_fixed_sub(l3d_fixed_mul(cp, dy),
                                 l3d_fixed_mul(sp, forward));
    l3d_fixed rz = l3d_fixed_add(l3d_fixed_mul(sp, dy),
                                 l3d_fixed_mul(cp, forward));
    l3d_vertex out = { rx, ry, rz, u, v };
    return out;
}

static void draw_face(l3d_fixed x0, l3d_fixed y0, l3d_fixed z0,
                      l3d_fixed x1, l3d_fixed y1, l3d_fixed z1,
                      int face) {
    l3d_vertex a, b, c, d;
    l3d_texture tex = { texture, 16, 16 };
    l3d_fixed u0 = 0, u1 = 16 * 65536;
    l3d_fixed v0 = 0, v1 = 16 * 65536;
    if (face == 0) {
        a = camera_vertex(x0, y0, z0, u0, v0);
        b = camera_vertex(x1, y0, z0, u1, v0);
        c = camera_vertex(x1, y1, z0, u1, v1);
        d = camera_vertex(x0, y1, z0, u0, v1);
    } else if (face == 1) {
        a = camera_vertex(x1, y0, z1, u0, v0);
        b = camera_vertex(x0, y0, z1, u1, v0);
        c = camera_vertex(x0, y1, z1, u1, v1);
        d = camera_vertex(x1, y1, z1, u0, v1);
    } else if (face == 2) {
        a = camera_vertex(x0, y0, z0, u0, v0);
        b = camera_vertex(x0, y0, z1, u1, v0);
        c = camera_vertex(x0, y1, z1, u1, v1);
        d = camera_vertex(x0, y1, z0, u0, v1);
    } else if (face == 3) {
        a = camera_vertex(x1, y0, z1, u0, v0);
        b = camera_vertex(x1, y0, z0, u1, v0);
        c = camera_vertex(x1, y1, z0, u1, v1);
        d = camera_vertex(x1, y1, z1, u0, v1);
    } else if (face == 4) {
        a = camera_vertex(x0, y1, z0, u0, v0);
        b = camera_vertex(x1, y1, z0, u1, v0);
        c = camera_vertex(x1, y1, z1, u1, v1);
        d = camera_vertex(x0, y1, z1, u0, v1);
    } else {
        a = camera_vertex(x0, y0, z1, u0, v0);
        b = camera_vertex(x1, y0, z1, u1, v0);
        c = camera_vertex(x1, y0, z0, u1, v1);
        d = camera_vertex(x0, y0, z0, u0, v1);
    }
    l3d_draw_textured_triangle(&Ctx, &tex, a, b, c);
    l3d_draw_textured_triangle(&Ctx, &tex, a, c, d);
}

static void draw_block(int cx, int cz) {
    l3d_fixed x0 = cx * 65536, z0 = cz * 65536;
    l3d_fixed x1 = x0 + 65536, z1 = z0 + 65536;
    l3d_fixed y0 = 0, y1 = 65536;
    int f;
    for (f = 0; f < 6; ++f)
        draw_face(x0, y0, z0, x1, y1, z1, f);
}

static void draw_scene(void) {
    int mz, mx;
    l3d_texture tex = { texture, 16, 16 };
    l3d_fixed gz = 12 * 65536;
    l3d_fixed gx = 12 * 65536;

    l3d_clear(&Ctx, 0x78A0C8);
    /* A textured ground plane. */
    l3d_vertex g1 = camera_vertex(0, 0, 0, 0, 0);
    l3d_vertex g2 = camera_vertex(gx, 0, 0, 12 * 65536, 0);
    l3d_vertex g3 = camera_vertex(gx, 0, gz, 12 * 65536, 12 * 65536);
    l3d_vertex g4 = camera_vertex(0, 0, gz, 0, 12 * 65536);
    l3d_draw_textured_triangle(&Ctx, &tex, g1, g2, g3);
    l3d_draw_textured_triangle(&Ctx, &tex, g1, g3, g4);

    for (mz = 0; mz < MAPN; ++mz)
        for (mx = 0; mx < MAPN; ++mx)
            if (MAP[mz][mx] == '1') draw_block(mx, mz);

    A->text(6, 6, captured ? "BlockWorld  Mouse look ON" : "BlockWorld  Click to capture mouse",
            0xFFFFFF);
}

static void tick(void) {
    int dx, dy;
    int wheel;
    int fwd = 0, side = 0, turn = 0;
    A->mouse_rel(&dx, &dy);
    wheel = A->mouse_wheel();
    if (captured) {
        ang = (ang + dx + TURN * 8) % TURN;
        pitch += dy / 4;
        if (pitch > 240) pitch = 240;
        if (pitch < -240) pitch = -240;
        focal -= wheel * 8192;
        if (focal < 180 * 65536) focal = 180 * 65536;
        if (focal > 700 * 65536) focal = 700 * 65536;
        Ctx.focal_x = focal;
        Ctx.focal_y = focal;
    }
    if (A->key_held(0x11) || A->key_held(0x80 | 0x48)) fwd++;
    if (A->key_held(0x1F) || A->key_held(0x80 | 0x50)) fwd--;
    if (A->key_held(0x20)) side++;
    if (A->key_held(0x1E)) side--;
    if (A->key_held(0x80 | 0x4D)) turn++;
    if (A->key_held(0x80 | 0x4B)) turn--;
    ang = (ang + turn * 12 + TURN) % TURN;

    if (fwd || side) {
        l3d_fixed c = sq_cos(ang), s = sq_sin(ang);
        l3d_fixed sp = A->key_held(0x2A) ? 20000 : 12000;
        l3d_fixed mdx = l3d_fixed_add(l3d_fixed_mul(s, (l3d_fixed)fwd * 65536),
                                      l3d_fixed_mul(c, (l3d_fixed)side * 65536));
        l3d_fixed mdz = l3d_fixed_add(l3d_fixed_mul(c, (l3d_fixed)fwd * 65536),
                                      l3d_fixed_mul(s, (l3d_fixed)-side * 65536));
        mdx = l3d_fixed_mul(mdx, sp);
        mdz = l3d_fixed_mul(mdz, sp);
        move(mdx, mdz);
    }
}

LAPP_MAIN {
    int x, y;
    A = api;
    switch (ev->type) {
    case EV_INIT:
        init_tables();
        for (y = 0; y < 16; ++y) for (x = 0; x < 16; x++) {
            int brick = ((x / 4 + y / 4) & 1);
            texture[y * 16 + x] = brick ? 0xA86644 : 0xC88858;
            if ((x == 0 || y == 0) && brick) texture[y * 16 + x] = 0x6E4A36;
        }
        l3d_frame_init(&Frame, WIN_W, WIN_H, pixels, depthbuf);
        l3d_context_init(&Ctx, &Frame, focal, focal, 16384);
        Ctx.fog_near = 65536 * 3;
        Ctx.fog_far = 65536 * 12;
        Ctx.fog_color = 0x78A0C8;
        A->set_title("BlockWorld");
        break;
    case EV_TICK:
        tick();
        break;
    case EV_CLICK:
        A->mouse_capture(1);
        captured = 1;
        break;
    case EV_KEY:
        if (ev->key == LK_ESC) {
            A->mouse_capture(0);
            captured = 0;
        }
        break;
    case EV_DRAW:
        Ctx.focal_x = focal;
        Ctx.focal_y = focal;
        draw_scene();
        break;
    case EV_CLOSE:
        A->mouse_capture(0);
        break;
    }
    return 0;
}
