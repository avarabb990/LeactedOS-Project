#include <sys/mman.h>
/* Host-side test harness: runs the OS logic on a PC, renders frames to PPM. */
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#define HOST 1
#include "kernel.c"
#include "tests/fakenet.h"
static int host_nic_send(const u8 *f, int n) { return fake_send(f, n); }
static int host_nic_recv(u8 *b, int max) { return fake_recv(b, max); }
static void net_steps(int n) { for (int i = 0; i < n; i++) { net_poll(); srv_tick(); tjob_tick(); br_check(); ticks += 1; } }
static int net_idle(int max) { for (int i = 0; i < max; i++) { net_steps(1); if (!tjob && !br_wait && !http_active()) return i; } return -1; }

static u8 *loadimg(const char *fn, u32 *secs) {
    FILE *f = fopen(fn, "rb"); assert(f);
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc(n); assert(fread(b, 1, n, f) == (size_t)n); fclose(f);
    *secs = n / 512; return b;
}
static u8 *readfile(const char *fn, long *len) {
    FILE *f = fopen(fn, "rb"); assert(f);
    fseek(f, 0, SEEK_END); *len = ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc(*len + 1); assert(fread(b, 1, *len, f) == (size_t)*len); fclose(f);
    return b;
}
extern int hello_main(const struct leact_api *, const struct leact_event *);
extern int snake_main(const struct leact_api *, const struct leact_event *);
extern int doodle_main(const struct leact_api *, const struct leact_event *);
static int term_has(const char *needle) {
    for (int r = 0; r < TB; r++) if (strstr(tg[r], needle)) return 1;
    return 0;
}
static void term_dump(void) { for (int r = 0; r < TB; r++) if (tg[r][0]) fprintf(stderr, "| %s\n", tg[r]); }
static int fm_btn_x(int i) { int x = 6; for (int k = 0; k < i; k++) x += fm_bw[k] + 4; return x; }
static int find_ent(const char *n) { for (int i = 0; i < fm_n; i++) if (!strcmp(fm_ents[i].name, n)) return i; return -1; }
static void ppm(const char *fn) {
    FILE *f = fopen(fn, "wb"); fprintf(f, "P6\n%d %d\n255\n", W, H);
    for (int i = 0; i < W * H; i++) { u8 p[3] = { back[i] >> 16, back[i] >> 8, back[i] }; fwrite(p, 1, 3, f); }
    fclose(f);
}
static void typestr(const char *s) { for (; *s; s++) app_key(A_TERM, *s); }
static u8 *slurp(const char *path, int *n) {
    FILE *f = fopen(path, "rb"); assert(f); fseek(f, 0, SEEK_END); *n = (int)ftell(f); fseek(f, 0, SEEK_SET);
    u8 *b = malloc((size_t)*n + 1); assert(fread(b, 1, (size_t)*n, f) == (size_t)*n); fclose(f); return b;
}
static void typestr_to(int a, const char *s) { for (; *s; s++) app_key(a, (unsigned char)*s); }

static int bt_has(const char *needle) {        /* does the visible page text contain needle? */
    static char buf[60000]; int o = 0, nl = (int)strlen(needle);
    for (int n = 1; n < wnn && o < (int)sizeof buf - 300; n++) {
        if (wn[n].ty != 2 || !br_attached(n)) continue;
        int hid = 0; for (int p = wn[n].par; p >= 0; p = wn[p].par) if (wn[p].ty == 1 && (wn[p].s.disp == D_NONE || wn[p].tag == T_script || wn[p].tag == T_style || wn[p].tag == T_title)) { hid = 1; break; }
        if (hid) continue;
        for (int i = 0; i < wn[n].nl && o < (int)sizeof buf - 2; i++) buf[o++] = wp[wn[n].no + i];
        buf[o++] = ' ';
    }
    buf[o] = 0;
    for (int i = 0; i + nl <= o; i++) if (!memcmp(buf + i, needle, (size_t)nl)) return 1;
    return 0;
}
static int bid(const char *id) { for (int n = 1; n < wnn; n++) if (wn[n].ty == 1 && w_at_eq(n, "id", id) && br_attached(n)) return n; return -1; }
static int bfind_link(const char *href) { for (int n = 1; n < wnn; n++) if (wn[n].ty == 1 && wn[n].tag == T_a && br_attached(n) && w_at_eq(n, "href", href)) return n; return -1; }
static void bclick(int n) {                    /* click an element in the Browser window, through the real click path */
    int x, y; assert(n >= 0 && w_anchor(n, &x, &y));
    if (y < br_scroll || y > br_scroll + br_viewh() - 20) { br_scroll = y > 60 ? y - 60 : 0; if (br_scroll > br_maxscroll()) br_scroll = br_maxscroll(); }
    app_click(A_BROWSER, x, y - br_scroll + BR_TB);
    if (br_dirty || w_restyle) br_check();
}
static void cmd(const char *s) { typestr(s); app_key(A_TERM, '\n'); }
static void click(int x, int y) { on_press(x, y); on_release(); }
static void frame_out(const char *fn) { ticks += 25; os_draw(); ppm(fn); }


/* ---- fake PCI bus + Intel AC97 card for the audio driver ---- */
#define AC_NAM 0xC000
#define AC_NABM 0xC400
static int ac_present; static u32 ac_pciaddr, ac_pcicmd;
static u16 ac_nam[128]; static u8 ac_reg[0x80];
static i16 *ac_cap; static long ac_ncap;
static u32 ac_get(const u8 *r, int sz) { u32 v = 0; for (int i = 0; i < sz; i++) v |= (u32)r[i] << (8 * i); return v; }
static u32 ac_in(u16 p, int sz) {
    if (p == 0xCF8) return ac_pciaddr;
    if (p == 0xCFC) {
        int bus = (ac_pciaddr >> 16) & 255, dev = (ac_pciaddr >> 11) & 31, fn = (ac_pciaddr >> 8) & 7, off = ac_pciaddr & 0xFC;
        if (!ac_present || bus != 0 || dev != 4 || fn != 0) return 0xFFFFFFFFu;
        switch (off) { case 0: return 0x24158086u; case 4: return ac_pcicmd; case 8: return 0x04010002u; case 0x10: return AC_NAM | 1; case 0x14: return AC_NABM | 1; }
        return 0;
    }
    if (ac_present && p >= AC_NAM && p < AC_NAM + 0x100) return ac_nam[(p - AC_NAM) / 2];
    if (ac_present && p >= AC_NABM && p < AC_NABM + 0x80) { int o = p - AC_NABM; if (o == 0x30) return 0x100; return ac_get(ac_reg + o, sz); }
    return 0;
}
static void ac_out(u16 p, int sz, u32 v) {
    if (p == 0xCF8) { ac_pciaddr = v; return; }
    if (p == 0xCFC) { if (((ac_pciaddr >> 11) & 31) == 4 && (ac_pciaddr & 0xFC) == 4) ac_pcicmd = v; return; }
    if (ac_present && p >= AC_NAM && p < AC_NAM + 0x100) { ac_nam[(p - AC_NAM) / 2] = (u16)v; return; }
    if (ac_present && p >= AC_NABM && p < AC_NABM + 0x80) {
        int o = p - AC_NABM;
        for (int i = 0; i < sz; i++) ac_reg[o + i] = (u8)(v >> (8 * i));
        if (o == 0x1B) {
            if (v & 2) { memset(ac_reg + 0x10, 0, 0x10); ac_reg[0x16] = 1; ac_reg[0x1B] = 0; }     /* reset: registers clear, halted */
            else if (v & 1) ac_reg[0x16] &= ~1;                                                     /* run */
        }
    }
}
/* let the card consume n buffers (each 1024 frames) */
static void ac_play(int n) {
    while (n-- > 0) {
        if (!(ac_reg[0x1B] & 1) || (ac_reg[0x16] & 1)) return;
        u32 bd = ac_get(ac_reg + 0x10, 4); int civ = ac_reg[0x14], lvi = ac_reg[0x15];
        const u8 *e = (const u8 *)&au_dma + bd + civ * 8;
        u32 addr = ac_get(e, 4), len = ac_get(e + 4, 2);
        assert(len == AU_FRAMES * 2 && addr == (u32)((u8 *)au_dma.buf[civ] - (u8 *)&au_dma));
        if (ac_ncap + (long)len < 4000000) { memcpy(ac_cap + ac_ncap, au_dma.buf[civ], len * 2); ac_ncap += (long)len; }
        if (civ == lvi) { ac_reg[0x16] |= 1; ac_reg[0x1B] &= ~1; } else ac_reg[0x14] = (u8)((civ + 1) & 31);
    }
}
static void run_audio(int pumps) { for (int i = 0; i < pumps; i++) { audio_pump(); ac_play(2); } }
static int cap_cross(long from_frame, long frames) {                     /* sign changes of the left channel */
    int c = 0, last = 0;
    for (long i = from_frame; i < from_frame + frames && (i + 1) * 2 <= ac_ncap; i++) { int v = ac_cap[i * 2]; if (v > 50 || v < -50) { int sg = v > 0 ? 1 : -1; if (last && sg != last) c++; last = sg; } }
    return c;
}
static int cap_peak(long from_frame, long frames, int ch) {
    int m = 0; for (long i = from_frame; i < from_frame + frames && (i + 1) * 2 <= ac_ncap; i++) { int v = ac_cap[i * 2 + ch]; if (v < 0) v = -v; if (v > m) m = v; } return m;
}
static void mkwav(u8 *b, u32 *len, int ch, int bits, u32 rate, int fmt, const u8 *pcm, u32 n) {
    memcpy(b, "RIFF", 4); memcpy(b + 8, "WAVEfmt ", 8);
    u32 v = 16; memcpy(b + 16, &v, 4); b[20] = (u8)fmt; b[21] = 0; b[22] = (u8)ch; b[23] = 0; memcpy(b + 24, &rate, 4);
    v = rate * (u32)ch * (u32)bits / 8; memcpy(b + 28, &v, 4); b[32] = (u8)(ch * bits / 8); b[33] = 0; b[34] = (u8)bits; b[35] = 0;
    memcpy(b + 36, "data", 4); memcpy(b + 40, &n, 4); memcpy(b + 44, pcm, n);
    v = 36 + n; memcpy(b + 4, &v, 4); *len = 44 + n;
}

