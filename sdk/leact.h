/*
 * LeactedOS app SDK  -  shared definitions (app side AND kernel side)
 *
 * An app is a "LAPP" file:  [64-byte header][image][relocation table]
 * The kernel loads the image into a free app slot, applies the relocations,
 * then calls  lapp_main(api, event)  once for every event (see below).
 * Apps keep their state in ordinary global variables.
 *
 * Apps run in the kernel's address space with full privileges.  Only run
 * apps you trust: a buggy app can freeze the whole OS.
 */
#ifndef LEACT_H
#define LEACT_H
#include <stdint.h>

#define LAPP_MAGIC        0x5050414Cu     /* "LAPP" (little endian) */
#define LAPP_FORMAT       1
#define LAPP_API_VERSION  7
#define LAPP_HDR_SIZE     64
#define LAPP_MAX_MEM      65536u          /* image + bss must fit in 64 KB ... */
#define LAPP_MAX_RELOC    4096u
#define LAPP_F_BIG        1               /* header flag: a big app (API 2): up to LAPP_BIG_MEM, one at a time */
#define LAPP_BIG_MEM      (12u << 20)     /* image + bss of a big app: 12 MB */
#define LAPP_BIG_RELOC    65536u
#define LAPP_BIG_FILE     (3u << 20)      /* biggest .lapp file of a big app */

struct lapp_header {
    uint32_t magic;          /* LAPP_MAGIC                                    */
    uint16_t format;         /* LAPP_FORMAT                                   */
    uint16_t flags;          /* 0, or LAPP_F_BIG (needs api_min >= 2)         */
    uint32_t api_min;        /* lowest kernel API version the app needs       */
    uint32_t entry_off;      /* offset of lapp_main inside the image          */
    uint32_t image_size;     /* bytes of code+data stored in the file         */
    uint32_t bss_size;       /* extra zeroed bytes after the image            */
    uint32_t nreloc;         /* number of 32-bit relocations                  */
    uint32_t crc32;          /* CRC-32 of image + relocation table            */
    uint16_t win_w, win_h;   /* size of the window's client area              */
    uint32_t reserved;
    char     name[24];       /* window title                                  */
} __attribute__((packed));
_Static_assert(sizeof(struct lapp_header) == LAPP_HDR_SIZE, "LAPP header must be 64 bytes");

/* ---- events -------------------------------------------------------- */
enum {
    EV_INIT = 1,    /* once, after loading; return non-zero to abort      */
    EV_DRAW,        /* draw the window contents (coordinates start 0,0)   */
    EV_TICK,        /* once per frame (~33 per second), even if hidden    */
    EV_KEY,         /* ev->key                                            */
    EV_CLICK,       /* left button pressed at ev->x, ev->y                */
    EV_MOVE,        /* mouse moved with the button held                   */
    EV_RELEASE,     /* left button released                               */
    EV_CLOSE        /* window is being closed; last call                  */
};

struct leact_event {
    int type;
    int x, y;       /* mouse position relative to the window contents     */
    int key;        /* key code (ASCII, or one of LK_*)                   */
    int buttons;    /* bit 0 = left button                                */
    int w, h;       /* current size of the window contents                */
};

/* key codes: printable keys are plain ASCII; '\n' Enter, '\b' Backspace, '\t' Tab */
#define LK_ESC   27
#define LK_UP    0x100
#define LK_DOWN  0x101
#define LK_LEFT  0x102
#define LK_RIGHT 0x103
#define LK_DEL   0x104
#define LK_PGUP  0x105
#define LK_PGDN  0x106
#define LK_HOME  0x107
#define LK_END   0x108

/* ---- kernel services ----------------------------------------------- */
/* Colours are 0xRRGGBB. Drawing is only allowed while handling EV_DRAW;
 * coordinates are relative to the window contents and clipped to it.   */
struct leact_api {
    uint32_t size;                    /* sizeof(struct leact_api)          */
    uint32_t version;                 /* LAPP_API_VERSION                  */

    void (*rect)(int x, int y, int w, int h, uint32_t c);        /* filled */
    void (*frame)(int x, int y, int w, int h, uint32_t c);       /* outline */
    void (*line)(int x0, int y0, int x1, int y1, uint32_t c);
    void (*circle)(int cx, int cy, int r, uint32_t c);           /* filled */
    void (*pixel)(int x, int y, uint32_t c);
    int  (*text)(int x, int y, const char *s, uint32_t c);       /* 8x8 font, returns x after the text */
    int  (*text_scaled)(int x, int y, const char *s, uint32_t c, int scale);
    void (*button)(int x, int y, int w, int h, const char *label, int pressed);
    void (*blit)(int x, int y, int w, int h, const uint32_t *argb);  /* alpha in the top byte */

    uint32_t (*ticks)(void);          /* 100 per second since boot         */
    uint32_t (*rand)(void);
    void (*beep)(uint32_t hz, uint32_t ms);                      /* blocks for ms */
    void (*set_title)(const char *s);
    void (*close)(void);              /* close this app's window           */
    void (*log)(const char *s);       /* print to the Terminal             */

    /* LeactedFS files (names are case-insensitive, max 23 characters) */
    int  (*file_read)(const char *name, void *buf, uint32_t max);  /* bytes read, or -1 */
    int  (*file_write)(const char *name, const void *buf, uint32_t len);  /* 0 ok, -1 error; max 4096 bytes */
    int  (*file_delete)(const char *name);                          /* 0 ok, -1 */
    int  (*file_name)(int index, char *out, uint32_t max);          /* size of file #index, or -1 */

