/* l3dblocks.c - "Leacted3D Blocks": a small block world drawn by the Leacted3D software renderer (sdk/leacted3d.h).
 *   Click the window to capture the mouse and look around.  W A S D walk (Shift runs), Space jumps, F toggles flying
 *   (Space up / Ctrl down while flying), left button breaks a block, right button places the selected one,
 *   mouse wheel or 1-7 picks the block, Esc or Ctrl+Alt gives the mouse back.
 * A big app (API 3): the colour and depth buffers are 256x160 and are scaled up 2x onto the window. */
#include "../leact_util.h"
#include "../leacted3d.h"

#define WIN_W 512
#define WIN_H 320
#define RW 256
#define RH 160
#define WX 48
#define WY 24
#define WZ 48
#define BL 1024                                         /* one block in world units */
#define VIEW 13                                         /* draw distance in blocks */

enum { AIR, GRASS, DIRT, STONE, SAND, WOOD, LEAVES, PLANKS, NBLOCK };
static const char *const bname[NBLOCK] = { "Air", "Grass", "Dirt", "Stone", "Sand", "Wood", "Leaves", "Planks" };

static const struct leact_api *A;
static struct l3d g;
static uint32_t colb[RW * RH], depb[RW * RH];
static uint8_t world[WX][WY][WZ];
static uint32_t tex[NBLOCK][3][256];                    /* [block][top, side, bottom][16x16] */
static uint32_t rs = 1;

static int px = 24 * BL, py = 20 * BL, pz = 24 * BL;    /* feet position */
static int vy = 0;
static int yaw = 0, pitch = -80, onground, fly, cap, sel = GRASS;
static int cool, tgt_hit, tgx, tgy, tgz, plx, ply, plz;
static uint32_t last_draw, fps10;

static uint32_t rnd(void) { rs = rs * 1664525u + 1013904223u; return rs >> 8; }
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static uint32_t hash2(int x, int z) { uint32_t h = (uint32_t)x * 374761393u + (uint32_t)z * 668265263u; h = (h ^ (h >> 13)) * 1274126177u; return h ^ (h >> 16); }

/* ---------------------------------------------------------------- world */
static int in_world(int x, int y, int z) { return x >= 0 && y >= 0 && z >= 0 && x < WX && y < WY && z < WZ; }

static int solid_at(int x, int y, int z) {              /* the outside world is a wall on the four sides */
    if (y >= WY) return 0;
    if (y < 0 || x < 0 || z < 0 || x >= WX || z >= WZ) return 1;
    return world[x][y][z] != AIR;
}

static int noise(int x, int z, int cell) {              /* smooth value noise 0..255 */
    int cx = x / cell, cz = z / cell, fx = x % cell, fz = z % cell;
    int a = hash2(cx, cz) & 255, b = hash2(cx + 1, cz) & 255, c = hash2(cx, cz + 1) & 255, d = hash2(cx + 1, cz + 1) & 255;
    int sx = fx * fx * (3 * cell - 2 * fx) / (cell * cell), sz = fz * fz * (3 * cell - 2 * fz) / (cell * cell);   /* smoothstep * cell */
    int top = a * cell + (b - a) * sx, bot = c * cell + (d - c) * sx;
    return (top * cell + (bot - top) * sz) / (cell * cell);
}