int main(void) {
    fakedisk[0] = calloc(20000, 512); fakesect[0] = 20000;               /* C: blank */
    fakedisk[1] = loadimg("tests/out/fat16.img", &fakesect[1]);        /* D: FAT16 with MBR */
    fakedisk[2] = loadimg("tests/out/fat32.img", &fakesect[2]);        /* E: FAT32 */
    fakedisk[3] = loadimg("tests/out/fat12.img", &fakesect[3]);        /* F: FAT12 */
    os_init(0x2BADB002, (u32[]){ 1, 639, 261120 });
    assert(drv[0].type == DT_EMPTY && drv[1].type == DT_FAT && drv[1].fatbits == 16);
    assert(drv[2].type == DT_FAT && drv[2].fatbits == 32 && drv[3].type == DT_FAT && drv[3].fatbits == 12);
    {
        struct fatvol v; struct dent folder, file, got;         u32 size; int isdir;
        const char body[] = "FAT nested write/read round trip";
        assert(fat_mount(2, &v));
        assert(fat_make_dir(&v, 0, "Test Folder", &folder));
        assert(fat_store_file(&v, folder.cluster, "Mixed Case.txt", body, sizeof(body) - 1));
        assert(fat_find_entry(&v, 0, "test folder", &got) && got.isdir);
        assert(fat_find_entry(&v, got.cluster, "MIXED CASE.TXT", &file) && file.size == sizeof(body) - 1);
        assert(xapi.storage_mkdir("CLASSIC") == 0);
        assert(xapi.storage_mkdir("CLASSIC/texpacks") == 0);
        assert(xapi.storage_write("CLASSIC/options.txt", body, sizeof(body) - 1) == 0);
        assert(xapi.storage_info("CLASSIC/options.txt", &size, &isdir) == 0 && size == sizeof(body) - 1 && !isdir);
        char readback[sizeof(body)] = {0};
        assert(xapi.storage_read("CLASSIC/options.txt", 5, readback, sizeof(body) - 6) == sizeof(body) - 6);
        assert(!memcmp(readback, body + 5, sizeof(body) - 6));
        const char update[] = "updated options";
        assert(xapi.storage_write("CLASSIC/options.txt", update, sizeof(update) - 1) == 0);
        memset(readback, 0, sizeof(readback));
        assert(xapi.storage_read("CLASSIC/options.txt", 0, readback, sizeof(readback)) == sizeof(update) - 1);
        assert(!memcmp(readback, update, sizeof(update) - 1));
        char item[44]; assert(xapi.storage_list("CLASSIC", 0, item, sizeof(item), &isdir) == 1 && !strcmp(item, "texpacks") && isdir);
        assert(xapi.storage_read("../options.txt", 0, readback, sizeof(readback)) < 0);
        assert(xapi.storage_read("CLASSIC/options.txt", 0, readback, LAPP_BIG_FILE + 1) < 0);
        assert(xapi.storage_write("CLASSIC/options.txt", body, LAPP_BIG_FILE + 1) < 0);
        assert(xapi.storage_delete("CLASSIC") == 0);
        assert(fat_find_entry(&v, 0, "Test Folder", &folder));
        assert(fat_remove_entry(&v, 0, &folder));
        assert(!fat_find_entry(&v, 0, "Test Folder", NULL));
    }
    assert(!fs_on_disk && fs_drive == -1);
    assert(wins[A_TERM].open);
    cmd("help");
    cmd("ls");
    cmd("echo hello world > a.txt");
    cmd("echo second line >> a.txt");
    cmd("cat a.txt");
    cmd("calc 12 * 7");
    cmd("calc 5 / 0");
    cmd("rm a.txt");
    cmd("super");
    cmd("disk");
    cmd("date");
    cmd("mem");
    cmd("nosuch");
    int i = fs_find("A.TXT"); assert(i >= 0 && fsdir[i].size == 24);
    assert(!memcmp(fsdata[i], "hello world\nsecond line\n", 24));
    frame_out("t1_term.ppm");

    /* shift / caps mapping */
    kbd_scancode(0x2A); kbd_scancode(0x02); kbd_scancode(0x82); kbd_scancode(0xAA);   /* shift+1 -> ! */
    assert(kq_pop() == '!');
    kbd_scancode(0x1D); kbd_scancode(0x1F); kbd_scancode(0x9D);                       /* ctrl+s */
    assert(kq_pop() == 19);
    kbd_scancode(0xE0); kbd_scancode(0x48); assert(kq_pop() == K_UP);

    /* mouse packet: move right 10, down 5 (dy = -5 in PS/2), left button */
    int ox = mx, oy = my;
    mouse_byte(0x09 | 0x20); mouse_byte(10); mouse_byte((u8)-5);
    assert(mx == ox + 10 && my == oy + 5 && (mbtn & 1));
    mouse_byte(0x08); mouse_byte(0); mouse_byte(0);
    mx = 320; my = 240;

    /* installer + persistence */
    open_app(A_INSTALL);
    assert(!fs_on_disk);
    assert(inst_sel == 0);
    int cx = CX(A_INSTALL) + CW(A_INSTALL) / 2, cy = CY(A_INSTALL) + 164 + 5;
    click(cx, cy); assert(inst_state == IS_CONFIRM);
    frame_out("t2_install_confirm.ppm");
    sys_capture(); assert(sys_ok && sys_n == 654321);
    click(cx, cy); assert(inst_state == IS_RUN && !fs_on_disk);
    { int ticks_n = 0; while (inst_state == IS_RUN && inst_step < ST_FILES) { inst_tick(); ticks_n++; if (ticks_n == 5) frame_out("t2b_install_running.ppm"); assert(ticks_n < 1000); } }
    assert(inst_progress() > 40 && inst_progress() < 100);
    { int ticks_n = 0; while (inst_state == IS_RUN) { inst_tick(); assert(++ticks_n < 2000); } }
    assert(inst_state == IS_OK && fs_on_disk && fs_drive == 0 && drv[0].type == DT_LEACTED);
    frame_out("t3_install_ok.ppm");
    /* what is on the disk: boot sector, loader, system image, partition table */
    { const u8 *dk = fakedisk[0];
      assert(!memcmp(dk, boot_stage1, 446) && dk[510] == 0x55 && dk[511] == 0xAA && dk[0x1BE] == 0x80 && dk[0x1BE + 4] == 0xDA);
      assert(!memcmp(dk + 8 * 512 + 4, "LST2", 4));
      u32 f[5]; memcpy(f, dk + 8 * 512 + 8, 20);
      assert(f[0] == 16 && f[1] == (654321 + 511) / 512 && f[2] == 0x100010 && f[3] == 0x1146880 && f[4] == 0x100000 + f[1] * 512);
      assert(!memcmp(dk + 8 * 512 + 28, boot_stage2 + 28, 4096 - 28));
      assert(!memcmp(dk + 16 * 512, sys_img, 654321));
      for (int i = 654321; i < (int)f[1] * 512; i++) assert(dk[16 * 512 + i] == 0);
      assert(!memcmp(dk + 512, "LEACTEDFS\x02", 10)); }
    /* a stage 2 that is not there makes stage 1 refuse; the bootloader sources and the header agree */
    assert(boot_stage2[4] == 'L' && boot_stage2[7] == '2' && sizeof boot_stage1 == 446 && sizeof boot_stage2 == 4096);
    { FILE *df = fopen("tests/out/installed_disk.img", "wb"); if (df) { fwrite(fakedisk[0], 512, 2200, df); fclose(df); } }   /* for tests/boot_emu.py */
    /* a disk that is too small is refused */
    { u32 keep = drv[0].sectors; drv[0].sectors = 16000; inst_sel = 0; inst_state = IS_IDLE; click(cx, cy);
      assert(inst_state == IS_FAIL && !strcmp(inst_err, "Drive too small.")); drv[0].sectors = keep; inst_state = IS_OK; }
    /* a write error half way is reported, nothing stays mounted, and the next try works */
    { host_fail_after = 12; inst_sel = 0; inst_state = IS_IDLE; click(cx, cy); click(cx, cy);
      for (int g = 0; g < 5000 && inst_state == IS_RUN; g++) inst_tick();
      assert(inst_state == IS_FAIL && !fs_on_disk && inst_err[0]); frame_out("t3b_install_failed.ppm");
      host_fail_after = -1; inst_state = IS_IDLE; click(cx, cy); click(cx, cy);
      for (int g = 0; g < 5000 && inst_state == IS_RUN; g++) inst_tick();
      assert(inst_state == IS_OK && fs_on_disk); }
    /* simulate reboot: reload from the fake disk */
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata); fs_on_disk = 0;
    assert(fs_check()); fs_load();
    i = fs_find("A.TXT"); assert(i >= 0 && fsdir[i].size == 24 && !memcmp(fsdata[i], "hello world\nsecond line\n", 24));
    assert(fs_find("README.TXT") >= 0);
    /* write after install persists */
    cmd("echo persisted > b.txt");
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata);
    fs_load(); assert(fs_find("B.TXT") >= 0);
    cmd("rm b.txt"); fs_load(); assert(fs_find("B.TXT") < 0);
    close_app(A_INSTALL);

    /* paint */
    open_app(A_PAINT);
    int px = CX(A_PAINT), py = CY(A_PAINT);
    click(px + 8 + 3 * 28 + 5, py + 305); assert(pcol == 3);
    on_press(px + 40, py + 40); on_move_held(px + 200, py + 120); on_move_held(px + 300, py + 60); on_release();
    click(px + 8 + 8 * 28 + 5, py + 305); assert(pcol == 8);
    on_press(px + 60, py + 200); on_move_held(px + 250, py + 230); on_release();
    assert(canvas[40 - 8 + 0][40 - 8] == 3);

    /* notepad */
    note_open_file("a.txt");
    note_key('X'); note_key('\n'); note_key('!');
    note_save();
    frame_out("t4_windows.ppm");

    open_app(A_FILES);
    open_app(A_CLOCK);
    open_app(A_ABOUT);
    start_open = 1; mx = 100; my = 300;
    frame_out("t5_all.ppm");
    start_open = 0;

    /* drag a window */
    int a = A_ABOUT, ox2 = wins[a].x;
    on_press(wins[a].x + 50, wins[a].y + 10); on_move_held(wins[a].x + 150, wins[a].y + 60); on_release();
    assert(wins[a].x != ox2);
    /* close via X */
    click(wins[a].x + wins[a].w - 15, wins[a].y + 15); assert(!wins[a].open);
    /* minimize via taskbar */
    int top = top_app(); int bx = TB_X0; for (int k = 0; k < top; k++) if (wins[k].open) bx += tb_bw() + 4;
    click(bx + 10, H - 12); assert(wins[top].min);
    click(bx + 10, H - 12); assert(!wins[top].min && top_app() == top);
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    wins[A_FILES].x = 10; wins[A_FILES].y = 20; wins[A_CLOCK].x = 350; wins[A_CLOCK].y = 20;
    open_app(A_FILES); open_app(A_CLOCK); mx = 600; my = 400;
    frame_out("t6_files_clock.ppm");
    /* ---- themes, settings, task manager ---- */
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    wins[A_TERM].x = 90; wins[A_TERM].y = 24;
    open_app(A_TERM); cmd("theme unity"); assert(th_id == TH_UNITY);
    cmd("theme"); cmd("help");
    open_app(A_SETTINGS); open_app(A_TASK);
    mx = 300; my = 300; start_open = 0;
    frame_out("t7_unity.ppm");
    start_open = 1; frame_out("t7b_unity_dash.ppm"); start_open = 0;
    /* launcher click toggles an app */
    click(20, LAUNCH_TOP + A_CLOCK * LAUNCH_SLOT + 10); assert(wins[A_CLOCK].open);
    click(20, LAUNCH_TOP + A_CLOCK * LAUNCH_SLOT + 10); assert(wins[A_CLOCK].min);
    /* unity close button on the left */
    int cx0, cy0, cw0, ch0; close_rect(A_CLOCK, &cx0, &cy0, &cw0, &ch0); raise_app(A_CLOCK);
    click(cx0 + 5, cy0 + 5); assert(!wins[A_CLOCK].open);
    cmd("theme kde"); assert(th_id == TH_KDE);
    frame_out("t8_kde.ppm");
    start_open = 1; frame_out("t8b_kde_menu.ppm"); start_open = 0;
    cmd("theme xp"); assert(th_id == TH_XP);
    frame_out("t9_xp.ppm");
    /* LModern: light XFCE-style theme with a top panel and a bottom dock */
    { for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
      cmd("theme lmodern"); assert(th_id == TH_LMODERN && area_y0 == PANEL_H);
      wins[A_TERM].x = 60; wins[A_TERM].y = 50; wins[A_SETTINGS].x = 250; wins[A_SETTINGS].y = 40;
      open_app(A_TERM); open_app(A_SETTINGS); open_app(A_CALC);
      mx = 300; my = 300; start_open = 0; frame_out("t43_lmodern.ppm");
      start_open = 1; mx = 40; my = PANEL_H + 40; frame_out("t43b_lmodern_menu.ppm"); start_open = 0;
      mx = dock_x() + 6 + 3 * DOCK_P + 20; my = dock_y() + 20; frame_out("t43c_lmodern_dock_hover.ppm");
      int n0 = tb_count(); click(dock_x() + 6 + A_CLOCK * DOCK_P + 20, dock_y() + 20); assert(wins[A_CLOCK].open && tb_count() == n0 + 1);
      click(dock_x() + 6 + A_CLOCK * DOCK_P + 20, dock_y() + 20); assert(wins[A_CLOCK].min);              /* dock toggles like a launcher */
      click(20, 12); assert(start_open); click(20, 12); assert(!start_open);                                /* Applications button */
      click(LM_BX0 + 10, 12); assert(wins[A_TERM].open);                                                    /* panel window button */
      int cx1, cy1, cw1, ch1; raise_app(A_SETTINGS); close_rect(A_SETTINGS, &cx1, &cy1, &cw1, &ch1);
      click(cx1 + 9, cy1 + 8); assert(!wins[A_SETTINGS].open);                                              /* round close button */
      ctx_on = 0; click(10, 5); assert(!ctx_on);                                                            /* the panel is not the desktop */
      for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
      cmd("theme xp"); assert(th_id == TH_XP);
    }
    /* screen sizes: switch in Settings, desktop is redrawn at the new size, the choice is saved and reloaded */
    { for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
      open_app(A_SETTINGS); open_app(A_TERM); open_app(A_FILES); open_app(A_BROWSER);
      for (int i = 1; i < N_MODES; i++) {
          int ex = CX(A_SETTINGS), ey = CY(A_SETTINGS); raise_app(A_SETTINGS);
          click(ex + 12 + i * 88 + 10, ey + SET_B + 82 + 5);
          assert(scr_mode == i && W == scr_modes[i][0] && H == scr_modes[i][1]);
          for (int k = 0; k < N_APPS; k++) if (wins[k].open) assert(wins[k].y <= H - 26 && wins[k].x <= W - 80);
          char fn[40]; snprintf(fn, sizeof fn, "t61_screen%d.ppm", i); frame_out(fn);
          assert(back[(H - 1) * W + 3] != 0 || back[(H - 1) * W + W - 3] != 0);          /* the taskbar reaches the bottom edge */
      }
      scr_mode = 0; settings_load(); assert(scr_mode == 3);
      cmd("theme unity"); frame_out("t62_screen_unity.ppm"); cmd("theme kde"); frame_out("t63_screen_kde.ppm"); cmd("theme xp");
      cmd("screen 800"); assert(W == 800 && H == 600 && scr_mode == 1); cmd("screen 7"); assert(W == 800); cmd("screen 1280"); assert(W == 1280);
      set_mode(2); set_cmd_mode(1); os_draw(); ppm("t64_cmd_1024.ppm"); set_cmd_mode(0); bsod_show("TEST", 1, 2); ppm("t65_bsod_1024.ppm"); splash(50, "Disk"); ppm("t66_splash_1024.ppm");
      set_mode(0); assert(W == 640 && H == 480);
      for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k); }
    /* settings persistence: theme survives a reload */
    cmd("theme unity");
    th_id = 0; show_icons = 1; term_color_idx = 0;
    settings_load(); assert(th_id == TH_UNITY);
    /* settings window click: pick KDE row, toggle icons, term colour */
    raise_app(A_SETTINGS); int sx = CX(A_SETTINGS), sy = CY(A_SETTINGS);
    click(sx + 100, sy + SET_ROW(2) + 10); assert(th_id == TH_KDE);
    click(sx + 20, sy + SET_B + 4); assert(!show_icons);
    click(sx + 20 + 2 * 40, sy + SET_B + 47); assert(term_color_idx == 2);
    frame_out("t10_kde_settings_noicons.ppm");
    click(sx + 20, sy + SET_B + 4); assert(show_icons);
    /* task manager: end task */
    tsel = A_SETTINGS;
    raise_app(A_TASK); int tx = CX(A_TASK), ty = CY(A_TASK);
    click(tx + 20, ty + 172); assert(!wins[A_SETTINGS].open);
    for (int k = 0; k < 3; k++) { theme_apply(k); for (int a2 = 0; a2 < N_APPS; a2++) { open_app(a2); assert(wins[a2].y >= area_y0); } }
    /* ---- calculator ---- */
    cmd("theme xp");
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    open_app(A_CALC);
    char b[24];
    #define KEYS(str) do { for (const char *p_ = (str); *p_; p_++) calc_key(*p_); } while (0)
    calc_reset(); KEYS("12.5*4="); calc_fmt(c_acc, b); assert(!strcmp(b, "50"));
    calc_reset(); KEYS("10/4="); calc_fmt(c_acc, b); assert(!strcmp(b, "2.5"));
    calc_reset(); KEYS("1/3="); calc_fmt(c_acc, b); assert(!strcmp(b, "0.33"));
    calc_reset(); KEYS("5/0="); assert(c_err);
    calc_press('C'); assert(!c_err);
    calc_reset(); KEYS("7+8*2="); calc_fmt(c_acc, b); assert(!strcmp(b, "30"));      /* left to right, like a basic calculator */
    calc_reset(); KEYS("9-12="); calc_fmt(c_acc, b); assert(!strcmp(b, "-3"));
    calc_reset(); KEYS("3.14"); calc_fmt_entry(b); assert(!strcmp(b, "3.14"));
    KEYS("\b"); calc_fmt_entry(b); assert(!strcmp(b, "3.1"));
    calc_reset(); KEYS("50%"); calc_fmt_entry(b); assert(!strcmp(b, "0.50"));
    calc_reset(); KEYS("5"); calc_press('N'); KEYS("*3="); calc_fmt(c_acc, b); assert(!strcmp(b, "-15"));
    calc_reset(); KEYS("99999999*99999999="); assert(c_err);
    calc_reset(); KEYS("2*3="); KEYS("+4="); calc_fmt(c_acc, b); assert(!strcmp(b, "10"));  /* continue after = */
    calc_reset();
    /* clicking buttons: 6 * 7 = */
    int kx = CX(A_CALC), ky = CY(A_CALC), cox = (CW(A_CALC) - 196) / 2;
    raise_app(A_CALC);
    #define BTN(i) click(kx + cox + ((i) % 4) * 50 + 20, ky + 58 + ((i) / 4) * 42 + 15)
    BTN(10); BTN(7); BTN(4); BTN(19);   /* 6 * 7 = */
    calc_fmt(c_acc, b); assert(!strcmp(b, "42"));
    frame_out("t11_calc_xp.ppm");
    open_app(A_ABOUT); wins[A_ABOUT].x = 40; wins[A_ABOUT].y = 20; wins[A_CALC].x = 300;
    frame_out("t12_about_calc_xp.ppm");
    start_open = 1; mx = 40; my = 200; frame_out("t13_xp_menu.ppm"); start_open = 0;
    splash(60, "Files and settings"); ppm("t14_splash.ppm");
    theme_apply(TH_UNITY); frame_out("t15_unity_logo.ppm");
    /* ================= drives, FAT, File Manager, Open With, viewers ================= */
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    theme_apply(TH_XP);
    open_app(A_FILES);
    assert(fm_drive == fs_drive);                       /* LeactedFS drive is selected first */
    int fx = CX(A_FILES), fy = CY(A_FILES);
    /* click drive D: (row 1) = FAT16 on an MBR partition */
    click(fx + 20, fy + 34 + 1 * 36 + 10); assert(fm_drive == 1);
    assert(!strcmp(fm_path, "D:\\") && fm_n == 10);
    assert(fm_ents[0].isdir && !strcmp(fm_ents[0].name, "Documents") && !strcmp(fm_ents[1].name, "Many") && fm_ents[1].isdir);
    assert(find_ent("Hello World.txt") >= 0 && find_ent("notes.md") >= 0 && find_ent("README.TXT") >= 0);
    assert(find_ent("A Very Long File Name Indeed 1234567890.txt") >= 0);
    int ei = find_ent("EMPTY.TXT"); assert(ei >= 0 && fm_ents[ei].size == 0);
    ei = find_ent("big.bin"); assert(fm_ents[ei].size == 10000 && !fm_ents[ei].isdir);
    frame_out("t20_files_fat16.ppm");

    /* README.TXT -> Open With dialog (recommended: Notepad) -> content */
    ei = find_ent("README.TXT");
    click(fx + 104 + 20, fy + 47 + ei * 11 + 4); assert(fm_sel == ei);
    click(fx + 104 + 20, fy + 47 + ei * 11 + 4);        /* second click = double-click */
    assert(wins[A_OPENWITH].open && ow_rec == 0 && ow_sel == 0 && !strcmp(ow_ref.name, "README.TXT"));
    frame_out("t21_openwith.ppm");
    int owx = CX(A_OPENWITH), owy = CY(A_OPENWITH);
    click(owx + CW(A_OPENWITH) - 146 + 10, owy + CH(A_OPENWITH) - 30 + 5);   /* Open */
    assert(!wins[A_OPENWITH].open && wins[A_NOTE].open);
    assert(!strncmp(nbuf, "Hello from a FAT drive!\nSecond line.\n", 37) && nlen == 37);
    close_app(A_NOTE);

    /* big.bin (multi-cluster) -> Hex Viewer */
    fm_sel = find_ent("big.bin"); fm_open_sel();
    assert(ow_rec == 2); ow_launch();
    { long n; u8 *ex = readfile("tests/out/exp_big.bin", &n); assert(hlen == (u32)n && !memcmp(hbuf, ex, n)); free(ex); }
    hex_key(K_PGDN); assert(hscroll > 0); hex_key(K_END); hex_key(K_HOME); assert(hscroll == 0);
    frame_out("t22_hex.ppm");
    close_app(A_HEX);

    /* 24-bit and 8-bit BMP -> Image Viewer */
    fm_sel = find_ent("pic24.bmp"); fm_open_sel(); assert(ow_rec == 1); ow_launch();
    assert(iok && iw == 64 && ih == 48 && ibpp == 24);
    assert(img_px(10, 20) == (u32)((128 << 16) | ((20 * 255 / 48) << 8) | (10 * 255 / 64)));
    frame_out("t23_image24.ppm");
    fm_sel = find_ent("pic8.bmp"); fm_open_sel(); ow_launch();
    assert(iok && iw == 40 && ih == 30 && ibpp == 8);
    assert(img_px(3, 4) == (u32)((49 << 16) | (248 << 8) | 7));
    close_app(A_IMG);
    fm_sel = find_ent("README.TXT"); fm_open_sel(); ow_sel = 1; ow_launch();       /* text as an image */
    assert(!iok && imsg); close_app(A_IMG);
    fm_sel = find_ent("EMPTY.TXT"); fm_open_sel(); ow_sel = 2; ow_launch(); assert(hlen == 0); close_app(A_HEX);

    /* folders: E: = FAT32, go 3 levels deep and back */
    click(fx + 20, fy + 34 + 2 * 36 + 10); assert(fm_drive == 2 && !strcmp(fm_path, "E:\\"));
    fm_sel = find_ent("Documents"); fm_open_sel(); assert(!strcmp(fm_path, "E:\\Documents\\") && fm_depth == 1);
    assert(find_ent("Report 2026.txt") >= 0 && find_ent("deep") >= 0);
    fm_sel = find_ent("deep"); fm_open_sel();
    fm_sel = find_ent("More Stuff"); fm_open_sel();
    assert(!strcmp(fm_path, "E:\\Documents\\deep\\More Stuff\\") && fm_depth == 3 && fm_n == 1 && !strcmp(fm_ents[0].name, "y.txt"));
    { struct fref f = { 2, 2, fm_ents[0].cluster, fm_ents[0].size, "y.txt" }; u8 t[8] = {0}; assert(fref_load(&f, t, 8) == 2 && !memcmp(t, "y\n", 2)); }
    click(fx + 20, fy + 8); assert(fm_depth == 2);       /* Up button */
    files_key('\b'); files_key('\b'); assert(fm_depth == 0 && !strcmp(fm_path, "E:\\"));
    files_key('\b'); assert(fm_depth == 0);
    /* a folder with 40 files: scrolling */
    fm_sel = find_ent("Many"); fm_open_sel(); assert(fm_n == 40);
    files_key(K_END); assert(fm_sel == 39 && fm_scroll == 40 - FM_ROWS);
    frame_out("t24_files_scroll.ppm");
    files_key(K_HOME); assert(fm_sel == 0 && fm_scroll == 0);
    files_key(K_PGDN); assert(fm_sel == FM_ROWS);
    click(fx + 104 + (CW(A_FILES) - 110) - 13 + 5, fy + 47 + FM_ROWS * 11 - 12 + 5); assert(fm_scroll == 4);
    files_key('\b');

    /* FAT12 with a 900 KB file: FAT entries straddle sector boundaries */
    click(fx + 20, fy + 34 + 3 * 36 + 10); assert(fm_drive == 3);
    ei = find_ent("huge.bin"); assert(ei >= 0 && fm_ents[ei].size == 900000);
    { long n; u8 *ex = readfile("tests/out/exp_huge.bin", &n); u8 *got = malloc(1000000);
      struct fref f = { 2, 3, fm_ents[ei].cluster, fm_ents[ei].size, "huge.bin" };
      assert(fref_load(&f, got, 1000000) == (u32)n && !memcmp(got, ex, n)); free(ex); free(got); }

    /* import a FAT file into LeactedFS (C:) and make sure it was saved to the drive */
    click(fx + 20, fy + 34 + 1 * 36 + 10); assert(fm_drive == 1);
    fm_sel = find_ent("notes.md"); click(fx + fm_btn_x(1) + 8, CH(A_FILES) + fy - 22 + 5);   /* Import button */
    assert(fs_find("NOTES.MD") >= 0 && !strncmp((char *)fsdata[fs_find("NOTES.MD")], "# lowercase 8.3 name\n", 21));
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata); fs_load(); assert(fs_find("NOTES.MD") >= 0);
    fm_sel = find_ent("big.bin"); fm_import(); assert(fsdir[fs_find("BIG.BIN")].size == 10000);   /* v2: no more 4 KB cut */
    { long en; u8 *ex = readfile("tests/out/exp_big.bin", &en); assert(en == 10000 && !memcmp(fsdata[fs_find("BIG.BIN")], ex, 10000)); free(ex); }
    /* LeactedFS view: new + delete via buttons */
    click(fx + 20, fy + 34 + 0 * 36 + 10); assert(fm_drive == 0 && fm_is_leacted());
    int before = fm_n; click(fx + fm_btn_x(3) + 8, CH(A_FILES) + fy - 22 + 5); assert(fm_n == before + 1 && wins[A_NOTE].open);
    close_app(A_NOTE);
    fm_sel = find_ent("NEW1.TXT"); click(fx + fm_btn_x(2) + 8, CH(A_FILES) + fy - 22 + 5); assert(find_ent("NEW1.TXT") < 0);
    /* FAT folders with contents require a second delete confirmation */
    click(fx + 20, fy + 34 + 2 * 36 + 10); fm_sel = find_ent("Documents"); assert(fm_sel >= 0);
    fm_delete(); assert(strstr(fm_msg, "Press Delete again"));
    fm_newdir(); assert(find_ent("New folder") >= 0);
    fm_sel = find_ent("New folder"); fm_open_sel(); assert(fm_depth == 1);
    fm_new(); assert(find_ent("NEW1.TXT") >= 0);
    fm_sel = find_ent("NEW1.TXT"); fm_clip(1);
    fm_up(); fm_paste(); assert(find_ent("NEW1.TXT") >= 0);
    fm_sel = find_ent("NEW1.TXT"); fm_delete(); assert(find_ent("NEW1.TXT") < 0);
    fm_sel = find_ent("New folder"); fm_delete(); assert(find_ent("New folder") < 0);
    frame_out("t25_files_fat32_msg.ppm");

    /* installer lists all drives and can target another one */
    open_app(A_INSTALL); frame_out("t26_installer.ppm"); close_app(A_INSTALL);


    /* ================= v7: LeactedFS v2 (64 files of 128 KB) and v1 compatibility ================= */
    {
    assert(fs_ver == 2 && fs_max_files == 64 && fs_slot_limit == 131072 && fs_on_disk);
    u8 *big = malloc(131072 + 8); for (int i = 0; i < 131072 + 8; i++) big[i] = (u8)(i * 7 + i / 251);
    int bi = fs_create("BIGFILE.DAT"); assert(bi >= 0);
    assert(fs_store(bi, big, 120000) == 0 && fsdir[bi].size == 120000);
    assert(fs_store(bi, big, 200000) == 0 && fsdir[bi].size == 131072);     /* clamped to the slot size */
    assert(fs_store(bi, big, 120000) == 0 && fsdata[bi][120001] == 0);       /* shrinking clears the old tail */
    for (int i = 0; fs_count() < FS_MAX; i++) { char nm[24]; snprintf(nm, 24, "F%02d.TXT", i); int k = fs_create(nm); assert(k >= 0); fs_store(k, nm, strlen(nm)); }
    assert(fs_count() == 64 && fs_create("ONE_TOO_MANY.TXT") < 0);
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata); fs_load();   /* everything must come back from the disk */
    assert(fs_ver == 2 && fs_count() == 64);
    bi = fs_find("BIGFILE.DAT"); assert(bi >= 0 && fsdir[bi].size == 120000 && !memcmp(fsdata[bi], big, 120000));
    assert(!strcmp((char *)fsdata[fs_find("F05.TXT")], "F05.TXT"));
    assert(fs_delete(fs_find("F05.TXT")) == 0 && fs_create("NEW.TXT") >= 0 && fs_find("F05.TXT") < 0);
    fs_delete(fs_find("NEW.TXT"));
    assert(xapi.file_write("API.BIN", big, 100000) == 0 && xapi.file_write("API2.BIN", big, 140000) == -1);   /* apps get the new limit too */
    assert(fs_find("API2.BIN") < 0 || fsdir[fs_find("API2.BIN")].size == 0); if (fs_find("API2.BIN") >= 0) fs_delete(fs_find("API2.BIN"));
    assert(fs_delete(fs_find("API.BIN")) == 0);
    tclear(); cmd("echo hello v2 > V2NOTE.TXT"); assert(fs_find("V2NOTE.TXT") >= 0);

    /* a disk that is too small for v2 is refused cleanly */
    { u32 keep = drv[0].sectors; drv[0].sectors = 10000; assert(!fs_install(0)); drv[0].sectors = keep; }

    /* ---- an old v1 disk must still mount, work and upgrade safely ---- */
    {
      u8 *dk = fakedisk[0]; memset(dk, 0, (size_t)20000 * 512);
      u8 *sb = dk + 512; memcpy(sb, "LEACTEDFS\x01", 10); u32 tot = 20000; memcpy(sb + 16, &tot, 4);
      u8 *dir = dk + 2 * 512; memcpy(dir, "LDIR", 4);
      struct fent *fe = (struct fent *)(dir + 4);
      strcpy(fe[0].name, "OLD1.TXT"); fe[0].size = 13; fe[0].used = 1; memcpy(dk + 8 * 512, "hello from v1", 13);
      strcpy(fe[1].name, "OLD2.BIN"); fe[1].size = 4096; fe[1].used = 1; for (int i = 0; i < 4096; i++) dk[(8 + 8) * 512 + i] = (u8)(i * 3);
      drive_probe(0); assert(drv[0].type == DT_LEACTED); fs_check(); fs_load();
      assert(fs_ver == 1 && fs_max_files == 15 && fs_slot_limit == 4096 && fs_count() == 2);
      assert(!memcmp(fsdata[fs_find("OLD1.TXT")], "hello from v1", 13) && fsdir[fs_find("OLD2.BIN")].size == 4096 && fsdata[fs_find("OLD2.BIN")][100] == (u8)300);
      int k = fs_create("V1NEW.TXT"); assert(k >= 0 && fs_store(k, big, 9000) == 0 && fsdir[k].size == 4096);   /* still capped at 4 KB */
      for (int i = 0; fs_count() < 15; i++) { char nm[24]; snprintf(nm, 24, "G%02d", i); assert(fs_create(nm) >= 0); }
      assert(fs_create("SIXTEENTH") < 0);
      tclear(); cmd("disk"); cmd("fsupgrade");                              /* writes real data into the old volume first */
      assert(fs_ver == 2); fs_load(); assert(fs_ver == 2 && fs_count() == 15);   /* upgraded: reloads as v2 */
      /* redo: rebuild the same v1 disk, then cut the power after every possible number of writes */
      static u8 *snap; if (!snap) snap = malloc((size_t)20000 * 512);
      memset(dk, 0, (size_t)20000 * 512); memcpy(sb, "LEACTEDFS\x01", 10); memcpy(sb + 16, &tot, 4); memcpy(dir, "LDIR", 4);
      strcpy(fe[0].name, "OLD1.TXT"); fe[0].size = 13; fe[0].used = 1; memcpy(dk + 8 * 512, "hello from v1", 13);
      strcpy(fe[1].name, "OLD2.BIN"); fe[1].size = 4096; fe[1].used = 1; for (int i = 0; i < 4096; i++) dk[(8 + 8) * 512 + i] = (u8)(i * 3);
      memcpy(snap, dk, (size_t)20000 * 512);
      int saw_fail = 0, saw_ok = 0;
      for (int K = 0; K < 12; K++) {
          memcpy(dk, snap, (size_t)20000 * 512); drive_probe(0); fs_check(); fs_load(); assert(fs_ver == 1);
          host_fail_after = K; int r = fs_upgrade(); host_fail_after = -1;
          fs_load();                                                          /* what the next boot would see */
          assert(fs_count() == 2 && !memcmp(fsdata[fs_find("OLD1.TXT")], "hello from v1", 13) && fsdata[fs_find("OLD2.BIN")][100] == (u8)300);
          if (r == 0) { assert(fs_ver == 1); saw_fail++; } else { assert(r == 1 && fs_ver == 2); saw_ok++; }
      }
      assert(saw_fail > 3 && saw_ok > 0);                                     /* both outcomes happened, never a half-way state */
    }
    /* fresh v2 install again for the rest of the tests */
    memset(fakedisk[0], 0, (size_t)20000 * 512); drive_probe(0); fs_check(); fs_load();
    assert(fs_install(0) && fs_ver == 2 && fs_on_disk);
    free(big);
    }


    /* ================= v7: terminal paths, FAT drives and the new commands ================= */
    {
    char hx[64]; long en; u8 *ex;
    is_root = 0; open_app(A_TERM); tclear();
    tclear(); cmd("ls D:"); assert(term_has("Documents") && term_has("<DIR>") && term_has("README.TXT") && term_has("Hello World.txt"));
    tclear(); cmd("ls Z:"); assert(term_has("Cannot use that drive"));
    tclear(); cmd("ls D:/nosuch"); assert(term_has("Not found: D:/nosuch"));
    tclear(); cmd("cat D:/README.TXT"); assert(term_has("Hello from a FAT drive!") && term_has("Second line."));
    tclear(); cmd("cat \"D:/Hello World.txt\""); assert(term_has("long name with spaces"));
    tclear(); cmd("cat d:\\documents\\deep\\x.txt"); assert(term_has("deep file"));
    tclear(); cmd("cat D:/Documents"); assert(term_has("That is a folder"));
    tclear(); cmd("cat D:/big.bin");                                        /* binary data prints safely */
    for (int r = 0; r < TB; r++) for (int c = 0; tg[r][c]; c++) assert((u8)tg[r][c] >= 32 && (u8)tg[r][c] < 127);
    tclear(); cmd("tree D:/Documents"); assert(term_has("deep\\") && term_has("More Stuff\\") && term_has("y.txt") && term_has("3 file(s), 2 folder(s)"));
    /* working folder */
    cmd("cd D:/Documents/deep"); assert(tcwd.drive == 1 && tcwd.depth == 2 && strstr(prompt(), "D:\\Documents\\deep\\>"));
    tclear(); cmd("pwd"); assert(term_has("D:\\Documents\\deep\\"));
    tclear(); cmd("ls"); assert(term_has("More Stuff") && term_has("x.txt") && term_has("1 file(s), 1 folder(s)"));
    tclear(); cmd("cat x.txt"); assert(term_has("deep file"));
    cmd("cd \"More Stuff\""); tclear(); cmd("cat y.txt"); assert(term_has("y"));
    cmd("cd ..\\.."); tclear(); cmd("pwd"); assert(term_has("D:\\Documents\\") && !strstr(prompt(), "deep"));
    cmd("cd .."); cmd("cd .."); assert(tcwd.depth == 0 && tcwd.drive == 1);
    tclear(); cmd("cd nosuch"); assert(term_has("Not found: nosuch"));
    tclear(); cmd("cd README.TXT"); assert(term_has("Not a folder"));
    tclear(); cmd("cat README.TXT"); assert(term_has("Hello from a FAT drive!"));          /* relative to D:\ */
    tclear(); cmd("cat C:README.TXT"); assert(term_has("Welcome to LeactedOS"));            /* drive prefix switches volume */
    cmd("cd"); assert(tcwd.drive < 0 && !strcmp(prompt(), "leacted> "));
    /* reading commands */
    tclear(); cmd("wc D:/README.TXT"); assert(term_has("2 lines  7 words  39 bytes"));
    tclear(); cmd("head -n 1 D:/README.TXT"); assert(term_has("Hello from") && !term_has("Second"));
    tclear(); cmd("tail -n 1 D:/README.TXT"); assert(term_has("Second line.") && !term_has("Hello from"));
    tclear(); cmd("tail D:/Many/F07.TXT"); assert(term_has("file 7"));
    tclear(); cmd("grep -n second D:/README.TXT"); assert(term_has("(no match)"));
    tclear(); cmd("grep -i -n second D:/README.TXT"); assert(term_has("2:Second line."));
    tclear(); cmd("grep -c Hello D:/README.TXT"); assert(term_has("1"));
    cmd("cd D:/Many"); tclear(); cmd("grep 7"); assert(term_has("F07.TXT:file 7") && term_has("F37.TXT:file 37") && !term_has("F08"));
    cmd("cd");
    ex = readfile("tests/out/exp_big.bin", &en);
    snprintf(hx, sizeof hx, "%02x %02x %02x %02x %02x %02x %02x %02x", ex[0], ex[1], ex[2], ex[3], ex[4], ex[5], ex[6], ex[7]);
    tclear(); cmd("hexdump D:/big.bin"); assert(term_has(hx) && term_has("(more: hexdump D:/big.bin 128)"));
    snprintf(hx, sizeof hx, "%02x %02x %02x %02x %02x %02x %02x %02x", ex[8000], ex[8001], ex[8002], ex[8003], ex[8004], ex[8005], ex[8006], ex[8007]);
    tclear(); cmd("hexdump D:/big.bin 8000"); assert(term_has("01f40") && term_has(hx));
    tclear(); cmd("hexdump D:/README.TXT 9999"); assert(term_has("Offset is past the end"));
    free(ex);
    /* cp / mv / touch (LeactedFS is the only writable place) */
    tclear(); cmd("cp D:/notes.md COPYNOTE.MD"); assert(fs_find("COPYNOTE.MD") >= 0 && !strncmp((char *)fsdata[fs_find("COPYNOTE.MD")], "# lowercase 8.3 name\n", 21));
    tclear(); cmd("cp D:/notes.md COPYNOTE.MD"); assert(term_has("exists. Use 'super'"));
    cmd("super"); tclear(); cmd("cp D:/notes.md COPYNOTE.MD"); assert(term_has("Saved")); cmd("super"); assert(!is_root);
    tclear(); cmd("cp D:/Many/F03.TXT C:"); assert(!strcmp((char *)fsdata[fs_find("F03.TXT")], "file 3\n"));
    tclear(); cmd("cp D:/notes.md E:/x"); assert(term_has("can only be copied into LeactedFS"));
    tclear(); cmd("cp D:/notes.md a\\b"); assert(term_has("Folder not found"));
    tclear(); cmd("cp nosuch X"); assert(term_has("Not found: nosuch"));
    tclear(); cmd("cp D:/Documents X"); assert(term_has("That is a folder"));
    tclear(); cmd("cp COPYNOTE.MD COPYNOTE.MD"); assert(term_has("same file"));
    ex = readfile("tests/out/exp_big.bin", &en);
    tclear(); cmd("cp D:/big.bin BIGCOPY.BIN"); assert(fsdir[fs_find("BIGCOPY.BIN")].size == 10000 && !memcmp(fsdata[fs_find("BIGCOPY.BIN")], ex, 10000)); free(ex);
    ex = readfile("tests/out/exp_huge.bin", &en);
    tclear(); cmd("cp F:/huge.bin HUGE.BIN"); assert(term_has("Copied the first 128 KB of 900000 bytes") && fsdir[fs_find("HUGE.BIN")].size == 131072 && !memcmp(fsdata[fs_find("HUGE.BIN")], ex, 131072)); free(ex);
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata); fs_load();             /* all of it is really on the disk */
    assert(fs_find("COPYNOTE.MD") >= 0 && fsdir[fs_find("HUGE.BIN")].size == 131072);
    tclear(); cmd("mv COPYNOTE.MD RENAMED.MD"); assert(term_has("Moved.") && fs_find("RENAMED.MD") >= 0 && fs_find("COPYNOTE.MD") < 0);
    memset(fsdir, 0, sizeof fsdir); memset(fsdata, 0, sizeof fsdata); fs_load(); assert(fs_find("RENAMED.MD") >= 0 && !strncmp((char *)fsdata[fs_find("RENAMED.MD")], "# lowercase", 11));
    tclear(); cmd("mv RENAMED.MD F03.TXT"); assert(term_has("already exists"));
    tclear(); cmd("mv nosuch X"); assert(term_has("Not found"));
    tclear(); cmd("rename RENAMED.MD C:AGAIN.MD"); assert(fs_find("AGAIN.MD") >= 0);
    tclear(); cmd("touch EMPTYNEW.TXT"); assert(fs_find("EMPTYNEW.TXT") >= 0 && fsdir[fs_find("EMPTYNEW.TXT")].size == 0);
    { const char *del[] = { "AGAIN.MD", "F03.TXT", "BIGCOPY.BIN", "HUGE.BIN", "EMPTYNEW.TXT" }; for (int q = 0; q < 5; q++) fs_delete(fs_find(del[q])); }
    /* history and scrollback */
    tclear(); cmd("history"); assert(term_has("touch EMPTYNEW.TXT") && term_has("rename RENAMED.MD C:AGAIN.MD") && nhist == NHIST);
    tclear(); cmd("tree D:/Many"); cmd("ls D:/Many"); cmd("ls D:/Many");
    assert(trow > TR + 20);
    raise_app(A_TERM); app_key(A_TERM, K_PGUP); assert(tscroll == TR - 3); frame_out("t41_term_scrollback.ppm");
    app_key(A_TERM, K_PGUP); app_key(A_TERM, K_PGUP); app_key(A_TERM, K_PGUP); assert(tscroll <= trow - TR + 1);
    app_key(A_TERM, K_PGDN); app_key(A_TERM, K_PGDN); app_key(A_TERM, K_PGDN); app_key(A_TERM, K_PGDN); app_key(A_TERM, K_PGDN); assert(tscroll == 0);
    app_key(A_TERM, K_PGUP); app_key(A_TERM, 'x'); assert(tscroll == 0);                    /* typing jumps back to the bottom */
    app_key(A_TERM, '\b');
    typestr("cat D:/Documents/deep/some-quite-long-name-that-goes-past-the-edge-of-the-window.txt"); raise_app(A_TERM); frame_out("t42_term_longline.ppm");
    for (int i = 0; i < 100; i++) app_key(A_TERM, '\b');
    cmd("cd D:/Documents/deep"); tclear(); cmd("ls"); raise_app(A_TERM); frame_out("t43_term_paths.ppm"); cmd("cd");
    }

    /* ================= v6: loadable apps (.lapp) ================= */
    {
    long hn, sn, dn;
    u8 *hello = readfile("sdk/out/hello.lapp", &hn), *snake = readfile("sdk/out/snake.lapp", &sn), *doodle = readfile("sdk/out/doodle.lapp", &dn);
    struct lapp_header h;
    assert(!lapp_check(hello, hn, &h) && !strcmp(h.name, "Hello") && h.win_w == 340 && h.win_h == 190 && h.nreloc > 0 && h.entry_off == 0);
    assert(!lapp_check(snake, sn, &h) && !strcmp(h.name, "Snake") && h.win_w == 320 && h.win_h == 248);
    assert(!lapp_check(doodle, dn, &h) && !strcmp(h.name, "Doodle") && h.bss_size > 30000);
    /* damaged / hostile files are refused with a clear message */
    u8 *bad = malloc(hn + 16);
    memcpy(bad, hello, hn); bad[0] ^= 1;               assert(!strcmp(lapp_check(bad, hn, &h), "Not a LeactedOS app (bad signature)"));
    memcpy(bad, hello, hn); bad[100] ^= 0x10;          assert(!strcmp(lapp_check(bad, hn, &h), "App file is damaged (checksum)"));
    memcpy(bad, hello, hn);                            assert(!strcmp(lapp_check(bad, hn - 3, &h), "App file is truncated"));
    assert(!strcmp(lapp_check(bad, 10, &h), "Not a LeactedOS app (file too small)"));
    memcpy(bad, hello, hn); bad[32] = 5; bad[33] = 0;  assert(!strcmp(lapp_check(bad, hn, &h), "App has a bad window size"));
    memcpy(bad, hello, hn); bad[8] = 99;               assert(!strcmp(lapp_check(bad, hn, &h), "App needs a newer LeactedOS"));
    memcpy(bad, hello, hn); bad[4] = 7;                assert(!strcmp(lapp_check(bad, hn, &h), "Unsupported app file version"));
    memcpy(bad, hello, hn); bad[12] = 0xFF; bad[13] = 0xFF; assert(!strcmp(lapp_check(bad, hn, &h), "App has a bad entry point"));
    memcpy(bad, hello, hn); bad[16] = 0xFF; bad[17] = 0xFF; assert(!strcmp(lapp_check(bad, hn, &h), "App is too big (64 KB limit)"));
    { /* big apps (API 2): flag + api_min 2, up to 12 MB; the same size without the flag is refused */
      u8 big[64 + 64]; memset(big, 0, sizeof big); struct lapp_header *bh = (struct lapp_header *)big;
      bh->magic = LAPP_MAGIC; bh->format = LAPP_FORMAT; bh->flags = LAPP_F_BIG; bh->api_min = 2; bh->entry_off = 0; bh->image_size = 64; bh->bss_size = 8u << 20;
      bh->win_w = 300; bh->win_h = 200; memcpy(bh->name, "Big", 4); bh->crc32 = lapp_crc32(big + 64, 64);
      struct lapp_header t2; assert(!lapp_check(big, sizeof big, &t2) && (t2.flags & LAPP_F_BIG));
      bh->flags = 0; assert(!strcmp(lapp_check(big, sizeof big, &t2), "App is too big (64 KB limit)"));
      bh->flags = LAPP_F_BIG; bh->bss_size = 13u << 20; assert(!strcmp(lapp_check(big, sizeof big, &t2), "App is too big (12 MB limit)"));
      bh->bss_size = 100; bh->api_min = 1; assert(!strcmp(lapp_check(big, sizeof big, &t2), "Bad big app (needs API 2)"));
      bh->api_min = 2; bh->flags = LAPP_F_BIG | 4; assert(!strcmp(lapp_check(big, sizeof big, &t2), "Unsupported app file version"));
      /* only one big app at a time; a small app still starts next to it */
      bh->flags = LAPP_F_BIG; bh->bss_size = 100; assert(!lapp_start(big, sizeof big, "BIG.LAPP", hello_main));
      assert(xapp[0].used && xapp[0].big && xapp[0].mem == app_big);
      assert(!strcmp(lapp_start(big, sizeof big, "BIG.LAPP", hello_main), "A big app is already running (only one at a time)"));
      assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main) && !xapp[1].big && xapp[1].mem == app_mem[1]);
      close_app(A_EXT0); close_app(A_EXT1); assert(!xapp[0].used && !xapp[1].used);
      assert(!lapp_start(big, sizeof big, "BIG.LAPP", hello_main)); close_app(A_EXT0); }
    { /* a relocation that points outside the image is caught while loading (CRC fixed up) */
      memcpy(bad, hello, hn); struct lapp_header t; lapp_check(bad, hn, &t);
      u8 *last = bad + LAPP_HDR_SIZE + t.image_size + (t.nreloc - 1) * 4; last[0] = 0xF0; last[1] = 0xFF;
      u32 c = lapp_crc32(bad + LAPP_HDR_SIZE, t.image_size + t.nreloc * 4); memcpy(bad + 28, &c, 4);
      assert(!lapp_check(bad, hn, &t));
      static u8 mem[LAPP_MAX_MEM]; assert(!strcmp(lapp_load(bad, &t, mem, 0x100000), "App has a bad relocation")); }
    /* relocation arithmetic: every listed word moves by exactly the base */
    { struct lapp_header t; lapp_check(hello, hn, &t);
      static u8 m0[LAPP_MAX_MEM], m1[LAPP_MAX_MEM];
      assert(!lapp_load(hello, &t, m0, 0) && !lapp_load(hello, &t, m1, 0x00400000));
      const u8 *rel = hello + LAPP_HDR_SIZE + t.image_size; int diff = 0;
      for (u32 i = 0; i < t.image_size; i++) if (m0[i] != m1[i]) diff++;
      assert(diff > 0);
      for (u32 i = 0; i < t.nreloc; i++) { u32 o = lapp_rd32(rel + i * 4); assert(lapp_rd32(m1 + o) - lapp_rd32(m0 + o) == 0x00400000); } }

    /* apps from the terminal */
    int hi = fs_create("HELLO.LAPP"); assert(hi >= 0 && fs_store(hi, hello, hn) >= 0);
    int si = fs_create("SNAKE.LAPP"); assert(si >= 0 && fs_store(si, snake, sn) >= 0);
    int bi = fs_create("BAD.LAPP");   assert(bi >= 0 && fs_store(bi, "this is not an app, just text, long enough to pass the size check.....", 64) >= 0);
    tclear(); cmd("apps"); assert(term_has("HELLO.LAPP") && term_has("SNAKE.LAPP"));
    tclear(); cmd("appinfo hello"); assert(term_has("Hello") && term_has("340x190"));
    tclear(); cmd("appinfo bad"); assert(term_has("Not a LeactedOS app"));
    tclear(); cmd("run nosuch"); assert(term_has("Not found: nosuch"));
    tclear(); cmd("run bad"); assert(term_has("Cannot run: Not a LeactedOS app") && !wins[A_EXT0].open);
    tclear(); cmd("run hello");                                    /* loads and opens a window (not executed on the PC test build) */
    assert(wins[A_EXT0].open && xapp[0].used && !strcmp(wins[A_EXT0].title, "Hello") && wins[A_EXT0].w == 346 && wins[A_EXT0].h == 190 + 6 + TITLE_H);
    tclear(); cmd("apps"); assert(term_has("Running:") && term_has("Hello"));
    close_app(A_EXT0); assert(!xapp[0].used && !wins[A_EXT0].open);

    /* real execution of the same sources (built natively for this test) through the real dispatcher */
    tclear();
    assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main));
    assert(wins[A_EXT0].open && top_app() == A_EXT0 && term_has("hello.lapp started"));
    int ex = CX(A_EXT0), ey = CY(A_EXT0);
    frame_out("t30_app_hello.ppm");
    click(ex + 100, ey + 190 - 30 + 5);                            /* Files button: app asks the kernel for the file list and logs */
    assert(term_has("hello.lapp: listed files"));
    app_key(A_EXT0, 'q');
    /* drag the window by its title bar */
    { int ox0 = wins[A_EXT0].x, oy0 = wins[A_EXT0].y;
      on_press(ox0 + 100, oy0 + 8); on_move_held(ox0 + 160, oy0 + 48); on_release();
      assert(wins[A_EXT0].x == ox0 + 60 && wins[A_EXT0].y == oy0 + 40); }
    /* minimise via the title bar button; the app keeps getting ticks */
    { int bx, by, bw, bh; min_rect(A_EXT0, &bx, &by, &bw, &bh); click(bx + 3, by + 3); assert(wins[A_EXT0].min); toggle_app(A_EXT0); assert(!wins[A_EXT0].min); }
    /* the app closes itself through the API */
    ex = CX(A_EXT0); ey = CY(A_EXT0);
    click(ex + 200, ey + 190 - 30 + 5);
    frame_out("t31_after_self_close.ppm");
    assert(!wins[A_EXT0].open && !xapp[0].used && term_has("hello.lapp closed"));

    /* kernel API rules */
    { u32 before = back[5 * W + 5]; xapi.rect(0, 0, 640, 480, 0x123456); assert(back[5 * W + 5] == before); }   /* drawing outside EV_DRAW does nothing */
    assert(xapi.file_write("T1.BIN", "abc", 3) == 0 && xapi.file_write("T1.BIN", "abcd", 4) == 0);
    { char b[8] = {0}; assert(xapi.file_read("t1.bin", b, 8) == 4 && !strcmp(b, "abcd")); assert(xapi.file_read("t1.bin", b, 2) == 2); }
    assert(xapi.file_read("NOPE", 0, 0) == -1 && xapi.file_write("X", "y", 200000) == -1);
    { char nm[24]; int k, found = 0; for (k = 0; k < FS_MAX; k++) if (xapi.file_name(k, nm, sizeof nm) >= 0 && !strcmp(nm, "T1.BIN")) found = 1; assert(found); }
    assert(xapi.file_delete("T1.BIN") == 0 && xapi.file_delete("T1.BIN") == -1);
    { /* hostile API arguments (what an app like crashtest does): nothing may crash or draw outside the window */
      xdraw = 1; xox = 100; xoy = 100; xcur = 0;
      static const int ex[] = { 0, 1, -1, 7, 640, 100000, -100000, 0x7fffffff, (int)0x80000000, 0x40000000, -0x40000000 };
      int ne = (int)(sizeof ex / sizeof ex[0]);
      for (int a = 0; a < ne; a++) for (int b = 0; b < ne; b++) {
          xapi.rect(ex[a], ex[b], ex[b], ex[a], 0xFF00FF); xapi.frame(ex[a], ex[b], ex[a], ex[b], 1); xapi.line(ex[a], ex[b], ex[b], ex[a], 2);
          xapi.circle(ex[a], ex[b], ex[b], 3); xapi.pixel(ex[a], ex[b], 4);
          xapi.text(ex[a], ex[b], "hi", 5); xapi.text_scaled(ex[a], ex[b], "hi", 6, ex[b]); xapi.button(ex[a], ex[b], ex[b], ex[a], "b", ex[a]);
          xapi.blit(ex[a], ex[b], ex[b], ex[a], 0); xapi.blit_scaled(ex[a], ex[b], ex[b], ex[a], 0, ex[a], ex[b]);
          static u32 px[16]; xapi.blit_scaled(ex[a], ex[b], ex[b], ex[a], px, 4, 4); xapi.blit(ex[a], ex[b], 4, 4, px);
          xapi.set_size(ex[a], ex[b]); xapi.screen_size(0, 0);
      }
      xapi.text(0, 0, 0, 1); xapi.text_scaled(0, 0, 0, 1, 1); xapi.button(0, 0, 10, 10, 0, 0); xapi.set_title(0); xapi.log(0);
      xapi.file_read(0, 0, 0); xapi.file_write(0, 0, 0); xapi.file_delete(0); xapi.file_name(-5, 0, 0); xapi.file_name(1 << 30, 0, 0);
      xapi.bigfile_open(0); xapi.bigfile_read(-1, 0, 0, 0); xapi.bigfile_read(99, 0, 0, 0); xapi.bigfile_size(-7); xapi.bigfile_close(1000); xapi.beep(0, 0); xapi.beep(0xffffffffu, 0xffffffffu);
      xapi.key_held(-1); xapi.key_held(100000);
      xdraw = 0; xcur = -1; wins[A_EXT0].w = 200; wins[A_EXT0].h = 100; }
    { /* big files (API 2): any size, read at any offset, from FAT drives (root and first-level folders) or the LeactedFS root */
      int sg, sd; u8 *keep = fakedisk[3]; u32 keeps = fakesect[3];
      fakedisk[3] = loadimg("tests/out/bigfat.img", &fakesect[3]); drv[3].sectors = fakesect[3]; drive_probe(3);
      u8 *game = slurp("tests/out/exp_game.wad", &sg), *d1 = slurp("tests/out/exp_doom1.wad", &sd);
      int h = xapi.bigfile_open("game.wad"), h2 = xapi.bigfile_open("DOOM1.WAD");
      assert(h >= 0 && h2 >= 0 && h != h2 && xapi.bigfile_size(h) == (u32)sg && xapi.bigfile_size(h2) == (u32)sd);
      static u8 buf[300000];
      assert(xapi.bigfile_read(h, 0, buf, 100) == 100 && !memcmp(buf, game, 100));
      assert(xapi.bigfile_read(h, 123457, buf, 70001) == 70001 && !memcmp(buf, game + 123457, 70001));          /* starts mid-cluster, crosses clusters */
      assert(xapi.bigfile_read(h, 5999000, buf, 5000) == 1000 && !memcmp(buf, game + 5999000, 1000));            /* clipped at the end */
      assert(xapi.bigfile_read(h, 6000000, buf, 10) == 0);
      assert(xapi.bigfile_read(h, 4096, buf, 4096) == 4096 && !memcmp(buf, game + 4096, 4096));                  /* backwards after a far read: restarts the chain */
      for (u32 o = 0; o < 3400000; o += 299989) { assert(xapi.bigfile_read(h2, o, buf, 100000) == 100000 && !memcmp(buf, d1 + o, 100000)); }
      for (int k = 0; k < 40; k++) { u32 o = (u32)(k * 7919u * 131u) % (u32)(sg - 3000); assert(xapi.bigfile_read(h, o, buf, 3000) == 3000 && !memcmp(buf, game + o, 3000)); }
      assert(xapi.bigfile_open("nothere.wad") < 0);
      xapi.bigfile_close(h); xapi.bigfile_close(h2); assert(xapi.bigfile_size(h) == 0);
      { int hs[5], n = 0; for (int k = 0; k < 5; k++) hs[k] = xapi.bigfile_open("game.wad"); for (int k = 0; k < 5; k++) if (hs[k] >= 0) { n++; xapi.bigfile_close(hs[k]); } assert(n == 4); }
      assert(xapi.file_write("SMALLWAD.BIN", "0123456789", 10) == 0);
      h = xapi.bigfile_open("smallwad.bin"); assert(h >= 0 && xapi.bigfile_size(h) == 10 && xapi.bigfile_read(h, 3, buf, 100) == 7 && !memcmp(buf, "3456789", 7)); xapi.bigfile_close(h);
      xapi.file_delete("SMALLWAD.BIN");
      assert(xapi.key_held(0x1D) == 0); kbd_scancode(0x1D); assert(xapi.key_held(0x1D) == 1); kbd_scancode(0x9D); assert(xapi.key_held(0x1D) == 0);
      kbd_scancode(0xE0); kbd_scancode(0x48); assert(xapi.key_held(0x80 | 0x48) == 1 && xapi.key_held(0x48) == 0); kbd_scancode(0xE0); kbd_scancode(0xC8); assert(xapi.key_held(0x80 | 0x48) == 0);
      while (kq_pop()) {}
      free(game); free(d1); free(fakedisk[3]); fakedisk[3] = keep; fakesect[3] = keeps; drv[3].sectors = keeps; drive_probe(3); }
    { /* mouse (API 3, v26 "Mousey"): wheel packets, relative motion, capture, Ctrl+Alt */
      while (kq_pop()) {}
      xcur = -1; xapi.mouse_capture(1); assert(mcap_want == -1);                 /* outside an app call: ignored */
      xapi.mouse_rel(0, 0); xapi.mouse_buttons(); xapi.mouse_wheel();
      assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main));
      int a = top_app(); assert(a >= A_EXT0 && wins[a].open); xcur = a - A_EXT0;
      msize = 4; mcyc = 0; mrel_x = mrel_y = mrel_w = 0;
      mouse_byte(0x08); mouse_byte(5); mouse_byte(3); mouse_byte(0x01);          /* right 5, up 3, wheel byte +1 = scrolled down */
      { int dx = 99, dy = 99; xapi.mouse_rel(&dx, &dy); assert(dx == 5 && dy == -3); xapi.mouse_rel(&dx, &dy); assert(dx == 0 && dy == 0); }
      assert(xapi.mouse_wheel() == -1 && xapi.mouse_wheel() == 0);
      mouse_byte(0x0F); mouse_byte(0); mouse_byte(0); mouse_byte(0x0F);          /* left+right+middle held, wheel -1 = scrolled up */
      assert(xapi.mouse_buttons() == 7 && xapi.mouse_wheel() == 1);
      mouse_byte(0x08); mouse_byte(0); mouse_byte(0); mouse_byte(0); assert(xapi.mouse_buttons() == 0);
      for (int i = 0; i < 2000; i++) { mouse_byte(0x08); mouse_byte(127); mouse_byte(127); mouse_byte(0); }
      { int dx, dy; xapi.mouse_rel(&dx, &dy); assert(dx == 100000 && dy == -100000); }       /* piles up, but stays bounded */
      mx = 200; my = 200;
      int sx = mx, sy = my;
      assert(!mouse_captured());
      xapi.mouse_capture(1); assert(mcap_want == a && mouse_captured());
      mouse_byte(0x08); mouse_byte(20); mouse_byte(10); mouse_byte(0);
      assert(mx == sx && my == sy);                                               /* the arrow stays where it is */
      { int dx, dy; xapi.mouse_rel(&dx, &dy); assert(dx == 20 && dy == -10); }
      mx = wins[a].x + 40; my = wins[a].y + 8; mbtn = 1; os_events();           /* a press on the title bar must not start a drag */
      assert(drag_app < 0 && mcap_want == a && mouse_captured());
      mbtn = 0; os_events(); frame_out("t70_mouse_captured.ppm");
      kbd_scancode(0x1D); kbd_scancode(0x38); os_events();                      /* Ctrl+Alt takes the mouse back */
      assert(!mouse_captured() && mcap_off && mcap_want == a); frame_out("t71_mouse_released.ppm");
      kbd_scancode(0x9D); kbd_scancode(0xB8); os_events(); assert(!mouse_captured());
      mx = 200; my = 200; mouse_byte(0x08); mouse_byte(7); mouse_byte(0); mouse_byte(0);
      assert(mx == 207);                                                          /* the arrow moves again */
      mx = wins[a].x + 50; my = wins[a].y + 60; mbtn = 1; os_events(); mbtn = 0; os_events();
      assert(!mcap_off && mouse_captured());                                      /* clicking the window captures again */
      assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main) && top_app() != a); /* another window on top: the arrow is free */
      assert(!mouse_captured());
      close_app(top_app()); assert(top_app() == a && mouse_captured());
      xapi.mouse_capture(0); assert(mcap_want == -1 && !mouse_captured());
      xapi.mouse_capture(1); close_app(a); assert(mcap_want == -1 && !mouse_captured());   /* closing gives the mouse back */
      xcur = -1; msize = 3; mcyc = 0; mrel_x = mrel_y = mrel_w = 0; mx = 320; my = 240; mbtn = 0; os_events(); while (kq_pop()) {} }
    assert(xapi.size == sizeof(struct leact_api) && xapi.version == LAPP_API_VERSION);
    { u32 a = xapi.rand(), b = xapi.rand(); assert(a != b); }

    /* four at once, the fifth is refused, a freed slot can be reused */
    for (int i = 0; i < 4; i++) assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main));
    assert(xapp[0].used && xapp[3].used);
    assert(!strcmp(lapp_start(hello, hn, "HELLO.LAPP", hello_main), "Too many apps running (4 at most)"));
    frame_out("t32_four_apps.ppm");
    { open_app(A_TASK); tsel = A_EXT1; int tw = CX(A_TASK), ty = CY(A_TASK);
      frame_out("t33_taskmgr_apps.ppm");
      click(tw + 6 + 10, ty + 166 + 5);                            /* End Task */
      assert(!xapp[1].used && !wins[A_EXT1].open && xapp[2].used);
      close_app(A_TASK); }
    assert(!lapp_start(snake, sn, "SNAKE.LAPP", snake_main) && xapp[1].used && !strcmp(wins[A_EXT1].title, "Snake"));
    for (int s = 0; s < N_EXT; s++) if (wins[A_EXT0 + s].open) close_app(A_EXT0 + s);
    for (int s = 0; s < N_EXT; s++) assert(!xapp[s].used);

    /* Snake: tick-driven, keyboard-driven */
    assert(!lapp_start(snake, sn, "SNAKE.LAPP", snake_main));
    for (int i = 0; i < 20; i++) { app_key(top_app(), K_DOWN); ticks += 3; os_draw(); }
    frame_out("t34_app_snake.ppm");
    for (int i = 0; i < 300; i++) { ticks += 3; os_draw(); }       /* runs into a wall */
    frame_out("t35_snake_over.ppm");
    close_app(A_EXT0);

    /* Doodle: mouse press, drag and release reach the app */
    assert(!lapp_start(doodle, dn, "DOODLE.LAPP", doodle_main));
    ex = CX(A_EXT0); ey = CY(A_EXT0);
    click(ex + 8 + 2 * 22 + 4, ey + 10);                           /* pick red */
    on_press(ex + 8 + 18, ey + 32 + 20); on_move_held(ex + 8 + 60, ey + 32 + 20); on_move_held(ex + 8 + 60, ey + 32 + 70); on_release();
    click(ex + 8 + 5 * 22 + 4, ey + 10);                           /* pick green */
    on_press(ex + 8 + 100, ey + 32 + 40); on_move_held(ex + 8 + 150, ey + 32 + 90); on_release();
    xapp_tick(); os_draw();
    assert(back[(ey + 32 + 20) * W + ex + 8 + 40] == 0xE03030);
    assert(back[(ey + 32 + 50) * W + ex + 8 + 60] == 0xE03030);
    assert(back[(ey + 32 + 65) * W + ex + 8 + 125] == 0x30B040);
    assert(back[(ey + 32 + 110) * W + ex + 8 + 200] == 0xFFFFFF);
    frame_out("t36_app_doodle.ppm");
    close_app(A_EXT0);

    /* File Manager -> Open With -> Run as app, from LeactedFS and from a FAT drive */
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/apps.img", &fakesect[3]); drive_probe(3);
    assert(drv[3].type == DT_FAT);
    tclear(); cmd("run F:/hello.lapp"); assert(xapp[0].used && !strcmp(wins[A_EXT0].title, "Hello")); close_app(A_EXT0);
    tclear(); cmd("appinfo F:/snake"); assert(term_has("Snake") && term_has("320x248"));
    tclear(); cmd("run F:/README.TXT"); assert(term_has("Cannot run: Not a LeactedOS app"));
    open_app(A_FILES); fm_pick_drive(0);
    assert(find_ent("HELLO.LAPP") >= 0); fm_sel = find_ent("BAD.LAPP"); fm_open_sel();
    assert(wins[A_OPENWITH].open && ow_rec == 3 && ow_sel == 3);
    ow_launch(); assert(wins[A_OPENWITH].open && !strcmp(ow_msg, "Not a LeactedOS app (bad signature)"));
    frame_out("t37_openwith_error.ppm");
    ow_key(K_UP); assert(ow_sel == 2); ow_key(K_DOWN); assert(ow_sel == 3); ow_key(K_DOWN); assert(ow_sel == 4); ow_key(K_DOWN); assert(ow_sel == 4); ow_key(K_UP); assert(ow_sel == 3);
    close_app(A_OPENWITH);
    fm_sel = find_ent("HELLO.LAPP"); fm_open_sel(); assert(ow_rec == 3);
    frame_out("t38_openwith_app.ppm");
    ow_launch(); assert(!wins[A_OPENWITH].open && xapp[0].used && wins[A_EXT0].open);
    close_app(A_EXT0);
    fm_pick_drive(3); assert(find_ent("snake.lapp") >= 0 && find_ent("README.TXT") >= 0);
    fm_sel = find_ent("snake.lapp"); fm_open_sel(); assert(ow_rec == 3 && ow_ref.kind == 2);
    ow_launch(); assert(xapp[0].used && !strcmp(wins[A_EXT0].title, "Snake"));
    close_app(A_EXT0);
    fm_sel = find_ent("README.TXT"); fm_open_sel(); assert(ow_rec == 0);
    ow_sel = 3; ow_launch(); assert(!strcmp(ow_msg, "Not a LeactedOS app (bad signature)")); close_app(A_OPENWITH);
    /* the same app window in the other themes */
    assert(!lapp_start(hello, hn, "HELLO.LAPP", hello_main));
    theme_apply(TH_UNITY); frame_out("t39_unity_app.ppm");
    theme_apply(TH_KDE); frame_out("t40_kde_app.ppm");
    theme_apply(TH_XP);
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    free(hello); free(snake); free(doodle); free(bad);
    }


    /* ---- Leact-get ---- */
    {
    is_root = 0; open_app(A_TERM); tclear();
    memset(fakedisk[0], 0, (size_t)20000 * 512); drive_probe(0); fs_check(); fs_load();
    /* no repository anywhere */
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/norepo.img", &fakesect[3]); drive_probe(3);
    tclear(); cmd("leact-get list"); assert(term_has("No repository found"));
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/badindex.img", &fakesect[3]); drive_probe(3);
    tclear(); cmd("leact-get list"); assert(term_has("missing LEACT-REPO"));
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/repo.img", &fakesect[3]); drive_probe(3);
    tclear(); cmd("leact-get"); assert(term_has("leact-get install NAME"));
    tclear(); cmd("leact-get repo"); assert(term_has("Repository: F:"));
    tclear(); cmd("leact-get list"); assert(term_has("5 app(s)") && term_has("Classic snake") && term_has("skipped 1 bad"));
    assert(!term_has("bad name"));
    tclear(); cmd("leact-get info snake"); assert(term_has("version 1.1") && term_has("Installed: no"));
    tclear(); cmd("leact-get info nosuch"); assert(term_has("No app called nosuch"));
    tclear(); cmd("leact-get install snake"); assert(term_has("Installed snake. Start it with: run snake"));
    assert(fs_find("snake.lapp") >= 0);
    tclear(); cmd("leact-get install SNAKE"); assert(term_has("already installed and up to date"));
    tclear(); cmd("leact-get hello"); assert(term_has("Installed hello"));
    tclear(); cmd("leact-get install broken"); assert(term_has("Could not install broken"));
    assert(fs_find("broken.lapp") < 0);
    tclear(); cmd("leact-get install ghost"); assert(term_has("Could not install ghost"));
    tclear(); cmd("leact-get install nosuch"); assert(term_has("No app called nosuch"));
    tclear(); cmd("leact-get list"); assert(term_has("* hello") && term_has("* snake") && !term_has("* doodle"));
    tclear(); cmd("run snake"); assert(xapp[0].used && !strcmp(wins[A_EXT0].title, "Snake")); close_app(A_EXT0);
    tclear(); cmd("apps"); assert(term_has("SNAKE.LAPP") && term_has("HELLO.LAPP"));
    /* update: a repository whose hello package is different must not clobber the installed one if it is invalid */
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/repo_bad.img", &fakesect[3]); drive_probe(3);
    tclear(); cmd("leact-get update"); assert(term_has("hello:") || term_has("up to date"));
    assert(fs_find("hello.lapp") >= 0);
    tclear(); cmd("run hello"); assert(xapp[0].used); close_app(A_EXT0);
    tclear(); cmd("leact-get update doodle"); assert(term_has("not installed"));
    /* remove */
    tclear(); cmd("leact-get remove snake"); assert(term_has("Removed snake.lapp") || term_has("Removed SNAKE.LAPP"));
    assert(fs_find("snake.lapp") < 0);
    tclear(); cmd("leact-get remove snake"); assert(term_has("snake is not installed"));
    /* choose a repository by path */
    tclear(); cmd("leact-get repo F:/pkg"); assert(term_has("No leact-repo.txt"));
    tclear(); cmd("leact-get repo F:/"); assert(term_has("Repository: F:"));
    tclear(); cmd("leact-get repo F:/hello.lapp"); assert(term_has("Not a folder") || term_has("Not found"));
    tclear(); cmd("leact-get list"); frame_out("t44_leactget.ppm");
    tclear(); cmd("leact-get install snake"); cmd("leact-get install hello"); frame_out("t45_leactget_install.ppm");
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    }

    /* ---- networking: terminal commands and the Browser, against the fake network ---- */
    {
    is_root = 0;
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    open_app(A_TERM); tclear();
    memset(fakedisk[0], 0, (size_t)20000 * 512); drive_probe(0); fs_check(); fs_load();
    tclear(); cmd("ifconfig"); assert(term_has("No network card"));
    tclear(); cmd("ping local.test"); assert(term_has("No network card"));
    tclear(); cmd("wget http://local.test/"); assert(term_has("-nic user,model=rtl8139"));
    open_app(A_BROWSER); br_go("local.test", 1); assert(!br_wait); assert(!strcmp(br_url, "local.test")); close_app(A_BROWSER);
    /* plug in the card */
    host_nic_on = 1; net_init(); assert(net_have_nic && dhcp_state == 1);
    net_steps(30); assert(dhcp_state == 3 && net_ip == cli_ip);
    open_app(A_TERM); tclear();
    cmd("ifconfig"); assert(term_has("10.0.2.15") && term_has("bound") && term_has("52:54:00:12:34:56") && term_has("10.0.2.2") && term_has("10.0.2.3"));
    tclear(); cmd("nslookup example.test"); assert(tjob); assert(net_idle(2000) >= 0); assert(term_has("93.184.216.34"));
    tclear(); cmd("nslookup nosuch.test"); net_idle(2000); assert(term_has("Host not found: nosuch.test"));
    tclear(); cmd("ping local.test"); assert(tjob == TJ_PING);
    assert(net_idle(3000) >= 0); assert(term_has("Pinging local.test [10.0.2.100]") && term_has("4 sent, 4 received"));
    tclear(); cmd("ping 10.0.2.200"); for (int i = 0; i < 3000 && tjob; i++) net_steps(1);
    assert(!tjob && term_has("Request timed out") && term_has("4 sent, 0 received"));
    tclear(); cmd("ping"); assert(term_has("Usage: ping")); assert(!tjob);
    tclear(); cmd("dhcp"); assert(tjob == TJ_DHCP); net_idle(2000); assert(term_has("Address 10.0.2.15"));
    /* typing while a job runs is ignored; Ctrl+C stops it */
    tclear(); cmd("ping 10.0.2.200"); typestr("abc"); assert(ilen == 0); app_key(A_TERM, 3); assert(!tjob && term_has("^C"));
    for (int i = 0; i < 200; i++) net_steps(1);
    tclear(); cmd("wget http://local.test/app.bin payload.bin"); assert(tjob == TJ_WGET);
    tclear(); { char *av[] = { "ping", "x" }; cmd_ping(av, 2); } assert(term_has("busy")); app_key(A_TERM, 3); assert(!tjob);
    tclear(); cmd("wget http://local.test/app.bin payload.bin"); assert(net_idle(3000) >= 0);
    assert(term_has("Saved PAYLOAD.BIN (3000 bytes)")); { int i = fs_find_in(dl_folder(), "payload.bin"); assert(i >= 0 && fsdir[i].size == 3000); for (int k = 0; k < 3000; k++) assert(fsdata[i][k] == pat(k)); }
    tclear(); cmd("wget http://local.test/final"); net_idle(3000); assert(term_has("Saved FINAL (18 bytes)"));
    tclear(); cmd("wget http://local.test/"); net_idle(3000); assert(term_has("Saved INDEX.HTML") || term_has("Saved index.html"));
    tclear(); cmd("wget http://local.test/big"); net_idle(5000); assert(term_has("Saved BIG (100000 bytes)"));
    tclear(); cmd("wget http://local.test/missing"); net_idle(3000); assert(term_has("answered 404"));
    tclear(); cmd("wget http://nosuch.test/x"); net_idle(5000); assert(term_has("Failed: Host not found"));
    http_proxy_on = 0; tclear(); cmd("wget https://local.test/x"); net_idle(100); assert(tjob == TJ_WGET && http_tls); app_key(A_TERM, 3); assert(!tjob); http_proxy_on = 1;
    tclear(); cmd("wget"); assert(term_has("Usage: wget"));
    fs_check();

    /* ---- the Browser window (LeactWeb: real layout, boxes, forms, images) ---- */
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    open_app(A_BROWSER); raise_app(A_BROWSER);
    assert(!strcmp(br_url, "about:home") && br_focus && w_html >= 0 && bt_has("LeactedOS"));
    assert(!strcmp(br_title, "LeactedOS Browser") && !strcmp(wins[A_BROWSER].title, "LeactedOS Browser - Browser"));
    frame_out("t46_browser_home.ppm");
    typestr_to(A_BROWSER, "local.test/page"); app_key(A_BROWSER, '\n'); assert(br_wait);
    assert(net_idle(3000) >= 0); assert(!br_wait && !strcmp(br_url, "http://local.test/page"));
    assert(!strcmp(br_title, "Test & Demo Page"));
    { const char *nd[]={"Big Heading","absolute link","relative link","First item","Second <item> \"quoted\" AB"}; for(int i=0;i<5;i++) if(!bt_has(nd[i])) fprintf(stderr,"MISSING %s\n",nd[i]); }
    assert(bt_has("Big Heading") && bt_has("absolute link") && bt_has("relative link") && bt_has("First item") && bt_has("Second <item> \"quoted\" AB"));
    assert(bt_has("One") && bt_has("Two") && bt_has("preformatted   text") && bt_has("alpha") && bt_has("dash--end") && bt_has("\"quotes\""));
    assert(!bt_has("not shown") && !bt_has("color: red") && !bt_has("document.write"));
    frame_out("t47_browser_page.ppm");
    { int l = bfind_link("/final"); assert(l >= 0); bclick(l); }
    assert(br_wait); assert(net_idle(3000) >= 0); assert(!strcmp(br_url, "http://local.test/final") && bt_has("final page") && br_nh == 2);
    app_key(A_BROWSER, '\b'); assert(br_wait); net_idle(3000); assert(!strcmp(br_url, "http://local.test/page") && br_nh == 1);
    app_key(A_BROWSER, '\b'); assert(!br_wait && !strcmp(br_url, "about:home") && br_nh == 0);
    app_key(A_BROWSER, '\b'); assert(!br_wait && !strcmp(br_url, "about:home"));
    br_go("http://local.test/page", 1); net_idle(3000); assert(bt_has("Big Heading") && br_nh == 1);
    br_focus = 1; br_sel = 1; typestr_to(A_BROWSER, "http://local.test/plain"); app_key(A_BROWSER, '\n'); net_idle(3000);
    assert(bt_has("line one") && !strcmp(wins[A_BROWSER].title, "Browser"));
    br_go("http://local.test/app.bin", 1); net_idle(3000); assert(bt_has("not a web page") && bt_has("Saved APP.BIN (3000 bytes)") && fs_find_in(dl_folder(), "app.bin") >= 0);
    br_go("http://nosuch.test/", 1); net_idle(6000); assert(bt_has("Cannot open this page") && bt_has("Host not found"));
    frame_out("t48_browser_error.ppm");
    http_proxy_on = 0; br_go("https://local.test/", 1); net_idle(100); assert(br_wait && http_tls); br_stop(); assert(!br_wait); http_proxy_on = 1;
    br_go("http://local.test/redir", 1); net_idle(3000); assert(!strcmp(br_url, "http://local.test/final"));
    { char u[330]; br_search_url(u, sizeof u, "hello world & more"); assert(!strcmp(u, "http://frogfind.com/?q=hello+world+%26+more")); }
    br_go("http://local.test/big", 1); net_steps(3); assert(br_wait); app_key(A_BROWSER, K_ESC); assert(!br_wait && !http_active()); assert(!strcmp(br_status, "Stopped"));
    net_steps(200);
    br_go("http://local.test/final", 1); net_idle(3000); assert(bt_has("final page"));
    br_go("http://local.test/huge", 1); net_idle(20000); assert(!br_wait && !strcmp(br_url, "http://local.test/huge") && w_doc_h > 0);   /* 250 KB without a space: no crash */
    { static char tall[60000]; int o = sprintf(tall, "<html><body>"); for (int i = 0; i < 300; i++) o += sprintf(tall + o, "<p>paragraph number %d of the tall page</p>", i);
      fake_add_file("/tall.html", (const u8 *)tall, o); }
    br_go("http://local.test/tall.html", 1); net_idle(6000); assert(w_doc_h > 1000 && br_maxscroll() > 0);
    br_focus = 0; br_scroll = 0; app_key(A_BROWSER, K_DOWN); assert(br_scroll > 0); app_key(A_BROWSER, K_END); assert(br_scroll == br_maxscroll()); app_key(A_BROWSER, K_HOME); assert(br_scroll == 0);
    app_key(A_BROWSER, K_UP); assert(br_scroll == 0);
    app_key(A_BROWSER, K_PGDN); assert(br_scroll > 100); app_key(A_BROWSER, K_PGUP); assert(br_scroll < br_maxscroll()); app_key(A_BROWSER, K_HOME);
    frame_out("t49_browser_long.ppm");

    /* ---- CSS, flexbox, forms, images, JavaScript ---- */
    {
      static const char css_page[] =
        "<html><head><title>CSS test</title><style>\n"
        "body { background: #202030; color: #e0e0e0; margin: 0 }\n"
        ".row { display: flex; gap: 10px; padding: 8px; background: #333355; border-radius: 6px }\n"
        ".c { flex: 1; padding: 10px; background: #ffcc00; color: #000 }\n"
        ".gone { display: none }\n"
        "a { color: orange; text-decoration: none }\n"
        "</style></head><body>"
        "<div class=row><div class=c id=a>A</div><div class=c id=b>B</div><div class=c id=c>C</div></div>"
        "<p class=gone>You cannot see this</p><p id=p style=\"color:#123456\">inline style</p>"
        "<form action=\"/echo\" method=get><input id=name name=name value=\"Bob\"><input id=ok type=checkbox name=ok checked>"
        "<select name=sel><option value=1>One<option value=2 selected>Two</select><button id=go>Send</button></form>"
        "<img id=im src=\"/pic.png\" alt=\"a pic\"><img id=ij src=\"/pic.jpg\"><img id=ig src=\"/pic.gif\"><img id=ib src=\"/pic.bmp\">"
        "</body></html>";
      fake_add_file("/css.html", (const u8 *)css_page, (int)strlen(css_page));
      int pn, jn, gn, bn; u8 *png = slurp("tests/pages/pic.png", &pn), *jpg = slurp("tests/pages/pic.jpg", &jn), *gif = slurp("tests/pages/pic.gif", &gn), *bmp = slurp("tests/pages/pic.bmp", &bn);
      fake_add_file("/pic.png", png, pn); fake_add_file("/pic.jpg", jpg, jn); fake_add_file("/pic.gif", gif, gn); fake_add_file("/pic.bmp", bmp, bn); (void)0;
      static const char echo[] = "<html><body><p>echo page</p></body></html>";
      fake_add_file("/echo", (const u8 *)echo, (int)strlen(echo));
      br_go("http://local.test/css.html", 1); net_idle(30000);
      assert(!br_wait && bt_has("inline style") && !bt_has("cannot see"));
      { int a = bid("a"), b = bid("b"), c = bid("c");
        assert(wn[a].w > 150 && wn[a].w == wn[b].w && abs(wn[b].w - wn[c].w) <= 1 && wn[a].y == wn[b].y && wn[b].x > wn[a].x + wn[a].w); }   /* flex row with gap */
      assert(wn[bid("p")].s.color == 0xFF123456u || (wn[bid("p")].s.color & 0xFFFFFF) == 0x123456);
      assert(wn[bid("im")].cwid == 130 && wn[bid("im")].chei == 90 && wn[bid("im")].ex > 0);       /* PNG decoded */
      assert(wn[bid("ij")].cwid == 130 && wn[bid("ig")].cwid == 130 && wn[bid("ib")].cwid == 130 && wn[bid("ij")].ex > 0 && wn[bid("ig")].ex > 0 && wn[bid("ib")].ex > 0);
      frame_out("t50_css.ppm");
      /* forms: edit the text field, tick the box, submit */
      { int nm = bid("name"); bclick(nm); assert(w_foc == nm); typestr_to(A_BROWSER, "by"); assert(!strcmp(br_status, br_status));
        bclick(bid("ok")); assert(!(wn[bid("ok")].fl & WF_CHECKED));

        bclick(bid("go")); assert(br_wait); net_idle(3000); assert(bt_has("echo page") && strstr(br_url, "/echo?") && strstr(br_url, "name=Bobby") && !strstr(br_url, "ok=") && strstr(br_url, "sel=2")); }
      /* the old pages without CSS still work: link colour is the UA blue */
      br_show_html("<html><body><h1>Plain</h1><p>text <a href=\"/a\">link</a></p></body></html>", "about:plain");
      assert(bt_has("Plain") && bt_has("link"));
      /* hostile input must not crash */
      { static char big[300000]; int o = 0; o += sprintf(big + o, "<style>");
        for (int i = 0; i < 3000; i++) o += sprintf(big + o, ".a%d b%d{color:#%06x}", i, i, i * 77);
        o += sprintf(big + o, "</style>");
        for (int i = 0; i < 300; i++) o += sprintf(big + o, "<div class=a%d id=i%d style='color:red;;:;background:'>", i, i);
        o += sprintf(big + o, "deep text");
        br_show_html(big, "about:deep"); assert(bt_has("deep text")); }
    }
    {
      static const char js_page[] =
        "<html><head><title>JS test</title>"
        "<link rel=\"stylesheet\" href=\"/site.css\">"
        "<style>.hl{color:#ff0000;font-weight:bold} #hid{display:none}</style>"
        "<script src=\"/lib.js\"></script></head><body>"
        "<h2 id=\"head\">Counter</h2><p id=\"out\">count: 0</p>"
        "<button id=\"btn\" onclick=\"inc()\">Add one</button> "
        "<button id=\"red\" onclick=\"document.getElementById('out').className='hl'\">Make red</button>"
        "<div id=\"hid\">secret box</div>"
        "<button id=\"rev\" onclick=\"document.getElementById('hid').style.display='block'\">Reveal</button>"
        "<ul id=\"list\"><li>one</li></ul><button id=\"add\" onclick=\"addItem()\">Add item</button>"
        "<p id=\"ticker\">tick 0</p><p id=\"sync\">before</p>"
        "<script>document.write('<p>written at load</p>');</script><p id=\"ext\">ext none</p>"
        "<script>var n = 0;"
        "function inc() { n++; document.getElementById('out').textContent = 'count: ' + n; }"
        "function addItem() { var li = document.createElement('li'); li.textContent = 'item ' + (document.getElementsByTagName('li').length + 1); document.getElementById('list').appendChild(li); }"
        "var t = 0; setInterval(function () { t++; document.getElementById('ticker').innerHTML = 'tick ' + t; }, 500);"
        "document.getElementById('sync').innerHTML = '<b>after</b> script ' + (2 + 3) * 4 + ' ' + libdouble(21);"
        "document.getElementById('ext').textContent = 'ext ' + EXTVAL;"
        "var data = [3, 1, 2].sort().map(function (x) { return x * x; }).join('-'); console.log('data ' + data);"
        "</script><p id=\"bad\">after bad script</p><script>this is not valid js(</script><script>nosuchfunction();</script>"
        "</body></html>";
      fake_add_file("/jspage.html", (const u8 *)js_page, (int)strlen(js_page));
      fake_add_file("/site.css", (const u8 *)"body{background:#101830;color:#ddeeff} h2{color:#ffcc00}", 56);
      fake_add_file("/lib.js", (const u8 *)"function libdouble(x) { return x * 2; } var EXTVAL = 'loaded';", 62);
      open_app(A_BROWSER); tclear();
      br_go("http://local.test/jspage.html", 1); net_idle(6000);
      assert(!br_wait && br_js_on);
      assert(bt_has("ext loaded") && bt_has("script 20 42") && bt_has("written at load") && bt_has("after bad script"));
      assert(!bt_has("secret box") && !bt_has("not valid"));
      assert(term_has("data 1-4-9"));
      assert(!strncmp(br_status, "Script error:", 13));
      frame_out("t51_js_before.ppm");
      for (int k = 0; k < 3; k++) bclick(bid("btn"));
      assert(bt_has("count: 3"));
      bclick(bid("red")); assert(wn[bid("out")].s.color == 0xFFFF0000u);
      bclick(bid("rev")); assert(bt_has("secret box"));
      bclick(bid("add")); assert(bt_has("item 2"));
      ticks += 120; br_check(); assert(bt_has("tick 2") || bt_has("tick 1"));
      ticks += 100; br_check(); ticks += 100; br_check(); assert(!bt_has("tick 0"));
      frame_out("t52_js_after.ppm");
      br_show_html("<html><body><p id=\"x\">alive</p></body></html>", "about:plain"); assert(!br_js_on);
      { static const char loop[] = "<html><body><p>start</p><script>while (true) { }</script><p>after loop</p></body></html>";
        fake_add_file("/loop.html", (const u8 *)loop, (int)strlen(loop));
        br_go("http://local.test/loop.html", 1); net_idle(6000); assert(bt_has("start") && bt_has("after loop") && !strncmp(br_status, "Script error:", 13)); }
      { static const char nav[] = "<html><body><p>going</p><script>location.href = '/final';</script></body></html>";
        fake_add_file("/nav.html", (const u8 *)nav, (int)strlen(nav));
        br_go("http://local.test/nav.html", 1); net_idle(6000); assert(!strcmp(br_url, "http://local.test/final") && bt_has("final page")); }
      { static const char miss[] = "<html><body><script src=\"/nothere.js\"></script><p>page ok</p></body></html>";
        fake_add_file("/miss.html", (const u8 *)miss, (int)strlen(miss));
        br_go("http://local.test/miss.html", 1); net_idle(6000); assert(bt_has("page ok") && !br_wait); }
      br_go("http://local.test/jspage.html", 1); for (int i = 0; i < 4000 && br_wait != 2; i++) { net_steps(1); br_check(); }
      if (br_wait == 2) { app_key(A_BROWSER, K_ESC); assert(!br_wait && bt_has("Counter")); } else net_idle(3000);
      br_go("http://local.test/page", 1); net_idle(3000); assert(bt_has("Big Heading"));
      close_app(A_BROWSER);
    }

    /* ---- LeactedCmd: full-screen command line without the desktop ---- */
    {
      set_cmd_mode(1);
      assert(cmd_mode && tc_n == 78 && tr_n == 46 && wins[A_TERM].open);
      os_draw(); frame_out("t53_leactedcmd.ppm");
      open_app(A_PAINT); assert(!wins[A_PAINT].open);                          /* apps need the desktop */
      for (const char *p = "echo hi there"; *p; p++) kq_push(*p);
      kq_push('\n'); os_events(); os_draw();
      assert(!strncmp(tg[trow - 1], "hi there", 8) || !strncmp(tg[trow], "hi there", 8));
      cmd("exit"); assert(cmd_mode && wins[A_TERM].open);                        /* exit does not leave the machine without a screen */
      cmd("desktop"); assert(!cmd_mode && tc_n == 56 && tr_n == 29 && wins[A_TERM].open);
      open_app(A_PAINT); assert(wins[A_PAINT].open); close_app(A_PAINT);
      cmd("cmdmode"); assert(cmd_mode); cmd("desktop"); assert(!cmd_mode);
      os_draw();
    }

    /* closing the window mid-load cancels the request */
    br_go("http://local.test/big", 1); net_steps(3); assert(br_wait); close_app(A_BROWSER); assert(!br_wait && !http_active()); net_steps(300);
    for (int i = 0; i < NT; i++) assert(!tcps[i].used);
    /* the browser and a terminal job must not fight over the network */
    open_app(A_BROWSER); open_app(A_TERM); tclear(); cmd("wget http://local.test/big"); br_go("local.test", 1); assert(!br_wait && term_has("Downloading"));
    app_key(A_TERM, 3); net_steps(100);
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    host_nic_on = 0; net_have_nic = 0; http_tcp_up = 0; dhcp_state = 0; net_ip = 0;
    }

    /* ---- Leact-get from an online repository (plain http, then https through the gateway) ---- */
    {
    host_nic_on = 1; net_init(); net_steps(30); assert(net_ip == cli_ip);
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/norepo.img", &fakesect[3]); drive_probe(3);   /* a disk without a repository */
    open_app(A_TERM); tclear(); is_root = 0;
    memset(fakedisk[0], 0, (size_t)20000 * 512); drive_probe(0); fs_check(); fs_load();
    int hn, sn, dn; u8 *hello = slurp("sdk/out/hello.lapp", &hn), *snake = slurp("sdk/out/snake.lapp", &sn), *doodle = slurp("sdk/out/doodle.lapp", &dn);
    const char *idx = "LEACT-REPO 1\r\n# online test\r\nhello|pkg/hello.lapp|1.0|Hello demo\r\nsnake|pkg/snake.lapp|1.1|Classic snake\r\n"
                      "doodle|pkg/doodle.lapp|1.0|Drawing pad\r\nbroken|pkg/broken.lapp|0.1|Corrupt\r\nghost|pkg/ghost.lapp|0.1|Missing\r\nbad name!|x|1|skipped\r\n";
    const char *roots[] = { "/repo/", "/avarabb990/LeactedOS-Project/main/repo/" };       /* the same files for plain http and the github path */
    for (int r = 0; r < 2; r++) {
        char pth[200];
        snprintf(pth, sizeof pth, "%sleact-repo.txt", roots[r]); fake_add_file(pth, (const u8 *)idx, (int)strlen(idx));
        snprintf(pth, sizeof pth, "%spkg/hello.lapp", roots[r]); fake_add_file(pth, hello, hn);
        snprintf(pth, sizeof pth, "%spkg/snake.lapp", roots[r]); fake_add_file(pth, snake, sn);
        snprintf(pth, sizeof pth, "%spkg/doodle.lapp", roots[r]); fake_add_file(pth, doodle, dn);
        snprintf(pth, sizeof pth, "%spkg/broken.lapp", roots[r]); fake_add_file(pth, (const u8 *)"NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE-NOPE", 80);
    }
    /* with no local repository and a network card, the default is online (through the gateway: https) */
    cmd("leact-get repo auto"); tclear(); cmd("leact-get repo"); assert(term_has("Online repository"));
    http_proxy_on = 1; fake_gw_hits = 0;
    tclear(); cmd("leact-get list"); assert(tjob == TJ_LGET); assert(net_idle(5000) >= 0);
    assert(term_has("Online repository: 5 app(s)") && term_has("Classic snake") && term_has("skipped 1 bad") && fake_gw_hits == 1 && !strcmp(fake_gw_host, "raw.githubusercontent.com") && fake_gw_tls);
    tclear(); cmd("leact-get info snake"); net_idle(5000); assert(term_has("version 1.1") && term_has("Installed: no"));
    tclear(); cmd("leact-get info nosuch"); net_idle(5000); assert(term_has("No app called nosuch"));
    tclear(); cmd("leact-get install snake"); assert(tjob == TJ_LGET); net_idle(8000); assert(term_has("Installed snake. Start it with: run snake") && fs_find("snake.lapp") >= 0);
    tclear(); cmd("leact-get install SNAKE"); net_idle(8000); assert(term_has("already installed and up to date"));
    tclear(); cmd("leact-get hello"); net_idle(8000); assert(term_has("Installed hello") && fs_find("hello.lapp") >= 0);
    tclear(); cmd("leact-get install broken"); net_idle(8000); assert(term_has("Could not install broken") && fs_find("broken.lapp") < 0);
    tclear(); cmd("leact-get install ghost"); net_idle(8000); assert(term_has("Could not install ghost") && term_has("404"));
    tclear(); cmd("leact-get install nosuch"); net_idle(8000); assert(term_has("No app called nosuch"));
    tclear(); cmd("leact-get list"); net_idle(5000); assert(term_has("* hello") && term_has("* snake") && !term_has("* doodle"));
    tclear(); cmd("run snake"); assert(xapp[0].used); close_app(A_EXT0);
    /* update: publish a different (valid) build of hello and leave the others alone */
    { u8 *nh = malloc((size_t)hn); memcpy(nh, hello, (size_t)hn); struct lapp_header h; memcpy(&h, nh, sizeof h);
      nh[LAPP_HDR_SIZE + h.image_size - 1] ^= 0x5A; u32 c = lapp_crc32(nh + LAPP_HDR_SIZE, h.image_size + h.nreloc * 4u); memcpy(nh + 28, &c, 4);
      fake_add_file("/avarabb990/LeactedOS-Project/main/repo/pkg/hello.lapp", nh, hn); free(nh); }
    u32 old_crc = lapp_rd32(fsdata[fs_find("hello.lapp")] + 28);
    tclear(); cmd("leact-get update"); assert(tjob == TJ_LGET); net_idle(15000); assert(term_has("Updated hello") && !term_has("Updated snake"));
    assert(lapp_rd32(fsdata[fs_find("hello.lapp")] + 28) != old_crc);
    tclear(); cmd("leact-get update"); net_idle(15000); assert(term_has("Everything is up to date"));
    tclear(); cmd("leact-get update doodle"); net_idle(5000); assert(term_has("not installed"));
    /* a repository chosen by URL (plain http, no gateway involved) */
    tclear(); cmd("leact-get repo http://local.test/repo"); assert(term_has("http://local.test/repo/"));
    fake_gw_hits = 0; tclear(); cmd("leact-get install doodle"); net_idle(8000); assert(term_has("Installed doodle") && fake_gw_hits == 0 && fs_find("doodle.lapp") >= 0);
    tclear(); cmd("leact-get remove doodle"); assert(term_has("Removed") && fs_find("doodle.lapp") < 0);
    /* the App Store window: lists the repository, installs, runs and removes */
    { st_state = 0; cmd("store"); assert(wins[A_STORE].open && st_state == 1 && tjob == TJ_STORE); assert(net_idle(5000) >= 0);
      assert(st_state == 2 && lg_n == 5 && !strcmp(lg_apps[2].name, "doodle"));
      int ex = CX(A_STORE), ey = CY(A_STORE), lw = CW(A_STORE) - 18; raise_app(A_STORE);
      os_draw(); frame_out("t67_store.ppm");
      int ry0 = ST_TOP + 2 * ST_ROW;
      click(ex + lw - 206 + 10, ey + ry0 + 15); assert(tjob == TJ_STORE && st_dl == 2); assert(net_idle(8000) >= 0);
      assert(fs_find("doodle.lapp") >= 0 && !strncmp(st_msg, "Installed doodle", 16)); os_draw(); frame_out("t68_store_installed.ppm");
      click(ex + lw - 206 + 10, ey + ry0 + 15); net_idle(8000); assert(!strncmp(st_msg, "Already up to date", 18));
      click(ex + lw - 140 + 10, ey + ry0 + 15); assert(xapp[0].used && !strcmp(xapp[0].title, "Doodle")); close_app(A_EXT0);
      click(ex + lw - 74 + 10, ey + ry0 + 15); assert(fs_find("doodle.lapp") < 0 && !strncmp(st_msg, "Removed", 7));
      click(ex + lw - 206 + 10, ey + ST_TOP + 4 * ST_ROW + 15); net_idle(8000); assert(strstr(st_msg, "Could not install") || strstr(st_msg, "ghost"));    /* "ghost" is missing on the server */
      app_key(A_STORE, K_DOWN); app_key(A_STORE, K_END); app_key(A_STORE, 'r'); assert(st_state == 1); assert(net_idle(5000) >= 0 && st_state == 2);
      close_app(A_STORE); assert(tjob == TJ_NONE);
      start_open = 1; frame_out("t69_menu_store.ppm"); start_open = 0;
      /* offline: no network card */
      int keep = net_have_nic; net_have_nic = 0; st_state = 0; open_app(A_STORE); assert(st_state == 3 && strstr(st_msg, "network card")); close_app(A_STORE); net_have_nic = keep; }
    /* failures: gateway off, gateway down, wrong address, cancel */
    tclear(); cmd("leact-get repo default"); http_proxy_on = 0; cmd("leact-get list"); net_idle(5000); assert(term_has("Cannot reach the repository"));
    http_proxy_on = 1; fake_gw_down = 1; tclear(); cmd("leact-get list"); net_idle(20000); assert(term_has("Cannot reach the repository") && term_has("Gateway not reachable")); fake_gw_down = 0;
    tclear(); cmd("leact-get repo http://local.test/nothere/"); cmd("leact-get list"); net_idle(5000); assert(term_has("answered 404"));
    tclear(); cmd("leact-get repo http://local.test/repo/"); cmd("leact-get list"); net_steps(2); assert(tjob == TJ_LGET); app_key(A_TERM, 3); assert(!tjob && !http_active()); net_steps(50);
    for (int i = 0; i < NT; i++) assert(!tcps[i].used);
    /* the proxy command */
    tclear(); cmd("proxy"); assert(term_has("HTTPS gateway: on  10.0.2.2:8080"));
    tclear(); cmd("proxy off"); assert(term_has("gateway: off") && !http_proxy_on);
    tclear(); cmd("proxy 192.168.1.5:9000"); assert(term_has("on  192.168.1.5:9000") && http_proxy_port == 9000 && !strcmp(http_proxy_host, "192.168.1.5"));
    tclear(); cmd("proxy 10.0.2.2"); assert(term_has("10.0.2.2:8080")); tclear(); cmd("proxy x:99999"); assert(term_has("Bad port"));
    /* a local repository disk takes over again with "auto" */
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/repo.img", &fakesect[3]); drive_probe(3);
    tclear(); cmd("leact-get repo auto"); cmd("leact-get list"); assert(term_has("Repository F:") && !tjob);
    free(hello); free(snake); free(doodle);
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    host_nic_on = 0; net_have_nic = 0; http_tcp_up = 0; dhcp_state = 0; net_ip = 0; http_proxy_on = 0;
    }
    /* the same screens in the other themes */
    theme_apply(TH_UNITY); open_app(A_FILES); fm_pick_drive(2); fm_sel = find_ent("pic24.bmp"); fm_open_sel(); frame_out("t27_unity_openwith.ppm");
    ow_launch(); frame_out("t28_unity_image.ppm");
    theme_apply(TH_KDE); frame_out("t29_kde_image.ppm");
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    theme_apply(TH_XP);
    /* folders, system files, startup commands, Setup */
    {
    assert(fs_install(0) && fs_on_disk);
    int sd = sys_dir(); assert(sd);
    assert(fs_find_in(sd, "KERNEL.SYS") >= 0 && fs_find_in(sd, "LOADER.SYS") >= 0 && fs_find_in(sd, "BOOT.CFG") >= 0 && fs_find_in(sd, "STARTUP.CMD") >= 0);
    int ki = fs_find_in(sd, "KERNEL.SYS"); assert(fs_issys(ki) && (fsdir[ki].used & FSU_KERNEL) && fsdir[ki].size == FS_SLOT && !memcmp(fsdata[ki], sys_img, 4096));
    tclear(); cmd("cd SYSTEM"); cmd("ls"); assert(term_has("KERNEL.SYS") && term_has("[system]") && term_has("BOOT.CFG")); cmd("cd ..");
    /* folders in the terminal */
    tclear(); cmd("mkdir DOCS"); assert(term_has("Folder created")); cmd("mkdir DOCS"); assert(term_has("Already exists"));
    cmd("cd DOCS"); cmd("touch a.txt"); cmd("echo hi > b.txt"); tclear(); cmd("ls"); assert(term_has("A.TXT") && term_has("B.TXT")); cmd("cd ..");
    assert(fs_find("A.TXT") < 0 && fs_find_in(fs_find("DOCS") + 1, "B.TXT") >= 0);
    tclear(); cmd("mv DOCS/A.TXT DOCS/C.TXT"); assert(term_has("Moved.")); tclear(); cmd("mv DOCS DOCS/IN"); assert(term_has("into itself"));
    cmd("mkdir DOCS/SUB"); cmd("mv DOCS/C.TXT DOCS/SUB"); assert(fs_find_in(fs_find_in(fs_find("DOCS") + 1, "SUB") + 1, "C.TXT") >= 0);
    cmd("super"); tclear(); cmd("rm DOCS"); assert(term_has("folder with files")); tclear(); cmd("rm -r DOCS"); assert(term_has("Deleted") && fs_find("DOCS") < 0);
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used) assert(fs_par(i) == 0 || fsdir[fs_par(i) - 1].used);   /* no orphans */
    /* system files are protected from a plain rm, but you can delete them */
    tclear(); cmd("rm SYSTEM/STARTUP.CMD"); assert(term_has("SYSTEM file") && fs_find_in(sd, "STARTUP.CMD") >= 0);
    tclear(); cmd("rm -y SYSTEM/STARTUP.CMD"); assert(term_has("Deleted") && fs_find_in(sd, "STARTUP.CMD") < 0);
    memset(fsdir, 0, sizeof fsdir); fs_load(); assert(fs_find_in(sys_dir(), "BOOT.CFG") >= 0 && fs_find_in(sys_dir(), "STARTUP.CMD") < 0);   /* persists */
    sys_boot_files(); assert(fs_find_in(sys_dir(), "STARTUP.CMD") < 0);                                                                       /* and is not recreated */
    /* STARTUP.CMD runs at start, not in safe mode */
    { const char *su = "# comment\necho boot-ok > STARTED.TXT\n"; sys_put(sys_dir(), "STARTUP.CMD", FSU_SYS, su, (u32)strlen(su)); }
    tclear(); startup_run(); assert(fs_find("STARTED.TXT") >= 0);
    cmd("rm STARTED.TXT"); safe_mode = 1; tclear(); startup_run(); assert(term_has("Safe mode") && fs_find("STARTED.TXT") < 0); safe_mode = 0;
    /* an edited BOOT.CFG is real data on the disk for the loader */
    { const char *bc = "# t\ntimeout=2\ndefault=2\n"; int bi = fs_find_in(sys_dir(), "BOOT.CFG"); fs_store(bi, bc, (u32)strlen(bc));
      FILE *df = fopen("tests/out/cfg_disk.img", "wb"); if (df) { fwrite(fakedisk[0], 512, 4200, df); fclose(df); } }
    /* deleting KERNEL.SYS really removes the kernel from the boot area */
    cmd("rm -y SYSTEM/KERNEL.SYS"); { u8 z[512]; ata_read(0, 16, 1, z); for (int i = 0; i < 512; i++) assert(!z[i]); }
    /* Downloads folder and Setup */
    strcpy(sys_user, ""); { int d = dl_folder(); assert(d && fs_isdir(d - 1)); }
    memset(fsdir, 0, sizeof fsdir); fs_defaults(); sys_make(0, 0);
    setup_start(); assert(setup_active); setup_draw();
    setup_key('\n'); assert(setup_page == 1);
    su_name[0] = 0;
    for (const char *p = "Ann"; *p; p++) setup_key(*p); assert(!strcmp(su_name, "Ann"));
    setup_key('\t'); su_comp[0] = 0; for (const char *p = "Box"; *p; p++) setup_key(*p); assert(!strcmp(su_comp, "Box"));
    setup_draw(); setup_next(); assert(setup_page == 2); setup_key(K_RIGHT); assert(th_id == TH_UNITY); setup_draw();
    setup_next(); assert(setup_page == 3 && !strcmp(sys_user, "ANN"));
    { int u = fs_find_dir(fs_find_dir(0, "USERS") + 1, "ANN"); assert(u >= 0);
      for (const char *n = "DOCUMENTS\0DOWNLOADS\0DESKTOP\0PICTURES"; ; ) { (void)n; break; }
      assert(fs_find_dir(u + 1, "DOCUMENTS") >= 0 && fs_find_dir(u + 1, "DOWNLOADS") >= 0 && fs_find_dir(u + 1, "DESKTOP") >= 0 && fs_find_dir(u + 1, "PICTURES") >= 0);
      assert(fs_find_in(fs_find_dir(u + 1, "DOCUMENTS") + 1, "WELCOME.TXT") >= 0);
      assert(dl_folder() == fs_find_dir(u + 1, "DOWNLOADS") + 1); }
    setup_draw(); setup_t0 = (int)ticks - 500; setup_draw(); setup_next(); assert(!setup_active);
    char ub[2] = { 0 }; (void)ub;
    sys_user[0] = 0; assert(user_load() && !strcmp(sys_user, "ANN") && !strcmp(sys_comp, "BOX"));
    theme_apply(TH_XP); th_id = TH_XP;
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    }
    /* blue screen */
    tclear(); cmd("crash"); assert(back[5] == RGB(0, 90, 190) && back[100 * W + 62] == RGB(255, 255, 255)); ppm("t54_bsod.ppm");
    /* password, login screen */
    {
    setup_start(); setup_next(); assert(setup_page == 1);
    setup_field = 2; for (const char *p = "secret"; *p; p++) setup_key(*p); setup_key('\t'); for (const char *p = "secrex"; *p; p++) setup_key(*p);
    setup_draw(); setup_next(); assert(setup_page == 1 && !strcmp(su_msg, "The passwords do not match."));
    su_pw2[0] = 0; for (const char *p = "secret"; *p; p++) setup_key(*p); setup_next(); assert(setup_page == 2);
    setup_next(); assert(sys_pass == pw_hash("secret") && sys_pass);
    setup_t0 = (int)ticks - 500; setup_next(); assert(!setup_active);
    sys_pass = 0; sys_user[0] = 0; assert(user_load() && sys_pass == pw_hash("secret"));
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    login_start(1); assert(lg_active); login_draw(); ppm("t55_login.ppm");
    for (const char *p = "wrong"; *p; p++) login_key(*p); login_key('\n'); assert(lg_active && strstr(lg_msg, "incorrect") && !lg_pw[0]);
    for (const char *p = "secret"; *p; p++) login_key(*p); login_key('\n'); assert(!lg_active && wins[A_TERM].open);
    tclear(); cmd("lock"); assert(lg_active && !lg_boot); for (const char *p = "secret"; *p; p++) login_key(*p); login_key('\n'); assert(!lg_active);
    tclear(); cmd("passwd"); assert(term_has("Password removed") && !sys_pass); tclear(); cmd("lock"); assert(!lg_active && term_has("No password"));
    cmd("passwd abc"); assert(sys_pass == pw_hash("abc")); sys_pass = 0; user_load(); assert(sys_pass == pw_hash("abc"));
    sys_pass = 0; user_save();
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    }
    /* recovery: wreck an installed disk, then Automatic Repair */
    {
    assert(fs_install(0) && fs_on_disk);
    is_root = 1; cmd("rm -ry SYSTEM"); assert(!sys_dir()); { u8 z[512]; ata_read(0, 16, 1, z); for (int i = 0; i < 512; i++) assert(!z[i]); ata_read(0, 8, 1, z); for (int i = 0; i < 512; i++) assert(!z[i]); }
    is_root = 0;
    u8 trash[512]; memset(trash, 0x5A, 512); ata_write(0, 0, 1, trash);                       /* and a damaged boot sector */
    recovery_mode = 1; rec_start(); assert(rec_active); rec_draw(); ppm("t56_recovery.ppm");
    rec_click(RB_X + 10, 130); assert(rec_page == 1 && rec_fixed == 4); rec_draw(); ppm("t57_repair.ppm");
    int found = 0; for (int i = 0; i < rec_n; i++) if (strstr(rec_log[i], "Kernel (KERNEL.SYS): repaired")) found++; assert(found == 1);
    { u8 sec[512], want[512], s2[4096]; sys_boot_sector(want, drv[0].sectors); ata_read(0, 0, 1, sec); assert(!memcmp(sec, want, 512));
      sys_stage2(s2); for (int i = 0; i < 8; i++) { ata_read(0, 8 + i, 1, sec); assert(!memcmp(sec, s2 + i * 512, 512)); }
      u8 *k = malloc(inst_ksecs() * 512); for (u32 f = 0; f < inst_ksecs(); f += 64) ata_read(0, 16 + f, (int)(inst_ksecs() - f > 64 ? 64 : inst_ksecs() - f), k + f * 512); assert(!memcmp(k, sys_img, sys_n)); free(k); }
    assert(sys_dir() && fs_find_in(sys_dir(), "KERNEL.SYS") >= 0 && fs_find_in(sys_dir(), "LOADER.SYS") >= 0 && fs_find_in(sys_dir(), "BOOT.CFG") >= 0 && fs_find_in(sys_dir(), "STARTUP.CMD") >= 0);
    memset(fsdir, 0, sizeof fsdir); fs_load(); assert(sys_dir() && fs_find_in(sys_dir(), "KERNEL.SYS") >= 0);       /* really on the disk */
    tclear(); cmd("repair"); assert(term_has("Nothing needed fixing") && term_has("Boot sector: ok"));          /* a healthy disk is left alone */
    rec_click(RB_X + 10, 130 + 0); rec_click(RB_X + 10, 400); assert(rec_page == 0);
    rec_click(RB_X + 10, 120 + 56 + 10); assert(!rec_active && cmd_mode); tclear(); cmd("recovery"); assert(rec_active && !cmd_mode);
    rec_click(RB_X + 10, 120 + 112 + 10); assert(!rec_active && !recovery_mode);                              /* Continue: back to the normal start */
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    }
    /* reinstalling over an existing install (booted from the CD with the disk attached) */
    {
    assert(fs_install(0));
    is_root = 1; cmd("rm -ry SYSTEM"); is_root = 0;
    memset(fsdir, 0, sizeof fsdir); fs_on_disk = 0; drive_probe(0); fs_check(); fs_load();                 /* "reboot" into the CD session */
    assert(fs_on_disk && !sys_dir());
    assert(fs_install(0));
    { u8 sec[512]; ata_read(0, 8, 1, sec); assert(!memcmp(sec + 4, "LST2", 4)); ata_read(0, 16, 1, sec); assert(!memcmp(sec, "\x02\xB0\xAD\x1B", 4)); }
    memset(fsdir, 0, sizeof fsdir); fs_load(); assert(sys_dir() && fs_find_in(sys_dir(), "LOADER.SYS") >= 0);
    { u8 sec[512]; ata_read(0, 8, 1, sec); assert(!memcmp(sec + 4, "LST2", 4)); }
    }
    /* boot menu -> kernel command line "recovery" (the kernel parses the multiboot command line) */
    {
    char *cl = mmap(0, 4096, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_32BIT, -1, 0); assert(cl != MAP_FAILED);
    static u32 mb[24]; strcpy(cl, "recovery"); mb[0] = 0x205; mb[4] = (u32)(unsigned long)cl;
    assert(fs_install(0));
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    rec_active = recovery_mode = 0; cmd_mode = 0; setup_active = 0; lg_active = 0; safe_mode = 0;
    os_init(0x2BADB002, mb);
    assert(recovery_mode && rec_active && !setup_active && !wins[A_TERM].open);
    rec_active = recovery_mode = 0;
    }
    /* audio */
    {
    ac_cap = calloc(4000000, 2);
    host_io_in = ac_in; host_io_out = ac_out;
    ac_present = 0; assert(!audio_init() && !au_ok);
    tclear(); cmd("beep 440 100"); assert(term_has("No sound card")); tclear(); cmd("play demo"); assert(term_has("No sound card"));
    ac_present = 1; assert(audio_init() && au_ok && strstr(au_card, "Intel AC97") && (ac_pcicmd & 5) == 5);
    assert(ac_nam[1] == 0 && ac_nam[0x18 / 2] == 0x0808 && (ac_get(ac_reg + 0x2C, 4) & 2));
    /* a beep goes through the DMA ring */
    au_vol = 70; au_mute = 0; ac_ncap = 0;
    snd_beep(1000, 100, 100); assert(snd_busy());
    audio_pump(); assert(au_run && ac_reg[0x1B] == 1 && ac_reg[0x15] == AU_START - 1 && ac_get(ac_reg + 0x10, 4) == (u32)((u8 *)au_dma.bdl - (u8 *)&au_dma));
    ac_play(2); run_audio(8);
    { int cr = cap_cross(600, 3500); assert(cr >= 140 && cr <= 150); int pk = cap_peak(600, 3500, 0); assert(pk > 5000 && pk < 6600 && pk == cap_peak(600, 3500, 1)); }
    assert(!snd_busy());
    { long before = ac_ncap; run_audio(70); assert(!au_run && ac_reg[0x1B] == 0 && ac_ncap > before); }      /* idle: the card is stopped again */
    /* note strings and the sequencer */
    ac_ncap = 0; assert(snd_play_string("C4:100 R:50 A4:100", 50) == 3 && snd_play_string("H9", 50) < 0 && snd_play_string("C4:5", 50) < 0 && snd_play_string("", 50) < 0);
    snd_play_string("C4:100 R:50 A4:100", 50); run_audio(12);
    { int c1 = cap_cross(600, 3600), c2 = cap_cross(4800 + 600, 3000), c3 = cap_cross(7200 + 600, 3600); assert(c1 >= 37 && c1 <= 42 /* 262 Hz */); (void)c2; assert(c3 >= 62 && c3 <= 70 /* 440 Hz */); assert(cap_peak(4900, 1800, 0) == 0 /* the rest */); }
    { const char *e; assert(snd_note_hz("A4", &e) == 440 && snd_note_hz("C5", &e) == 524 && snd_note_hz("C3", &e) == 131 && snd_note_hz("R", &e) == 0 && snd_note_hz("A#4", &e) == 466); }
    /* volume and mute */
    snd_stop(); run_audio(70); ac_ncap = 0; au_vol = 35; snd_beep(500, 100, 100); run_audio(8); { int pk = cap_peak(600, 3500, 0); assert(pk > 2500 && pk < 3200); }
    snd_stop(); run_audio(70); ac_ncap = 0; au_mute = 1; snd_beep(500, 100, 100); run_audio(8); assert(cap_peak(0, 4000, 0) == 0 && cap_peak(0, 4000, 1) == 0); au_mute = 0; au_vol = 70;
    /* WAV: 24 kHz stereo 16 bit, left 440 Hz, right silent */
    {
    static u8 pcm[24000 * 4 / 5], wav[24000 * 4 / 5 + 64]; u32 wl;
    for (int i = 0; i < 4800; i++) { i16 v = (i16)(((i * 880 / 24000) & 1) ? 20000 : -20000); memcpy(pcm + i * 4, &v, 2); pcm[i * 4 + 2] = pcm[i * 4 + 3] = 0; }
    mkwav(wav, &wl, 2, 16, 24000, 1, pcm, sizeof pcm);
    snd_stop(); run_audio(70); ac_ncap = 0; assert(!snd_play_wav(wav, wl, "TEST.WAV") && au_v[1].on && !strcmp(au_name, "TEST.WAV"));
    run_audio(12);
    int cr = cap_cross(400, 8000); assert(cr >= 140 && cr <= 150);                                    /* 440 Hz for 0.2 s: ~88 cycles... counts both zero crossings in 8000 frames */
    int pkl = cap_peak(400, 8000, 0), pkr = cap_peak(400, 8000, 1); assert(pkl > 12000 && pkl < 14500 && pkr == 0);   /* 20000 * 70 % */
    assert(!au_v[1].on);
    u8 bad[64]; memcpy(bad, wav, 64); assert(snd_play_wav(bad, 30, 0) && snd_play_wav((u8 *)"RIFFxxxxWAVEfmt ", 44 > 16 ? 16 : 0, 0));
    mkwav(wav, &wl, 2, 16, 24000, 2, pcm, 100); assert(strstr(snd_play_wav(wav, wl, 0), "PCM"));
    mkwav(wav, &wl, 3, 16, 24000, 1, pcm, 100); assert(snd_play_wav(wav, wl, 0));
    mkwav(wav, &wl, 1, 16, 1000, 1, pcm, 100); assert(strstr(snd_play_wav(wav, wl, 0), "rate"));
    u8 m8[800]; for (int i = 0; i < 800; i++) m8[i] = (u8)(128 + ((i / 8) & 1 ? 100 : -100));            /* 8 bit mono 8 kHz square */
    mkwav(wav, &wl, 1, 8, 8000, 1, m8, sizeof m8); snd_stop(); run_audio(70); assert(!snd_play_wav(wav, wl, "M8.WAV")); ac_ncap = 0; run_audio(4);
    assert(cap_peak(0, 3000, 0) > 7000 && cap_peak(0, 3000, 0) == cap_peak(0, 3000, 1));              /* mono is played on both sides */
    }
    /* underrun: the card halts, the driver restarts the stream */
    snd_beep(300, 400, 50); audio_pump(); ac_reg[0x16] |= 1; ac_reg[0x1B] &= ~1; audio_pump(); assert(ac_reg[0x1B] & 1 && !(ac_reg[0x16] & 1));
    snd_stop(); run_audio(70);
    /* settings are saved and restored */
    au_vol = 33; au_mute = 1; au_chime = 0; settings_save(); au_vol = 70; au_mute = 0; au_chime = 1; settings_load(); assert(au_vol == 33 && au_mute == 1 && au_chime == 0);
    au_vol = 70; au_mute = 0; au_chime = 1; settings_save();
    /* terminal commands */
    tclear(); cmd("vmprobe"); assert(term_has("CPU virtualization capability probe") && term_has("VMX:") && term_has("Hypervisor:") && term_has("nested virtualization"));
    tclear(); cmd("volume 40"); assert(au_vol == 40 && term_has("Volume 40%")); cmd("mute"); assert(au_mute); cmd("unmute"); assert(!au_mute); cmd("volume 70");
    tclear(); cmd("beep 99999"); assert(term_has("Usage: beep") && !snd_busy());
    tclear(); cmd("beep 880 100"); assert(snd_busy()); snd_stop();
    tclear(); cmd("play C4:100 E4:100"); assert(term_has("Playing notes")); snd_stop();
    tclear(); cmd("play demo"); assert(term_has("demo tune") && snd_busy()); cmd("play stop"); assert(!snd_busy());
    tclear(); cmd("play nothing.wav"); assert(term_has("Not found") || term_has("Not a file"));
    { static u8 pcm[2000], wav[2100]; u32 wl; for (int i = 0; i < 1000; i++) { i16 v = (i & 8) ? 8000 : -8000; memcpy(pcm + i * 2, &v, 2); }
      mkwav(wav, &wl, 1, 16, 8000, 1, pcm, 2000); int fi = fs_create("BEEP.WAV"); assert(fi >= 0); fs_store(fi, wav, wl);
      tclear(); cmd("play BEEP.WAV"); assert(term_has("Playing BEEP.WAV") && au_v[1].on && !strcmp(au_name, "BEEP.WAV")); snd_stop();
      /* File Manager -> Open With -> Sound Player */
      open_app(A_FILES); fm_pick_drive(fs_on_disk ? fs_drive : FM_RAM); fm_refresh(); fm_sel = find_ent("BEEP.WAV"); assert(fm_sel >= 0); fm_open_sel();
      assert(wins[A_OPENWITH].open && ow_rec == 4 && ow_sel == 4); ow_launch(); assert(wins[A_SOUND].open && au_v[1].on && !strcmp(au_name, "BEEP.WAV"));
      fs_delete(fi); }
    /* the Sound window */
    wins[A_SOUND].open = 1; raise_app(A_SOUND);
    { int cx = CX(A_SOUND), cy = CY(A_SOUND); au_vol = 50; au_mute = 0;
      (void)cx; (void)cy;
      sound_click(SN_BAR_X + SN_BAR_W + 8, 60); assert(au_vol == 55); sound_click(68, 60); assert(au_vol == 50);
      sound_click(SN_BAR_X + SN_BAR_W / 2, 60); assert(au_vol == 50 || au_vol == 49 || au_vol == 51);
      sound_click(12, 88); assert(au_mute); sound_click(12, 88); assert(!au_mute);
      sound_click(112, 88); assert(!au_chime); sound_click(112, 88); assert(au_chime);
      sound_click(20, 112); assert(snd_busy()); sound_click(200, 112); assert(!snd_busy()); sound_click(110, 112); assert(snd_busy()); sound_click(200, 112);
      sound_key(K_UP); assert(au_vol > 50 - 1); sound_key(K_DOWN); sound_key('m'); assert(au_mute); sound_key('m');
      snd_beep(600, 1000, 90); run_audio(3); frame_out("t58_sound.ppm"); snd_stop(); close_app(A_SOUND); }
    /* start menu entry, chime, error sound */
    start_item(N_PIN); assert(wins[A_SOUND].open); close_app(A_SOUND);
    snd_stop(); au_chime = 1; snd_chime(); assert(snd_busy()); snd_stop(); au_chime = 0; snd_chime(); assert(!snd_busy()); au_chime = 1;
    snd_error(); assert(snd_busy()); snd_stop();
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    host_io_in = 0; host_io_out = 0; ac_present = 0;
    }

    /* ================= v21: copy / cut / paste, shortcuts, and the Desktop folder on the desktop ================= */
    {
    char old_user[FS_NAME]; memcpy(old_user, sys_user, sizeof old_user); strcpy(sys_user, "Tess");
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    int us = fs_find_dir(0, "USERS"); if (us < 0) us = fs_mkdir(0, "USERS");
    int tu = fs_mkdir(us + 1, "Tess"); if (tu < 0) tu = fs_find_dir(us + 1, "Tess");
    int docs = fs_mkdir(tu + 1, "Documents"), desk = fs_mkdir(tu + 1, "Desktop");
    assert(docs >= 0 && desk >= 0 && user_sub("Desktop", 0) == desk);
    int fa = fs_create_in(docs + 1, "A.TXT"); fs_store(fa, "hello", 5);
    int sub = fs_mkdir(docs + 1, "SUB"); int fb = fs_create_in(sub + 1, "B.TXT"); fs_store(fb, "bee", 3);
    clip.kind = 0; desk_n = 0; icon_sel = -1; show_icons = 1;
    /* File Manager: goto, copy, paste, name clash, cut, folder copy */
    fm_goto(docs); assert(wins[A_FILES].open && strstr(fm_path, "\\USERS\\TESS\\DOCUMENTS\\"));
    assert(fm_depth == 3 && fm_n == 2);
    fm_sel = find_ent("A.TXT"); files_key(3); assert(clip.kind == 1 && !clip.cut && clip.slot == fa && strstr(fm_msg, "Copied"));
    fm_goto(desk); assert(fm_n == 0); files_key(22);
    assert(strstr(fm_msg, "Pasted A.TXT") && fm_n == 1 && fm_sel == 0 && !memcmp(fsdata[fs_find_in(desk + 1, "A.TXT")], "hello", 5));
    files_key(22); assert(fm_n == 2 && fs_find_in(desk + 1, "A (2).TXT") >= 0 && fsdir[fs_find_in(desk + 1, "A (2).TXT")].size == 5);
    fm_goto(docs); assert(fs_find_in(docs + 1, "A.TXT") == fa);                 /* copying leaves the original */
    fm_sel = find_ent("A.TXT"); files_key(24); assert(clip.cut); fm_goto(sub); files_key(22);
    assert(fs_find_in(docs + 1, "A.TXT") < 0 && fs_find_in(sub + 1, "A.TXT") == fa && strstr(fm_msg, "Moved") && clip.kind == 0);
    files_key(22); assert(strstr(fm_msg, "Nothing to paste"));
    fm_goto(docs); fm_sel = find_ent("SUB"); fm_clip(0); fm_goto(desk); fm_paste();
    { int d2 = fs_find_in(desk + 1, "SUB"); assert(d2 >= 0 && fs_isdir(d2) && fs_find_in(d2 + 1, "B.TXT") >= 0 && fs_find_in(d2 + 1, "A.TXT") >= 0
          && !memcmp(fsdata[fs_find_in(d2 + 1, "B.TXT")], "bee", 3)); fs_delete_tree(d2); }
    fm_goto(sub); fm_goto(docs); fm_sel = find_ent("SUB"); fm_clip(0); fm_goto(sub); fm_paste(); assert(strstr(fm_msg, "inside itself"));
    fm_goto(docs); fm_sel = find_ent("SUB"); fm_clip(1); fm_goto(sub); fm_paste(); assert(strstr(fm_msg, "inside itself") && fs_find_in(docs + 1, "SUB") == sub);
    /* system files are protected, FAT is read-only for cut */
    { int sd = fs_find_dir(0, "SYSTEM"); if (sd >= 0) { open_app(A_FILES); fm_pick_drive(fs_on_disk ? fs_drive : FM_RAM); fm_sel = find_ent("SYSTEM"); clip.kind = 0; fm_clip(0); assert(clip.kind == 0 && strstr(fm_msg, "System")); } }
    /* shortcuts: File Manager button, terminal */
    fm_goto(sub); fm_sel = find_ent("A.TXT"); click(CX(A_FILES) + fm_btn_x(9) + 8, CY(A_FILES) + CH(A_FILES) - 22 + 5);
    { int l = fs_find_in(desk + 1, "A.TXT.LNK"); { const char *want = "LNK1\npath:USERS\\TESS\\DOCUMENTS\\SUB\\A.TXT\n"; assert(l >= 0 && strstr(fm_msg, "Shortcut A.TXT.LNK") && fsdir[l].size == strlen(want) && !memcmp(fsdata[l], want, strlen(want))); }
      int ref; assert(is_lnk(l) && lnk_info(l, &ref) == 2 && ref == fa); }
    tclear(); cmd("shortcut app:notepad"); assert(term_has("NOTEPAD.LNK is on the Desktop") && fs_find_in(desk + 1, "NOTEPAD.LNK") >= 0);
    tclear(); cmd("shortcut app:files FM"); assert(term_has("FM.LNK") && fs_find_in(desk + 1, "FM.LNK") >= 0);
    tclear(); cmd("shortcut app:nothing"); assert(term_has("No app called"));
    tclear(); cmd("shortcut"); assert(term_has("Usage: shortcut"));
    tclear(); cmd("cd /USERS/Tess/Documents"); cmd("shortcut SUB MYSUB"); assert(term_has("MYSUB.LNK") && fs_find_in(desk + 1, "MYSUB.LNK") >= 0);
    tclear(); cmd("shortcut nosuchfile"); assert(term_has("Not found")); cmd("cd /");
    /* the Desktop folder shows up on the desktop: folders first, then by name, shortcuts with an arrow */
    fs_mkdir(desk + 1, "Stuff");
    desk_scan(); assert(desk_n >= 6 && fs_isdir(desk_slot[0]) && !strcmp(fsdir[desk_slot[0]].name, "STUFF"));
    { int seen_file = 0; for (int i = 0; i < desk_n; i++) { if (!fs_isdir(desk_slot[i])) seen_file = 1; else assert(!seen_file); } }
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    frame_out("t59_desktop_items.ppm");
    assert(icon_x(N_ICONS) > icon_x(N_ICONS - 1) && icon_y(N_ICONS) == icon_y(0));
    /* double-click: shortcut to an app, to a file, to a folder, plain folder, plain text file */
    #define DESK_DBL(nm_) do { int _j = -1; desk_scan(); for (int q = 0; q < desk_n; q++) if (!strcmp(fsdir[desk_slot[q]].name, nm_)) _j = q; assert(_j >= 0); \
        int _x = icon_x(N_ICONS + _j) + 20, _y = icon_y(N_ICONS + _j) + 10; ticks += 200; click(_x, _y); assert(icon_sel == N_ICONS + _j); click(_x, _y); } while (0)
    DESK_DBL("NOTEPAD.LNK"); assert(wins[A_NOTE].open); close_app(A_NOTE);
    DESK_DBL("A.TXT.LNK"); assert(wins[A_NOTE].open && nlen == 5 && !memcmp(nbuf, "hello", 5)); close_app(A_NOTE);
    DESK_DBL("MYSUB.LNK"); assert(wins[A_FILES].open && strstr(fm_path, "SUB") && fm_n >= 1); close_app(A_FILES);
    DESK_DBL("STUFF"); assert(wins[A_FILES].open && strstr(fm_path, "STUFF")); close_app(A_FILES);
    DESK_DBL("A (2).TXT"); assert(wins[A_NOTE].open && nlen == 5); close_app(A_NOTE);
    DESK_DBL("FM.LNK"); assert(wins[A_FILES].open); close_app(A_FILES);
    /* a shortcut whose target is gone says so */
    fs_delete(fa); { desk_msg[0] = 0; DESK_DBL("A.TXT.LNK"); assert(strstr(desk_msg, "no longer exists") && !wins[A_NOTE].open); }
    /* right-click menus */
    ticks += 500; on_rpress(600, 300); assert(ctx_on && ctx_n == 4 && ctx_act[0] == CA_PASTE && !ctx_enabled(CA_PASTE)); frame_out("t60_context.ppm");
    on_press(ctx_x + 20, ctx_y + 2 + 1 * CTX_ITEM + 5); assert(!ctx_on && fs_find_in(desk + 1, "NEW FOLDER") >= 0);
    on_rpress(600, 300); on_press(ctx_x + 20, ctx_y + 2 + 2 * CTX_ITEM + 5); assert(fs_find_in(desk + 1, "NEW.TXT") >= 0);
    on_rpress(600, 300); on_press(ctx_x + 20, ctx_y + 2 + 3 * CTX_ITEM + 5); assert(wins[A_FILES].open && strstr(fm_path, "DESKTOP")); close_app(A_FILES);
    on_rpress(600, 300); on_press(5, 5); assert(!ctx_on);                       /* a click elsewhere just closes it */
    { int j = -1; desk_scan(); for (int q = 0; q < desk_n; q++) if (!strcmp(fsdir[desk_slot[q]].name, "NEW.TXT")) j = q;
      on_rpress(icon_x(N_ICONS + j) + 20, icon_y(N_ICONS + j) + 10); assert(ctx_on && ctx_n == 4 && ctx_act[0] == CA_OPEN && icon_sel == N_ICONS + j && ctx_arg == desk_slot[j]);
      on_press(ctx_x + 20, ctx_y + 2 + 1 * CTX_ITEM + 5); assert(clip.kind == 1 && !clip.cut && clip.slot == desk_slot[j]);   /* Copy */
      on_rpress(600, 300); assert(ctx_enabled(CA_PASTE)); on_press(ctx_x + 20, ctx_y + 2 + 0 * CTX_ITEM + 5); assert(fs_find_in(desk + 1, "NEW (2).TXT") >= 0);  /* Paste */
      desk_scan(); j = -1; for (int q = 0; q < desk_n; q++) if (!strcmp(fsdir[desk_slot[q]].name, "NEW (2).TXT")) j = q;
      on_rpress(icon_x(N_ICONS + j) + 20, icon_y(N_ICONS + j) + 10); on_press(ctx_x + 20, ctx_y + 2 + 3 * CTX_ITEM + 5);          /* Delete */
      assert(fs_find_in(desk + 1, "NEW (2).TXT") < 0); }
    /* start menu: right-click an app -> Add to desktop */
    start_open = 1; on_rpress(sm_x + 20, sm_y + SM_HEAD + 2 * SM_ITEM + 5); assert(ctx_on && ctx_n == 1 && ctx_act[0] == CA_TODESK && ctx_arg == A_PAINT);
    on_press(ctx_x + 20, ctx_y + 8); assert(fs_find_in(desk + 1, "PAINT.LNK") >= 0 && !start_open);
    start_open = 1; on_rpress(sm_x + 20, sm_y + SM_HEAD + N_PIN * SM_ITEM + 5); on_press(ctx_x + 20, ctx_y + 8); assert(fs_find_in(desk + 1, "SOUND.LNK") >= 0);
    { int ref, l = fs_find_in(desk + 1, "SOUND.LNK"); assert(lnk_info(l, &ref) == 1 && ref == A_SOUND); }
    /* keyboard on the desktop: copy, paste, delete (a folder with files asks twice) */
    { int j = -1; desk_scan(); for (int q = 0; q < desk_n; q++) if (!strcmp(fsdir[desk_slot[q]].name, "STUFF")) j = q;
      click(icon_x(N_ICONS + j) + 20, icon_y(N_ICONS + j) + 10); assert(desk_focus);
      fs_store(fs_create_in(desk + 1 + 0, "KEY.TXT"), "k", 1);
      desk_key(3); assert(clip.kind == 1); desk_key(22); assert(fs_find_in(desk + 1, "STUFF (2)") >= 0);
      fs_store(fs_create_in(fs_find_in(desk + 1, "STUFF") + 1, "IN.TXT"), "x", 1);
      desk_key(K_DEL); assert(strstr(desk_msg, "Delete it again") && fs_find_in(desk + 1, "STUFF") >= 0);
      desk_key(K_DEL); assert(fs_find_in(desk + 1, "STUFF") < 0 && fs_find_in(fs_find_in(desk + 1, "STUFF (2)") + 1, "IN.TXT") < 0); }
    click(300, 200); /* a click on a window or the desktop moves keyboard focus: typing goes to the window again */
    open_app(A_TERM); click(CX(A_TERM) + 20, CY(A_TERM) + 20); assert(!desk_focus); close_app(A_TERM);
    /* too many items: only what fits on the screen is shown */
    for (int i = 0; i < 30; i++) { char nm[24]; snprintf(nm, sizeof nm, "F%02d.DAT", i); int q = fs_create_in(desk + 1, nm); if (q >= 0) fs_store(q, "d", 1); }
    desk_scan(); assert(desk_n <= desk_cap() && desk_n > 0);
    for (int i = 0; i < FS_MAX; i++) if (fsdir[i].used && fs_par(i) == desk + 1) fs_delete_tree(i);
    desk_scan(); assert(desk_n == 0);
    /* settings: hiding desktop icons hides these too */
    fs_store(fs_create_in(desk + 1, "HIDE.TXT"), "h", 1); show_icons = 0; ticks += 300; click(icon_x(N_ICONS) + 20, icon_y(N_ICONS) + 10); assert(icon_sel < 0); show_icons = 1;
    fs_delete_tree(tu); if (fs_find_in(us + 1, "TESS") < 0 && !fs_has_children(us)) fs_delete(us);
    memcpy(sys_user, old_user, sizeof sys_user); clip.kind = 0; ctx_on = 0; desk_focus = 0; icon_sel = -1; start_open = 0; desk_scan();
    for (int k = 0; k < N_APPS; k++) if (wins[k].open) close_app(k);
    }

    /* Install LeactedOS Alpine: copies the pack from one FAT drive onto another with room, never touching other files */
    {
    free(fakedisk[1]); fakedisk[1] = loadimg("tests/out/alpsrc.img", &fakesect[1]); drv[1].sectors = fakesect[1]; drive_probe(1);
    free(fakedisk[2]); fakedisk[2] = loadimg("tests/out/alpdst.img", &fakesect[2]); drv[2].sectors = fakesect[2]; drive_probe(2);
    free(fakedisk[3]); fakedisk[3] = loadimg("tests/out/alptiny.img", &fakesect[3]); drv[3].sectors = fakesect[3]; drive_probe(3);
    assert(drv[1].type == DT_FAT && drv[2].type == DT_FAT && drv[3].type == DT_FAT);
    open_app(A_ALPINST);
    assert(ai_src == 1 && ai_total == 375001 && ai_has[1] && !ai_has[2]);
    assert(!ai_can(0) && !ai_can(1) && ai_can(2) && !ai_can(3));            /* blank non-FAT, already has it, big enough, nearly full */
    int rx = 20, rows[4] = { 108 + 4, 108 + 18 + 4, 108 + 36 + 4, 108 + 54 + 4 };
    alpinst_click(rx, rows[3]); assert(ai_sel < 0);                          /* the tiny drive can not be picked */
    alpinst_click(rx, rows[2]); assert(ai_sel == 2);
    os_draw(); frame_out("t41_alpine_installer.ppm");
    int by = CH(A_ALPINST) - 70;
    alpinst_click(20, by + 4); assert(ai_state == AI_CONFIRM);               /* first press only asks */
    alpinst_click(160, by + 4); assert(ai_state == AI_PICK);                 /* Cancel */
    alpinst_click(20, by + 4); alpinst_click(20, by + 4); assert(ai_state == AI_RUN);
    for (int g = 0; g < 4000 && ai_state == AI_RUN; g++) ai_tick();
    assert(ai_state == AI_DONE);
    { struct fatvol v; struct dent e; u32 p; char n[44]; u8 *buf = malloc(370001);
      assert(fat_mount(2, &v));
      assert(fat_path_parent(&v, "ALPINE/KERNEL.IMG", &p, n, &e) && e.size == 300000);
      assert(fat_read_file(&v, e.cluster, e.size, buf, 300000) == 300000);
      FILE *f = fopen("tests/out/alp_kernel.bin", "rb"); u8 *ref = malloc(300000); assert(fread(ref, 1, 300000, f) == 300000); fclose(f);
      assert(!memcmp(buf, ref, 300000)); free(ref);
      assert(fat_path_parent(&v, "ALPINE/INITRD.CPI", &p, n, &e) && e.size == 70001);
      assert(fat_read_file(&v, e.cluster, e.size, buf, 70001) == 70001);
      f = fopen("tests/out/alp_initrd.bin", "rb"); ref = malloc(70001); assert(fread(ref, 1, 70001, f) == 70001); fclose(f);
      assert(!memcmp(buf, ref, 70001)); free(ref);
      assert(fat_path_parent(&v, "ALPINE/ALPINEVM.LAPP", &p, n, &e) && e.size == 5000);     /* the app comes along */
      assert(fat_read_file(&v, e.cluster, e.size, buf, 5000) == 5000);
      f = fopen("tests/out/alp_app.bin", "rb"); ref = malloc(5000); assert(fread(ref, 1, 5000, f) == 5000); fclose(f);
      assert(!memcmp(buf, ref, 5000)); free(ref); free(buf);
      assert(fat_path_parent(&v, "KEEP.TXT", &p, n, &e) && e.size == 10); }   /* user data untouched */
    /* the app storage API follows ALPINE/ to the first drive holding it (drive 1 here), other paths to the first FAT drive */
    { u32 sz; int dir; assert(x_storage_info("ALPINE/KERNEL.IMG", &sz, &dir) == 0 && sz == 300000); }
    /* a second install onto the same drive is refused (it would be an overwrite), and a failed one removes what it added */
    ai_scan(); assert(ai_has[2] && !ai_can(2));
    /* full target drive: the copy fails cleanly and leaves no half files */
    ai_scan(); ai_sel = 3; ai_free[3] = 1u << 30; ai_begin(); assert(ai_state == AI_RUN); for (int g = 0; g < 4000 && ai_state == AI_RUN; g++) ai_tick(); assert(ai_state == AI_FAIL);
    { struct fatvol v; struct dent e; u32 p; char n[44]; assert(fat_mount(3, &v) && !fat_path_parent(&v, "ALPINE/KERNEL.IMG", &p, n, &e) && !fat_path_parent(&v, "ALPINE", &p, n, &e)); u32 fr = fat_free_bytes(&v); assert(fr > 0); }
    close_app(A_ALPINST);
    /* Start > LeactedOS Alpine: the pack here holds no real app (random bytes): a message, no crash; with no Alpine files it opens the installer */
    desk_msg[0] = 0; alpine_launch(); assert(desk_msg[0] && !wins[A_ALPINST].open);
    { u8 keep0[1]; (void)keep0; free(fakedisk[1]); fakedisk[1] = loadimg("tests/out/alpdst.img", &fakesect[1]); drv[1].sectors = fakesect[1]; drive_probe(1);
      free(fakedisk[2]); fakedisk[2] = loadimg("tests/out/alptiny.img", &fakesect[2]); drv[2].sectors = fakesect[2]; drive_probe(2);
      alpine_launch(); assert(wins[A_ALPINST].open); close_app(A_ALPINST); }
    }

    /* smooth shapes: coverage sums, symmetry, no drawing outside, crash fuzz */
    {
        clip_reset();
        #define AA_CLEAR() rect(0, 0, 200, 200, 0)
        #define AA_SUM(x0,y0,x1,y1) ({ double sm = 0; for (int yy_ = (y0); yy_ < (y1); yy_++) for (int xx_ = (x0); xx_ < (x1); xx_++) sm += (back[yy_ * W + xx_] & 255) / 255.0; sm; })
        AA_CLEAR(); fill_circle_aa(50, 50, 10, 0xFFFFFF);
        double ar = AA_SUM(30, 30, 71, 71), want = 3.14159265 * 10.5 * 10.5;
        assert(ar > want * 0.97 && ar < want * 1.03);
        assert((back[50 * W + 50] & 255) == 255 && (back[50 * W + 62] & 255) == 0 && (back[39 * W + 50] & 255) == 0);
        int mid = 0;
        for (int b = -12; b <= 12; b++) for (int a = -12; a <= 12; a++) {
            u32 v = back[(50 + b) * W + 50 + a] & 255;
            assert(v == (back[(50 + b) * W + 50 - a] & 255) && v == (back[(50 - b) * W + 50 + a] & 255) && v == (back[(50 + a) * W + 50 + b] & 255));
            if (v > 0 && v < 255) mid++;
        }
        assert(mid > 20);                                                   /* the edge really is smooth */
        AA_CLEAR(); ring_circle_aa(50, 50, 10, 3, 0xFFFFFF);
        ar = AA_SUM(30, 30, 71, 71); want = 3.14159265 * (10.5 * 10.5 - 7.5 * 7.5);
        assert(ar > want * 0.95 && ar < want * 1.05 && (back[50 * W + 50] & 255) == 0 && (back[50 * W + 59] & 255) == 255);
        AA_CLEAR(); rrect_aa(20, 20, 40, 24, 8, 0, 0xFFFFFF);
        ar = AA_SUM(10, 10, 80, 60); want = 40 * 24 - (4 - 3.14159265) * 64;
        assert(ar > want * 0.98 && ar < want * 1.02 && (back[20 * W + 20] & 255) == 0 && (back[32 * W + 40] & 255) == 255 && (back[43 * W + 59] & 255) == 0);
        AA_CLEAR(); rrect_aa(20, 20, 40, 24, 0, 0, 0xFFFFFF); assert(AA_SUM(10, 10, 80, 60) == 40 * 24);
        AA_CLEAR(); rrect_aa(20, 20, 40, 24, 8, 2, 0xFFFFFF);
        ar = AA_SUM(10, 10, 80, 60); want = 40 * 24 - (4 - 3.14159265) * 64 - (36 * 20 - (4 - 3.14159265) * 36);
        assert(ar > want * 0.93 && ar < want * 1.07 && (back[32 * W + 40] & 255) == 0 && (back[32 * W + 20] & 255) == 255 && (back[20 * W + 40] & 255) == 255);
        AA_CLEAR(); line_aa(10, 10, 70, 10, 0xFFFFFF); assert(AA_SUM(0, 0, 100, 100) == 61 && (back[10 * W + 40] & 255) == 255);
        AA_CLEAR(); line_aa(10, 10, 60, 40, 0xFFFFFF); ar = AA_SUM(0, 0, 100, 100); assert(ar > 50 && ar < 62);   /* ~ 50 steps along the long axis */
        clip_set(40, 40, 20, 20); AA_CLEAR(); rrect_aa(0, 0, 100, 100, 20, 0, 0xFFFFFF); fill_circle_aa(50, 50, 30, 0xFFFFFF); clip_reset();
        assert((back[30 * W + 30] & 255) == 0 && (back[50 * W + 50] & 255) == 255);                           /* the clip is respected */
        u32 sd = 12345;
        for (int n = 0; n < 4000; n++) {                                     /* random and extreme parameters must never crash (ASAN) */
            #define RN() (sd = sd * 1664525u + 1013904223u, (int)(sd >> 8) % 400 - 100)
            int a = RN(), b = RN(), c = RN(), d = RN(), e = RN(), f = RN();
            clip_set(RN() + 100, RN() + 100, 300, 300);
            if (n & 1) rrect_aa(a, b, c, d, e % 60, f % 30, 0xFFFFFF); else { ring_circle_aa(a, b, c % 120, d % 30, 0x808080); fill_circle_aa(a, b, c % 150, 0x808080); line_aa(a, b, c, d, 0x808080); }
            clip_reset();
        }
        AA_CLEAR(); aa_alpha = 128; fill_circle_aa(50, 50, 10, 0xFFFFFF); aa_alpha = 255;
        assert((back[50 * W + 50] & 255) >= 127 && (back[50 * W + 50] & 255) <= 129);                        /* half transparent */
        rect(0, 0, W, H, RGB(236, 233, 216));                              /* a picture of the shapes, drawn 1:1 */
        for (int i = 0; i < 8; i++) fill_circle_aa(20 + i * 14, 20, i + 2 > 9 ? 9 : i + 2, RGB(49, 106, 197));
        for (int i = 0; i < 8; i++) fill_circle(20 + i * 14, 50, i + 2 > 9 ? 9 : i + 2, RGB(49, 106, 197));     /* the old pixel circles, for comparison */
        ring_circle_aa(40, 100, 24, 1, 0); ring_circle_aa(100, 100, 24, 3, RGB(200, 60, 40)); fill_circle_aa(160, 100, 24, RGB(60, 150, 70));
        rrect_aa(10, 140, 120, 40, 12, 0, RGB(49, 106, 197)); rrect_aa(140, 140, 120, 40, 12, 2, RGB(49, 106, 197)); rrect_aa(270, 140, 90, 40, 20, 0, RGB(110, 108, 100));
        aa_alpha = 120; rrect_aa(180, 90, 100, 36, 10, 0, RGB(0, 0, 0)); aa_alpha = 255;
        line_aa(10, 200, 200, 230, 0); line_aa(10, 230, 200, 205, RGB(200, 60, 40)); line(210, 200, 400, 230, 0);
        ppm("t42_smooth_shapes.ppm");
        AA_CLEAR();
    }
    printf("ALL HOST TESTS PASSED\n");
    return 0;
}
