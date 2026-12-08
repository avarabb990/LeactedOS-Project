# LeactedOS XP Edition 2.0 (v6)

## Run it
    qemu-system-i386 -kernel leacteos.bin -m 128 -vga std -drive file=disk.img,format=raw,if=ide

Up to four drives show as C: to F: (attach with more `-drive ...` lines).
Blank disk for LeactedFS: `qemu-img create -f raw disk.img 64M` (the Installer formats it).
FAT test disk: `python3 tools/mkfat.py disk.img --type 32 --src myfolder/`

## Build
    make                 build leacteos.bin (needs gcc -m32 and ld)
    make -C sdk          build the sample apps into sdk/out/*.lapp
    sh tests/run_all.sh  run every test (needs python3 and gcc)

## Apps (.lapp)
An app is a small file the OS can load and run. To try the samples:
1. Attach `apps.img` (FAT16, holds hello / snake / doodle) as a drive, open it in the
   File Manager, double-click a `.lapp` file and press **Open** on "Run as app".
2. Or copy one into LeactedFS with **Import**, then in the Terminal: `run hello`.
   Terminal commands: `run APP`, `apps` (list), `appinfo APP`.
Up to 4 apps run at once. LeactedFS holds files up to 4 KB, FAT drives have no such limit.

### Writing your own
Look at `sdk/apps/hello.c`. Every app has one entry point:

    #include "../leact_util.h"
    LAPP_MAIN {                       /* int lapp_main(api, ev) */
        switch (ev->type) {
        case EV_DRAW:  api->text(10, 10, "Hi!", api->c_text); break;
        case EV_KEY:   /* ev->key */ break;
        case EV_CLICK: /* ev->x, ev->y */ break;
        }
        return 0;
    }

Events: EV_INIT, EV_DRAW, EV_TICK (about 33 per second), EV_KEY, EV_CLICK, EV_MOVE,
EV_RELEASE, EV_CLOSE. Keep state in global variables. Drawing is only allowed during
EV_DRAW; coordinates start at the top-left of the window contents.
The API (`sdk/leact.h`): rect, frame, line, circle, pixel, text, text_scaled, button,
blit, ticks, rand, beep, set_title, close, log, file_read/write/delete/name, theme colours.

Rules for app code: no libc, no 64-bit division, no floating point, no `-fPIC`.
Add your app to `APPS` in `sdk/Makefile` (with NAME_x and SIZE_x) and run `make -C sdk`.

File format (64-byte header, then image, then relocation table): see `sdk/leact.h`
and `tools/mkapp.py`. The OS checks signature, version, sizes and a CRC-32 before running.

**Apps run with full kernel privileges.** A buggy app can freeze the OS and a malicious
one can do anything, so only run apps you trust.

## License
MIT, see LICENSE. The 8x8 font in font.h was recovered from the original LeactedOS XP kernel.

## Networking, TLS and app repositories
Run with `-nic user,model=rtl8139`. Terminal: `ifconfig`, `dhcp`, `ping`, `nslookup`, `wget URL [NAME]`, `browse [URL]`, `proxy`.

**HTTPS.** `https://` uses the built-in TLS 1.2 client (`tls.h`): X25519 + AES-128-GCM, certificate chain checked against `roots.h`
(regenerate it from a CA bundle with `python3 tools/gen_tls_tables.py [bundle.pem]`). `tls` shows the status, `tls verify off` skips
certificate checks. The old gateway still exists: `python3 tools/leact-gateway.py` plus `proxy on` in the OS (QEMU: the PC is `10.0.2.2`).

**Repositories.** A repository is a folder with `leact-repo.txt` (`LEACT-REPO 1`, then `name|pkg/name.lapp|version|description`
lines) and the `.lapp` files. Build one with `python3 tools/mkrepo.py --dir repo/ sdk/out/*.lapp` (or a disk image
`mkrepo.py repo.img ...`). `leact-get repo URL|PATH|default|auto` chooses it. The default is this project's `repo/` folder.

**Tests.** `sh tests/run_all.sh` also runs `tests/net_test.c`: the real TCP/IP stack against a fake network (DHCP, DNS,
gateway, a small web server, packet loss, redirects) under AddressSanitizer.

`tests/js_test.c` tests the JavaScript interpreter; `tests/web_dom_test.c`, `web_css_test.c`, `web_lay_test.c` and `web_ui_test.c` test the HTML parser, CSS cascade, layout and form handling of the Browser engine (`tests/web_shot.c page.html out.ppm` renders a page to a picture); `host_test.c` runs pages with scripts, external `.css`/`.js` and timers through the Browser.

The boot loader sources are in `boot/`; `python3 tools/mkboot.py` (needs nasm) regenerates `boot_bin.h`. `tests/boot_emu.py` runs the loader on a tiny x86 emulator against the disk image that `host_test` makes with the Installer, in several BIOS variants (A20 off, E801 answering in AX/BX, a BIOS that undoes unreal mode, only INT 15h/88h).

`tools/mkiso.py` writes the install CD (ISO 9660 + El Torito) with plain Python; `tests/boot_emu.py leacteos.iso` reads it back with an independent parser and boots it on the loader emulator.

## DOOM and big apps
`make -C sdk/doom` builds `sdk/out/doom.lapp` from `sdk/doom/src` (doomgeneric, GPL) with the small C library in `sdk/doom/libc.c`. To run it in the test program: `DOOM_WAD=/path/freedoom1.wad sh tests/run_all.sh`, or `tests/run32 sdk/out/doom.lapp tests/out/doom /path/game.wad` (writes `tests/out/doom_0.ppm` ... pictures).

## Leacted3D (software 3D renderer)
`sdk/leacted3d.h` is a single header: include it in an app, call `l3d_init`, `l3d_camera`, `l3d_texture`, `l3d_flags`, `l3d_tint`, `l3d_tri`/`l3d_quad`, then show the colour buffer with `blit_scaled`. See the comment at the top of the header and `sdk/apps/l3dblocks.c` for a complete example. Apps that use big buffers must be big apps (`mkapp.py --big --api 3`; in `sdk/Makefile` set `BIG_name = 1`). `tests/l3d_test.c` is the native test (`gcc -m64 -fsanitize=address,undefined tests/l3d_test.c -lm`).

