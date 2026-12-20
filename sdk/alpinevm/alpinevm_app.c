/* alpinevm_app.c - "LeactedOS Alpine": runs Alpine Linux (riscv64) in a RISC-V emulator inside a LeactedOS window.
 * EXPERIMENTAL.  Needs: LeactedOS API 5 (huge_mem), a FAT disk with ALPINE/KERNEL.IMG and ALPINE/INITRD.GZ, and QEMU -m 256 or more.
 * The shell you see is the real Alpine busybox shell running in the guest; this window is only its serial console. */
#include "../leact.h"
#include "vm_machine.h"
#include "alpinenet.h"
#include "vmrt.h"
#include "fw_blob.h"

#define COLS 80
#define ROWS 28
#define CW 8
#define CH 10
#define WIN_W (COLS * CW)
#define WIN_H (ROWS * CH + 14)
#define KERNEL_PATH "ALPINE/KERNEL.IMG"
#define INITRD_PATH "ALPINE/INITRD.GZ"        /* gzip cpio (slower boot) */
#define INITRD_RAW  "ALPINE/INITRD.CPI"       /* the same cpio, not compressed: skips ~140M guest instructions of unpacking */
static const char *initrd_path = INITRD_PATH;
#define CMDLINE "console=ttyS0 earlycon=sbi keep_bootcon quiet loglevel=3 rdinit=/init random.trust_bootloader=on initcall_blacklist=trace_eval_init"
#define CHUNK (1u << 20)

enum { S_START, S_NOFILES, S_NORAM, S_KERNEL, S_INITRD, S_RUN, S_OFF, S_FAIL };

static const struct leact_api *A;
static int state = S_START;
static const char *fail_msg = "";
static VM *vm;
static uint32_t kernel_size, initrd_size, loaded, guest_mb;
static uint8_t *huge; static uint32_t huge_size;

/* ---- terminal ---- */
static char scr[ROWS][COLS + 1];
static int cx, cy, esc_state, esc_n, esc_p[4], esc_priv;
static int dirty;
static void clear_row(int r, int from) { for (int c = from; c < COLS; c++) scr[r][c] = ' '; scr[r][COLS] = 0; }
static void term_clear(void) { for (int r = 0; r < ROWS; r++) clear_row(r, 0); cx = cy = 0; }
static void scroll(void) {
    for (int r = 1; r < ROWS; r++) for (int c = 0; c <= COLS; c++) scr[r - 1][c] = scr[r][c];
    clear_row(ROWS - 1, 0);
}
static void newline(void) { cx = 0; if (++cy >= ROWS) { cy = ROWS - 1; scroll(); } }
static void respond(const char *s) { while (*s) vm_key(vm, (uint8_t)*s++); }
static void csi_done(int ch) {
    int a = esc_p[0] > 0 ? esc_p[0] : 1;
    switch (ch) {
    case 'A': cy -= a; if (cy < 0) cy = 0; break;
    case 'B': cy += a; if (cy >= ROWS) cy = ROWS - 1; break;
    case 'C': cx += a; if (cx >= COLS) cx = COLS - 1; break;
    case 'D': cx -= a; if (cx < 0) cx = 0; break;
    case 'G': cx = a - 1; if (cx >= COLS) cx = COLS - 1; break;
    case 'H': case 'f': { int r = esc_p[0] > 0 ? esc_p[0] : 1, c = esc_n > 1 && esc_p[1] > 0 ? esc_p[1] : 1; cy = r - 1 < ROWS ? r - 1 : ROWS - 1; cx = c - 1 < COLS ? c - 1 : COLS - 1; break; }
    case 'J': if (esc_p[0] == 2 || esc_p[0] == 3) term_clear(); else { clear_row(cy, cx); for (int r = cy + 1; r < ROWS; r++) clear_row(r, 0); } break;
    case 'K': if (esc_p[0] == 1) { for (int c = 0; c <= cx; c++) scr[cy][c] = ' '; } else if (esc_p[0] == 2) clear_row(cy, 0); else clear_row(cy, cx); break;
    case 'P': { int n = a; for (int c = cx; c < COLS; c++) scr[cy][c] = c + n < COLS ? scr[cy][c + n] : ' '; break; }
    case '@': { int n = a; for (int c = COLS - 1; c >= cx; c--) scr[cy][c] = c - n >= cx ? scr[cy][c - n] : ' '; break; }
    case 'n': if (esc_p[0] == 6) { char b[24]; int k = 0; b[k++] = 27; b[k++] = '['; int r = cy + 1; if (r >= 10) b[k++] = '0' + r / 10; b[k++] = '0' + r % 10; b[k++] = ';'; int c = cx + 1; if (c >= 10) b[k++] = '0' + c / 10; b[k++] = '0' + c % 10; b[k++] = 'R'; b[k] = 0; respond(b); } break;
    default: break;                                   /* colours (m), modes (h/l) ...: ignored */
    }
}
static void term_put(uint8_t ch) {
    dirty = 1;
    if (esc_state == 1) { if (ch == '[') { esc_state = 2; esc_n = 0; esc_p[0] = esc_p[1] = esc_p[2] = esc_p[3] = 0; esc_priv = 0; } else esc_state = 0; return; }
    if (esc_state == 2) {
        if (ch >= '0' && ch <= '9') { if (esc_n == 0) esc_n = 1; if (esc_n <= 4) esc_p[esc_n - 1] = esc_p[esc_n - 1] * 10 + (ch - '0'); }
        else if (ch == ';') { if (esc_n == 0) esc_n = 1; if (esc_n < 4) esc_n++; }
        else if (ch == '?') esc_priv = 1;
        else if (ch >= 0x40 && ch <= 0x7e) { esc_state = 0; if (!esc_priv) csi_done(ch); }
        return;
    }
    if (ch == 27) { esc_state = 1; return; }
    if (ch == '\r') { cx = 0; return; }
    if (ch == '\n') { newline(); return; }
    if (ch == '\b') { if (cx > 0) cx--; return; }
    if (ch == '\t') { cx = (cx + 8) & ~7; if (cx >= COLS) cx = COLS - 1; return; }
    if (ch < 32 || ch > 126) return;
    if (cx >= COLS) newline();
    scr[cy][cx++] = (char)ch;
}
static void tx(void *o, uint8_t ch) { (void)o; term_put(ch); }