static void make_world(void) {
    for (int x = 0; x < WX; x++) for (int z = 0; z < WZ; z++) {
        int n = (noise(x, z, 16) * 3 + noise(x, z, 6)) / 4;              /* 0..255 */
        int h = 5 + n * 8 / 255;
        int beach = h <= 7;
        for (int y = 0; y <= h && y < WY; y++)
            world[x][y][z] = y == h ? (beach ? SAND : GRASS) : y >= h - 2 ? (beach ? SAND : DIRT) : STONE;
    }
    for (int i = 0; i < 40; i++) {                                       /* trees */
        int x = 3 + rnd() % (WX - 6), z = 3 + rnd() % (WZ - 6), y = WY - 1;
        while (y > 0 && world[x][y][z] == AIR) y--;
        if (world[x][y][z] != GRASS || y > WY - 9) continue;
        int h = 4 + rnd() % 2;
        for (int k = 1; k <= h; k++) world[x][y + k][z] = WOOD;
        for (int dx = -2; dx <= 2; dx++) for (int dz = -2; dz <= 2; dz++) for (int dy = h - 1; dy <= h + 1; dy++) {
            if (dx * dx + dz * dz + (dy - h) * (dy - h) * 2 > 7) continue;
            if (world[x + dx][y + dy][z + dz] == AIR) world[x + dx][y + dy][z + dz] = LEAVES;
        }
    }
    for (int x = 20; x < 28; x++) for (int z = 20; z < 28; z++) {        /* a little plaza with a wall so there is something to build on */
        int y = WY - 1; while (y > 0 && world[x][y][z] == AIR) y--;
        if (x == 20 || x == 27 || z == 20 || z == 27) for (int k = 1; k <= 2; k++) if (y + k < WY) world[x][y + k][z] = PLANKS;
    }
}

static uint32_t mixc(int r, int gr, int b, int n) {      /* base colour with +-n of noise */
    int d = (int)(rnd() % (2 * n + 1)) - n;
    return 0xFF000000u | (uint32_t)(clampi(r + d, 0, 255) << 16) | (uint32_t)(clampi(gr + d, 0, 255) << 8) | (uint32_t)clampi(b + d, 0, 255);
}
static void make_textures(void) {
    for (int t = 0; t < 3; t++) for (int i = 0; i < 256; i++) {
        int x = i & 15, y = i >> 4;
        tex[GRASS][t][i] = t == 0 ? mixc(70, 150, 50, 14) : t == 2 ? mixc(110, 78, 50, 12) : (y < 3 + (int)(hash2(x, 7) % 2) ? mixc(70, 150, 50, 14) : mixc(110, 78, 50, 12));
        tex[DIRT][t][i] = mixc(110, 78, 50, 12);
        tex[STONE][t][i] = ((x * 7 + y * 13) % 11 == 0) ? mixc(100, 100, 104, 6) : mixc(128, 128, 132, 10);
        tex[SAND][t][i] = mixc(218, 205, 150, 8);
        int ring = (x - 8) * (x - 8) + (y - 8) * (y - 8);
        tex[WOOD][t][i] = t == 1 ? ((x % 4 == 0) ? mixc(70, 50, 28, 5) : mixc(104, 80, 46, 8)) : (((ring / 6) & 1) ? mixc(170, 140, 90, 6) : mixc(140, 112, 70, 6));
        tex[LEAVES][t][i] = (rnd() % 5 == 0) ? 0x00000000u : mixc(40, 120, 40, 22);        /* holes: alpha tested */
        tex[PLANKS][t][i] = (y % 4 == 3) ? mixc(120, 90, 50, 4) : mixc(180, 140, 85, 8);
    }
}

/* ------------------------------------------------------------- physics */
static int box_free(int x, int y, int z) {               /* is the player box at feet (x,y,z) free of blocks? */
    int x0 = (x - 300) >> 10, x1 = (x + 300) >> 10, z0 = (z - 300) >> 10, z1 = (z + 300) >> 10;
    int y0 = y >> 10, y1 = (y + 1800) >> 10;
    for (int bx = x0; bx <= x1; bx++) for (int by = y0; by <= y1; by++) for (int bz = z0; bz <= z1; bz++)
        if (solid_at(bx, by, bz)) return 0;
    return 1;
}
static void step_axis(int *p, int d, int axis) {
    if (!d) return;
    int n = d > 0 ? d : -d, s = d > 0 ? 1 : -1;
    while (n > 0) {                                      /* move in small steps so fast falls never skip a block */
        int k = n > 64 ? 64 : n;
        int nx = px + (axis == 0 ? s * k : 0), ny = py + (axis == 1 ? s * k : 0), nz = pz + (axis == 2 ? s * k : 0);
        if (!box_free(nx, ny, nz)) { if (axis == 1) { if (s < 0) onground = 1; vy = 0; } return; }
        *p += s * k; n -= k;
    }
}