    /* current theme colours (refreshed before every event) */
    uint32_t c_face, c_text, c_light, c_dark;

    /* ---- API version 2 (apps that use these set api_min = 2) ---- */
    /* keyboard state: code = PS/2 set-1 scancode, plus 0x80 for the grey "extended" keys
     * (arrows 0x80|0x48.., right Ctrl 0x80|0x1D ...). Returns 1 while the key is held. */
    int  (*key_held)(int code);
    /* draw w*h pixels (0xRRGGBB, row after row) stretched to dw*dh (nearest neighbour) */
    void (*blit_scaled)(int x, int y, int dw, int dh, const uint32_t *rgb, int w, int h);
    /* big files: LeactedFS root, then the root and first-level folders of every FAT drive.
     * Up to 4 open at once; read at any offset. */
    int      (*bigfile_open)(const char *name);                    /* handle, or -1 */
    uint32_t (*bigfile_size)(int h);
    int      (*bigfile_read)(int h, uint32_t off, void *buf, uint32_t len);   /* bytes read */
    void     (*bigfile_close)(int h);
    void     (*screen_size)(int *w, int *h);       /* size of the whole screen (640x480 up to 1280x1024) */
    void     (*set_size)(int w, int h);            /* resize this app's window contents (clamped to the desktop) */

    /* ---- API version 3 (apps that use these set api_min = 3): mouse capture for games ---- */
    /* mouse_capture(1): hide the arrow and keep it still while this window is on top; mouse_capture(0) gives it back.
     * Ask for it after a click (like a game would), never at start-up. The user can always press Ctrl+Alt to take the
     * mouse back; clicking the window captures it again. While captured, clicks no longer reach the desktop. */
    void (*mouse_capture)(int on);
    /* motion since the last call: dx > 0 right, dy > 0 down (raw mouse counts, not pixels). Works even when not captured. */
    void (*mouse_rel)(int *dx, int *dy);
    int  (*mouse_buttons)(void);       /* bit 0 left, bit 1 right, bit 2 middle: held right now */
    int  (*mouse_wheel)(void);         /* notches since the last call, > 0 = scrolled up (needs a wheel mouse) */

    /* ---- API version 4 (FAT-backed app storage; paths are relative) ---- */
    int      (*storage_info)(const char *path, uint32_t *size, int *is_dir); /* 0 found, -1 missing/error */
    int      (*storage_read)(const char *path, uint32_t offset, void *buf, uint32_t len); /* bytes read */
    int      (*storage_write)(const char *path, const void *buf, uint32_t len); /* replace file, 0 ok */
    int      (*storage_delete)(const char *path); /* 0 ok, -1 */
    int      (*storage_mkdir)(const char *path);  /* create directory, 0 ok */
    int      (*storage_list)(const char *path, uint32_t index, char *name, uint32_t max, int *is_dir); /* 1 entry, 0 end, -1 error */

    /* ---- API version 5 (apps that use it set api_min = 5) ---- */
    /* a large block of free RAM (not zeroed; the app may use all of it, nobody else does): returns its address and
     * puts the size in *size, or returns 0 when the machine has too little memory (needs QEMU -m 128 or more). */
    void    *(*huge_mem)(uint32_t *size);
    /* API v6: network.  IPv4 addresses are plain numbers, a.b.c.d = (a<<24)|(b<<16)|(c<<8)|d.  The machine has to have a network
     * connection (net_up() != 0).  Shared with the rest of the OS: at most 4 TCP connections for everybody, one DNS lookup at a time. */
    int      (*net_up)(void);
    int      (*dns_lookup)(const char *name, uint32_t *ip);          /* call again every frame with the same name: 0 working, 1 done (ip set), -1 failed */
    int      (*tcp_connect)(uint32_t ip, uint16_t port);             /* a handle >= 0, or -1 (no free connection / no network) */
    int      (*tcp_state)(int h);                                    /* 0 connecting, 1 connected (data may still be coming), 2 closed or failed */
    int      (*tcp_send)(int h, const void *buf, int n);             /* bytes taken (0..n; the send buffer is 4 KB), or -1 if closed */
    int      (*tcp_recv)(int h, void *buf, int max);                 /* bytes copied out (0 if nothing is waiting) */
    int      (*tcp_eof)(int h);                                      /* 1: the other side closed and everything was read, or the connection failed */
    void     (*tcp_close)(int h);                                    /* done with it (graceful close; the handle is freed for you) */

    /* ---- API v7: smooth (anti-aliased) shapes; edge pixels are blended with what is already on screen. Colours are 0xRRGGBB ---- */
    void     (*circle_aa)(int cx, int cy, int r, uint32_t c);        /* filled, like circle(), but with soft edges */
    void     (*ring_aa)(int cx, int cy, int r, int thickness, uint32_t c);   /* circle outline, thickness pixels, inside radius r */
    void     (*rrect)(int x, int y, int w, int h, int radius, int thickness, uint32_t c); /* rounded rectangle; thickness 0 = filled */
    void     (*line_aa)(int x0, int y0, int x1, int y1, uint32_t c); /* 1 pixel wide smooth line */
};

/* Every app defines exactly one entry point with this macro. */
#define LAPP_MAIN \
    __attribute__((section(".text.entry"), used)) \
    int lapp_main(const struct leact_api *api, const struct leact_event *ev)

#endif