/* ---- boot ---- */
static void fail(const char *m) { state = S_FAIL; fail_msg = m; }
static void net_tx(void *o, const uint8_t *f, int n) { anet_guest_frame(f, n); }
static int start_vm(void) {
    uint32_t seed[8]; for (int i = 0; i < 8; i++) seed[i] = A->rand() ^ (A->ticks() * 2654435761u);
    huge = A->huge_mem(&huge_size);
    if (!huge || huge_size < (132u << 20)) { state = S_NORAM; return 0; }
    uint32_t ints = 0, isdir = 0; (void)ints;
    int d1 = 0, d2 = 0;
    if (A->storage_info(KERNEL_PATH, &kernel_size, &d1) != 0 || d1 || (A->storage_info(INITRD_RAW, &initrd_size, &d2) == 0 ? (initrd_path = INITRD_RAW, 0) : A->storage_info(INITRD_PATH, &initrd_size, &d2)) != 0 || d2) { state = S_NOFILES; return 0; }
    (void)isdir;
    guest_mb = 128;                                   /* 96 MB is not enough once the initramfs is not compressed */
    if (kernel_size < 4096 || kernel_size > (48u << 20) || initrd_size < 1024 || initrd_size > (16u << 20)) { fail("kernel or initramfs file has a strange size"); return 0; }
    vmrt_set_big(huge, huge_size);
    vm = vm_create(guest_mb, fw_blob, sizeof fw_blob, tx, 0, seed);
    if (!vm) { fail("not enough memory to create the VM"); return 0; }
    if (A->version >= 6) {                            /* guest network card + the little gateway in alpinenet.c */
        static const uint8_t mac[6] = {0x52, 0x54, 0x00, 0x12, 0x34, 0x56};
        vm_net_attach(vm, mac, net_tx, 0);
        anet_init(A, vm);
    }
    term_clear();
    state = S_KERNEL; loaded = 0;
    return 1;
}
static void load_step(void) {                         /* one megabyte per frame, so the window stays alive */
    uint8_t *ram = vm_ram(vm);
    if (state == S_KERNEL) {
        uint32_t n = kernel_size - loaded < CHUNK ? kernel_size - loaded : CHUNK;
        int r = A->storage_read(KERNEL_PATH, loaded, ram + 0x200000 + loaded, n);
        if (r != (int)n) { fail("could not read ALPINE/KERNEL.IMG"); return; }
        loaded += n;
        if (loaded >= kernel_size) { state = S_INITRD; loaded = 0; }
    } else {
        uint32_t off = (vm_ram_size(vm) - ((initrd_size + 4095) & ~4095u) - (1u << 20)) & ~4095u;
        uint32_t n = initrd_size - loaded < CHUNK ? initrd_size - loaded : CHUNK;
        int r = A->storage_read(initrd_path, loaded, ram + off + loaded, n);
        if (r != (int)n) { fail("could not read the initramfs file"); return; }
        loaded += n;
        if (loaded >= initrd_size) { vm_boot(vm, kernel_size, off, initrd_size, CMDLINE); state = S_RUN; }
    }
}

static uint32_t t_start, t_last, mips_x10, last_key;
static int booted;                                   /* the shell prompt has been seen */
static uint64_t c_last;