static void raycast(void) {                              /* which block is under the crosshair? */
    int fx = g.ys * g.pc >> 12, fy = g.ps, fz = g.yc * g.pc >> 12;                 /* view direction, Q12 */
    int x = px, y = py + 1620, z = pz, lx = -1, ly = -1, lz = -1;
    tgt_hit = 0;
    for (int i = 0; i < 6 * 16; i++) {
        x += fx * 64 >> 12; y += fy * 64 >> 12; z += fz * 64 >> 12;
        int bx = x >> 10, by = y >> 10, bz = z >> 10;
        if (!in_world(bx, by, bz)) { if (x < 0 || z < 0 || x >= WX * BL || z >= WZ * BL || y < 0) break; lx = bx; ly = by; lz = bz; continue; }
        if (world[bx][by][bz] != AIR) { tgt_hit = 1; tgx = bx; tgy = by; tgz = bz; plx = lx; ply = ly; plz = lz; return; }
        lx = bx; ly = by; lz = bz;
    }
}

static void tick(void) {
    int dx, dy;
    A->mouse_rel(&dx, &dy);
    int wheel = A->mouse_wheel(), btn = A->mouse_buttons();
    if (cap) {
        yaw = (yaw + dx % 1440 + 1440 * 4) % 1440;
        pitch = clampi(pitch - dy, -340, 340);
        if (wheel) sel = (sel - 1 + (wheel > 0 ? -1 : 1) + (NBLOCK - 1) * 4) % (NBLOCK - 1) + 1;
    }
    raycast();
    if (cool > 0) cool--;
    if (cap && cool == 0 && tgt_hit && (btn & 1)) { world[tgx][tgy][tgz] = AIR; cool = 6; }
    else if (cap && cool == 0 && tgt_hit && (btn & 2) && in_world(plx, ply, plz) && !world[plx][ply][plz]) {
        world[plx][ply][plz] = (uint8_t)sel;
        if (!box_free(px, py, pz)) world[plx][ply][plz] = AIR;           /* never build inside yourself */
        cool = 6;
    }
    int fwd = 0, side = 0;
    if (A->key_held(0x11) || A->key_held(0x80 | 0x48)) fwd++;
    if (A->key_held(0x1F) || A->key_held(0x80 | 0x50)) fwd--;
    if (A->key_held(0x20)) side++;
    if (A->key_held(0x1E)) side--;
    if (A->key_held(0x80 | 0x4D)) yaw = (yaw + 14) % 1440;
    if (A->key_held(0x80 | 0x4B)) yaw = (yaw + 1440 - 14) % 1440;
    int sp = A->key_held(0x2A) ? 190 : 125;
    int sy = l3d_sinq(yaw), cy = l3d_cosq(yaw);
    int wx = (sy * fwd + cy * side) * sp >> 12, wz = (cy * fwd - sy * side) * sp >> 12;
    int jump = A->key_held(0x39);
    if (fly) {
        vy = jump ? sp : A->key_held(0x1D) ? -sp : 0;
    } else {
        vy -= 30; if (vy < -700) vy = -700;
        if (onground && jump) vy = 275;
    }
    onground = 0;
    step_axis(&px, wx, 0); step_axis(&pz, wz, 2); step_axis(&py, vy, 1);
    if (py < -4 * BL) { px = 24 * BL; py = 22 * BL; pz = 24 * BL; vy = 0; }       /* fell out of the world: back to the start */
    px = clampi(px, 0, WX * BL); pz = clampi(pz, 0, WZ * BL);
}

/* ------------------------------------------------------------ drawing */
static void face(int f, int bx, int by, int bz, int blk, int hl) {
    int x0 = bx * BL, x1 = x0 + BL, y0 = by * BL, y1 = y0 + BL, z0 = bz * BL, z1 = z0 + BL;
    int T = 16 * 256;                                    /* the whole texture */
    l3d_vert v[4]; int shade, kind;
    switch (f) {
    case 0: v[0] = (l3d_vert){ x0, y1, z0, 0, 0 }; v[1] = (l3d_vert){ x1, y1, z0, T, 0 }; v[2] = (l3d_vert){ x1, y0, z0, T, T }; v[3] = (l3d_vert){ x0, y0, z0, 0, T }; shade = 215; kind = 1; break;   /* -z */
    case 1: v[0] = (l3d_vert){ x1, y1, z1, 0, 0 }; v[1] = (l3d_vert){ x0, y1, z1, T, 0 }; v[2] = (l3d_vert){ x0, y0, z1, T, T }; v[3] = (l3d_vert){ x1, y0, z1, 0, T }; shade = 215; kind = 1; break;   /* +z */
    case 2: v[0] = (l3d_vert){ x1, y1, z0, 0, 0 }; v[1] = (l3d_vert){ x1, y1, z1, T, 0 }; v[2] = (l3d_vert){ x1, y0, z1, T, T }; v[3] = (l3d_vert){ x1, y0, z0, 0, T }; shade = 175; kind = 1; break;   /* +x */
    case 3: v[0] = (l3d_vert){ x0, y1, z1, 0, 0 }; v[1] = (l3d_vert){ x0, y1, z0, T, 0 }; v[2] = (l3d_vert){ x0, y0, z0, T, T }; v[3] = (l3d_vert){ x0, y0, z1, 0, T }; shade = 175; kind = 1; break;   /* -x */
    case 4: v[0] = (l3d_vert){ x0, y1, z1, 0, 0 }; v[1] = (l3d_vert){ x1, y1, z1, T, 0 }; v[2] = (l3d_vert){ x1, y1, z0, T, T }; v[3] = (l3d_vert){ x0, y1, z0, 0, T }; shade = 256; kind = 0; break;   /* top */
    default: v[0] = (l3d_vert){ x0, y0, z0, 0, 0 }; v[1] = (l3d_vert){ x1, y0, z0, T, 0 }; v[2] = (l3d_vert){ x1, y0, z1, T, T }; v[3] = (l3d_vert){ x0, y0, z1, 0, T }; shade = 120; kind = 2; break;  /* bottom */
    }
    if (hl) shade = shade * 4 / 3 + 20;
    l3d_texture(&g, tex[blk][kind], 16, 16);
    l3d_tint(&g, shade, shade, shade);
    l3d_flags(&g, L3D_TEX | L3D_FOG | L3D_CULL | (blk == LEAVES ? L3D_ALPHA : 0));
    l3d_quad(&g, &v[0], &v[1], &v[2], &v[3]);
}