LAPP_MAIN {
    A = api;
    switch (ev->type) {
    case EV_INIT:
        if (api->version < 5 || !api->huge_mem) return 1;
        term_clear(); t_start = api->ticks();
        return 0;
    case EV_TICK: {
        if (state == S_START) { start_vm(); t_start = api->ticks(); t_last = t_start; return 0; }
        if (state == S_KERNEL || state == S_INITRD) { load_step(); dirty = 1; return 0; }
        if (state == S_RUN) {
            uint32_t t0 = api->ticks();
            int idle_n = 0;
            if (!booted) for (int r = 0; r < ROWS; r++) if (scr[r][0] == '/' && scr[r][1] == ' ' && scr[r][2] == '#') booted = 1;
            uint32_t slice = !booted ? 20 : (t0 - last_key < 400) ? 2 : 8;   /* booting: mostly emulate (the desktop is slow for a minute); afterwards favour the desktop */     /* while you type, give the desktop more of each frame; otherwise boot faster */
            do {
            uint32_t i0 = vm_idle_hits(vm);
            vm_run(vm, 30000);
            if (vm_idle_hits(vm) - i0 > 0 && ++idle_n >= 4) { idle_n = 0; break; }   /* the guest keeps going to sleep (idle prompt): give the rest of the frame back to the desktop */
 } while (api->ticks() - t0 < slice && !vm_powered_off(vm));
            if (vm_powered_off(vm)) state = S_OFF;
            if (A->version >= 6) anet_poll();
            uint32_t now = api->ticks();
            if (now - t_last >= 100) {                         /* once per second: the speed */
                uint64_t c = vm_cycles(vm);
                mips_x10 = (uint32_t)((c - c_last) * 100 / (now - t_last) / 100000);   /* instructions per second / 100000 = MIPS x10 */
                c_last = c; t_last = now;
            }
            dirty = 1;
        }
        return 0;
    }
    case EV_KEY: {
        if (state != S_RUN) return 0;
        int k = ev->key; last_key = api->ticks();
        if (k == '\n') vm_key(vm, '\r');
        else if (k == '\b') vm_key(vm, 0x7f);
        else if (k == LK_UP) respond("\033[A");
        else if (k == LK_DOWN) respond("\033[B");
        else if (k == LK_RIGHT) respond("\033[C");
        else if (k == LK_LEFT) respond("\033[D");
        else if (k == LK_DEL) respond("\033[3~");
        else if (k == LK_HOME) respond("\033[H");
        else if (k == LK_END) respond("\033[F");
        else if (k > 0 && k < 128) vm_key(vm, (uint8_t)k);
        return 0;
    }
    case EV_DRAW: {
        api->rect(0, 0, WIN_W, WIN_H, 0x101010);
        if (state == S_RUN || state == S_OFF) {
            for (int r = 0; r < ROWS; r++) api->text(0, r * CH, scr[r], 0xC8D0C8);
            if (state == S_RUN && (api->ticks() / 50) % 2 == 0) api->rect(cx * CW, cy * CH, CW, CH - 1, 0xC8D0C8);
        }
        char b[96]; int n = 0;
        const char *msg = 0;
        if (state == S_NORAM) msg = "Not enough free RAM: start QEMU with -m 256 or more (needs API 5).";
        else if (state == S_NOFILES) msg = "Alpine files not found. Put ALPINE/KERNEL.IMG and ALPINE/INITRD.CPI on a FAT disk.";
        else if (state == S_FAIL) msg = fail_msg;
        else if (state == S_START) msg = "Starting...";
        if (msg) { api->text(8, 10, msg, 0xFFD060); }
        if (state == S_KERNEL || state == S_INITRD) {
            uint32_t tot = state == S_KERNEL ? kernel_size : initrd_size;
            n = 0; const char *l = state == S_KERNEL ? "Loading Alpine kernel " : "Loading initramfs ";
            while (*l) b[n++] = *l++;
            uint32_t pc = tot ? (uint32_t)((uint64_t)loaded * 100 / tot) : 0;
            if (pc >= 100) b[n++] = '1', b[n++] = '0', b[n++] = '0'; else { if (pc >= 10) b[n++] = '0' + pc / 10; b[n++] = '0' + pc % 10; }
            b[n++] = '%'; b[n] = 0;
            api->text(8, 10, b, 0x80FF80);
            api->frame(8, 30, 304, 12, 0x808080); api->rect(10, 32, (int)(300u * pc / 100u), 8, 0x40C040);
        }
        /* status line */
        n = 0;
        const char *s = state == S_RUN ? "running " : state == S_OFF ? "powered off " : "";
        while (*s) b[n++] = *s++;
        if (state == S_RUN || state == S_OFF) {
            uint32_t sec = (api->ticks() - t_start) / 100;
            b[n++] = 'u'; b[n++] = 'p'; b[n++] = ' ';
            char t[12]; int k = 0; uint32_t v = sec; do { t[k++] = '0' + v % 10; v /= 10; } while (v);
            while (k) b[n++] = t[--k];
            b[n++] = 's'; b[n++] = ' '; b[n++] = ' ';
            k = 0; v = mips_x10 / 10; do { t[k++] = '0' + v % 10; v /= 10; } while (v);
            while (k) b[n++] = t[--k];
            b[n++] = '.'; b[n++] = '0' + mips_x10 % 10; b[n++] = ' '; b[n++] = 'M'; b[n++] = 'I'; b[n++] = 'P'; b[n++] = 'S';
        }
        b[n] = 0;
        api->text(4, ROWS * CH + 3, b, 0x909090);
        return 0;
    }
    default: return 0;
    }
}