static void render(void) {
    l3d_clear(&g, 0x8FC8F0);
    l3d_camera(&g, px, py + 1620, pz, yaw, pitch, 80);
    int cx = px >> 10, cz = pz >> 10;
    int fx = g.ys * g.pc >> 12, fy = g.ps, fz = g.yc * g.pc >> 12;                 /* view direction, Q12 */
    int ex = px, ey = py + 1620, ez = pz;
    for (int x = cx - VIEW; x <= cx + VIEW; x++) for (int z = cz - VIEW; z <= cz + VIEW; z++) {
        if (x < 0 || z < 0 || x >= WX || z >= WZ) continue;
        int ddx = x * BL + 512 - ex, ddz = z * BL + 512 - ez;
        if ((int64_t)ddx * ddx + (int64_t)ddz * ddz > (int64_t)VIEW * BL * VIEW * BL) continue;
        for (int y = 0; y < WY; y++) {
            int b = world[x][y][z];
            if (!b) continue;
            int ddy = y * BL + 512 - ey;
            if ((((int64_t)ddx * fx + (int64_t)ddy * fy + (int64_t)ddz * fz) >> 12) < -1100) continue;   /* more than a block behind us */
            int hl = tgt_hit && x == tgx && y == tgy && z == tgz;
            if (!solid_at(x, y, z - 1) && ez < z * BL) face(0, x, y, z, b, hl);
            if (!solid_at(x, y, z + 1) && ez > (z + 1) * BL) face(1, x, y, z, b, hl);
            if (!solid_at(x + 1, y, z) && ex > (x + 1) * BL) face(2, x, y, z, b, hl);
            if (!solid_at(x - 1, y, z) && ex < x * BL) face(3, x, y, z, b, hl);
            if (!solid_at(x, y + 1, z) && ey > (y + 1) * BL) face(4, x, y, z, b, hl);
            if (!solid_at(x, y - 1, z) && ey < y * BL) face(5, x, y, z, b, hl);
        }
    }
}

static void hud(void) {
    char t[96];
    lu_fmt(t, sizeof t, "Leacted3D  %d.%d fps  %u tris  %u px", fps10 / 10, fps10 % 10, g.tris, g.pixels);
    A->text(6, 6, t, 0xFFFFFF);
    lu_fmt(t, sizeof t, "x %d  y %d  z %d%s", px >> 10, py >> 10, pz >> 10, fly ? "  (flying)" : "");
    A->text(6, 20, t, 0xE0E0E0);
    A->text(6, WIN_H - 14, cap ? "WASD move, Space jump, F fly, L/R button break/place, Esc releases" : "Click the window to capture the mouse", cap ? 0xA0FFA0 : 0xFFFF80);
    A->rect(WIN_W / 2 - 7, WIN_H / 2, 15, 1, 0xFFFFFF); A->rect(WIN_W / 2, WIN_H / 2 - 7, 1, 15, 0xFFFFFF);
    for (int i = 1; i < NBLOCK; i++) {                                    /* hotbar */
        int x = WIN_W / 2 - (NBLOCK - 1) * 15 + (i - 1) * 30, y = WIN_H - 44;
        A->rect(x - 2, y - 2, 28, 28, i == sel ? 0xFFFFFF : 0x202020);
        uint32_t c = tex[i][0][8 * 16 + 8] ? tex[i][0][8 * 16 + 8] : 0x286828;
        A->rect(x, y, 24, 24, c & 0xFFFFFF);
    }
    A->text(WIN_W / 2 - 24, WIN_H - 62, bname[sel], 0xFFFFFF);
}

LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT:
        A->set_title("Leacted3D Blocks");
        l3d_init(&g, colb, depb, RW, RH);
        l3d_fog(&g, 0x8FC8F0, VIEW - 5, VIEW);
        make_textures(); make_world();
        { int y = WY - 1; while (y > 0 && world[24][y][24] == AIR) y--; py = (y + 1) * BL; }
        break;
    case EV_TICK: tick(); break;
    case EV_CLICK: A->mouse_capture(1); cap = 1; { int a, b; A->mouse_rel(&a, &b); } break;
    case EV_KEY:
        if (ev->key == LK_ESC) { A->mouse_capture(0); cap = 0; }
        else if (ev->key == 'f' || ev->key == 'F') fly = !fly;
        else if (ev->key >= '1' && ev->key <= '7') sel = ev->key - '0';
        break;
    case EV_CLOSE: A->mouse_capture(0); break;
    case EV_DRAW: {
        uint32_t t0 = A->ticks();
        render();
        A->blit_scaled(0, 0, WIN_W, WIN_H, colb, RW, RH);
        uint32_t dt = t0 - last_draw; last_draw = t0;
        if (dt > 0 && dt < 500) fps10 = (fps10 * 7 + 1000 / dt) / 8;
        hud();
        break;
    }
    }
    return 0;
}
