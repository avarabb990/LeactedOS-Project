# LeactedOS: how everything works (context for GitHub Copilot)

Read this first, then `COPILOT_HANDOFF.md` (current state and next steps), then `README.md` / `BUILDING.md`. Where this file and the code disagree, the code wins: check before relying on a detail.

## 1. What LeactedOS is
A hobby operating system by the owner (GitHub `avarabb990`, repo `LeactedOS-Project`, branch `main`). It is **freestanding 32-bit x86** (no Linux, no libc in the kernel), written in C plus a little assembly, with a graphical desktop, a window manager, two file systems, a TCP/IP stack with TLS, a web browser, sound, and a way to load and run apps (`.lapp`). It is tested by the owner on real **QEMU** (`qemu-system-i386`). QEMU is **not** available in the sandbox where the AI assistants work, so most checks use our own test harnesses (see section 8).

Name rule: always "LeactedOS". Every release has a **version and a codename** ("LeactedOS Arcade v31.2"): v26 Mousey, v27 Blocky, v28 Classic, v29 Depot, v30 Archive, v31 Pinecone, v31.1 Modern, v31.2 Arcade. Set `OS_VERSION` and `OS_CODENAME` in `kernel.c`; files are `releases/leacteos-vNN-codename.bin/.iso`.

## 2. Repository map
| Path | What it is |
|---|---|
| `kernel.c` (~5800 lines) | The whole kernel: video, input, window manager, desktop and apps, file systems, installer, terminal (LeactedCmd), App Store, drivers (PS/2 keyboard+mouse, IDE/ATA, RTL8139 network, AC97 sound), app loader and the app API. Sections are separated by banner comments. |
| `boot.S`, `linker.ld`, `boot/` | Multiboot entry for `-kernel`; `boot/stage1*.asm`, `stage2.asm` are **Leact-Loader** (boot sector / CD boot, boot menu). Built by `tools/mkboot.py`. |
| `net.h` | TCP/IP stack: Ethernet/ARP, IPv4, ICMP, UDP, DHCP, DNS, TCP (client), HTTP/1.1 client. Polled (`net_poll()`). |
| `tls.h`, `tlscrypto.h`, `tlsconst.h`, `roots.h` | TLS 1.2 client (X25519, AES-128-GCM, RSA/ECDSA certificate checks, Mozilla root store). |
| `browser.h`, `webdom.h`, `webcss.h`, `weblay.h`, `webpaint.h`, `webui.h`, `imgdec.h`, `js.h` | The Browser: HTML parser, CSS, layout, painting, forms, image decoders, and a small fixed-point JavaScript interpreter (no floats). |
| `audio.h` | AC97 sound and a software mixer. |
| `font.h`, `logo.h`, `sintab.h` | Data tables. |
| `sdk/` | App SDK: `leact.h` (the API), `leact_util.h`, `leact_rt.c` (memcpy/memset only), `app.ld`, `lapp_load.h`; sample apps in `sdk/apps/`; `Makefile`. |
| `sdk/leacted3d.h` | **Leacted3D**, our own integer software 3D renderer (single header). |
| `sdk/doom/` | DOOM port (doomgeneric engine + tiny libc `sdk/doom/libc*`). |
| `sdk/classicube/` | ClassiCube port (patch + platform layer + build script). |
| `repo/` | The online App Store repository: `leact-repo.txt` index (`name|pkg/file.lapp|version|description`) and `pkg/*.lapp`. |
| `tools/` | `mkapp.py` (ELF to `.lapp`), `mkfat.py` (FAT disk images), `mkiso.py`, `mkboot.py`, `mkrepo.py`, `leact-gateway.py`, ... |
| `tests/` | All tests (section 8). `tests/net_test` is an untracked build product: never commit it. |
| `releases/` | Built `.bin`, `.iso`, `doom.lapp`, `classicube.lapp`, `classicube.img`. |
| `host_test.c` | Builds the **whole OS natively** (`-m64`, with `-DHOST`) so the desktop, file systems, apps and network code can be tested with ASan/UBSan. |

Old screenshots (`t*.ppm`) and old `.bin` files in the root are leftovers; ignore them.

## 3. Boot and hardware
* Two ways to start: `qemu-system-i386 -kernel leacteos.bin ...` (Multiboot), or boot a disk/ISO through **Leact-Loader** (stage1 boot sector, stage2 menu, loads the kernel).
* The kernel runs in 32-bit protected mode with a flat memory model, **no paging, no preemptive multitasking**. One main loop (`os_events` / `os_draw`) handles input, ticks and drawing.
* Video: Bochs/QEMU VBE linear framebuffer (`-vga std`); the screen size can change at run time (`screen_size`).
* Input: PS/2 keyboard and mouse (IntelliMouse wheel enabled). Network: RTL8139 (`-nic user,model=rtl8139`). Disks: IDE (`-drive file=...,format=raw,if=ide`, up to 4 drives shown as C: to F:). Sound: AC97.
* Boot start (`kmain` near the end of `kernel.c`): CPU/FPU setup (x87 enabled and reset since v28), `video_init`, `irq_init`, `ps2_init`, disks, network, then the splash screen, login and desktop.
* Typical QEMU command (installed disk): `qemu-system-i386 -drive file=leacted.img,format=raw,if=ide -m 256 -vga std -nic user,model=rtl8139`. With the install ISO: add `-cdrom leacteos-vNN-codename.iso -boot d`.

## 4. The desktop and window manager (in `kernel.c`)
* Windows are entries in a `wins[]` table with an app id (`A_FILES`, `A_TERM`, `A_BROWSER`, ..., `A_EXT0 + slot` for loaded apps). The OS draws everything itself into a canvas and blits it to the framebuffer.
* Three desktop themes (XP-style, Unity-style, KDE-style), a taskbar/panels, Start menu, desktop icons from the Desktop folder, right-click menus, a Task Manager, a Settings app, About, login screen, BSOD, Recovery, an Installer, a File Manager, a Hex viewer, an image viewer, a Sound app and the Browser.
* Events: `os_events` consumes keyboard/mouse; apps get `EV_*` events routed from there.
* Mouse capture (API 3, v26): while an app window is on top and has asked for capture, the arrow is hidden and relative motion is delivered with `mouse_rel`; Ctrl+Alt releases it; clicking the window captures again.

## 5. File systems
* **LeactedFS** (our own): v2 = 64 files of **128 KB** each on the system disk (v1 = 15 files of 4 KB, still readable; `fsupgrade`). Used for the system disk, imported files, installed apps. This 128 KB cap is why big apps (DOOM, ClassiCube) are **not** installable from the App Store.
* **FAT12/16/32** drives (read/write): any size; mount extra drives (`tools/mkfat.py` builds images). Apps over 128 KB live here.
* RAM disk `R:`. "Big files" API for apps (`bigfile_*`) reads from LeactedFS root and FAT drives (root + first-level folders).
* Installer formats and copies the OS to `leacted.img`; Recovery/Repair rebuild system files.

## 6. Networking
`net.h` polled TCP/IP + `tls.h` (https works without a gateway). Used by: the Browser, `leact-get` (package manager) and the App Store (index and `.lapp` packages over http/https), terminal tools (ping, wget-like). **Apps cannot use the network yet** (no socket API): that is the main blocker for ClassiCube multiplayer.

## 7. Apps (`.lapp`) and the app API
* Format: 64-byte header, image, relocation table (`tools/mkapp.py --api N [--big] [--size WxH] --name NAME`). The loader (`lapp_load.h` + kernel) relocates the image to wherever it is loaded.
* **Small apps**: <= 64 KB, 4 at once. **Big apps** (`LAPP_F_BIG`, `api_min >= 2`): up to 12 MB (image + bss), one at a time. Loader refuses `api_min > LAPP_API_VERSION` ("App needs a newer LeactedOS"). Current `LAPP_API_VERSION` is **4**.
* Apps run **inside the kernel's main loop on the kernel stack (256 KB)**: no preemption, so each event handler must return quickly; no threads. No libc except what the app brings; the OS gives **no FPU state switching** (single app at a time uses x87 safely; the kernel itself never uses floats). No libgcc: write your own 64-bit division etc. (see `sdk/classicube/ccrt.c`).
* Entry point: `LAPP_MAIN { switch (ev->type) {...} }` with events `EV_INIT, EV_DRAW, EV_TICK (~33 per second), EV_KEY, EV_CLICK, EV_MOVE (only with the button held), EV_RELEASE, EV_CLOSE`. **Drawing is allowed only during `EV_DRAW`.** Keep state in globals.
* API (`sdk/leact.h`, struct `leact_api`): drawing (`rect frame line circle pixel text text_scaled button blit blit_scaled`), `ticks` (100 Hz), `rand`, `beep`, `set_title`, `set_size`, `screen_size`, `close`, `log`, LeactedFS files (`file_read/write/delete/name`), big files (`bigfile_open/size/read/close`), `key_held(scancode)` (PS/2 set 1; extended keys are `0x80 | code`), API 3 mouse (`mouse_capture`, `mouse_rel`, `mouse_buttons`, `mouse_wheel`), and API 4 FAT storage (`storage_info/read/write/delete/mkdir/list`, with relative paths and files up to 3 MB).
* **Adding an API call**: append the new field **at the end** of `struct leact_api` in `sdk/leact.h`, add the `x_...` wrapper and the table entry in `kernel.c` (`xapi`), keep `host_test.c`'s assertion `xapi.size == sizeof(struct leact_api)` true, bump `LAPP_API_VERSION`, add stubs to `tests/run32.c`. Wrappers must validate every pointer and size from the app (apps can be hostile: tests pass huge values and NULLs).

## 8. Ported and bundled apps
* **Samples** (`sdk/apps/`): hello, snake, doodle, minesweeper, tetris, game2048, pong, stopwatch, mousemaze (mouse-look ray caster), l3dblocks (Leacted3D block world). Store-only extras in `repo/pkg`: cube3d, maze3d, crashtest (deliberate crash tester), mousemaze, l3dblocks, and others listed in `repo/leact-repo.txt`.
* **DOOM** (`sdk/doom/`): doomgeneric + tiny libc without floats. Needs a WAD on a FAT drive (Freedoom is fine). Window up to 1024x768, mouse look in API 3.
* **Leacted3D** (`sdk/leacted3d.h`): perspective-correct textured triangles, depth buffer, near and side clipping, alpha test, tint, fog; integer maths only; builds freestanding with no helper calls (a test enforces this). Coordinates are 1/1024 block, angles 1/4 degree, left-handed (+x right, +y up, +z forward at yaw 0).
* **ClassiCube** (`sdk/classicube/`): see `COPILOT_HANDOFF.md` for the details. In short: we do not vendor ClassiCube; `build.sh` clones the pinned commit, applies `classicube.patch` (adds `PLAT_LEACTED` in `Core.h`, embeds the free texture pack, low-memory defaults, chat logging off) and compiles with our platform files: heap allocator, 100 Hz clock, FAT-backed file/directory access under `CLASSIC/`, window/input mapping, one game frame per `EV_TICK`. Options, texture packs, and world files use the attached FAT disk. Renderer is ClassiCube's fixed-point **SoftFP** at 256x160 scaled onto 640x400.

## 9. Build and test
* `make` builds `leacteos.bin` (needs `gcc -m32`, `ld`); `make -C sdk` builds sample apps to `sdk/out/*.lapp`; `make -C sdk/doom` builds DOOM.
* `sh tests/run_all.sh` (about 2.5 minutes; run it in the background and poll). It builds and runs: real 32-bit apps in `tests/run32.c` (a harness that loads a `.lapp` and fakes the whole API with a software canvas), game logic unit tests, the TCP/IP stack against a fake network, TLS/crypto vectors, the Browser parts (DOM/CSS/layout/JS/images), the whole OS natively (`host_test.c`, ASan/UBSan), Leacted3D tests (`tests/l3d_test.c`), and a mini x86 emulator that boots the loader/ISO (`tests/boot_emu.py`). Set `CLASSICUBE=1` to also build and run ClassiCube; `DOOM_WAD=/path/x.wad` to run DOOM.
* **Known, harmless failure** in the sandbox: "TLS INTEROP FAILED" (certificate "not valid yet", the sandbox clock).
* run32 rebuild: `gcc -m32 -std=gnu11 -O1 -Wall -Wextra -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -nostdlib -static -Wl,-N -Wl,--no-warn-rwx-segments -o tests/run32 tests/run32.c`.
* The mini emulator and run32 prove logic, not speed or real hardware behaviour. Anything about timing/performance, real keyboard/mouse feel or drivers needs the owner to try it on QEMU and report back (ask for the in-game fps, error text or a screenshot).

## 10. Rules and pitfalls
* Every change gets a test. Do not break existing tests; do not weaken a test to make it pass.
* Never commit `tests/net_test`. Commit with `git add -f -A . ':!tests/net_test'` then `git reset -q tests/net_test`. Releases: `releases/leacteos-vNN-codename.bin/.iso` (made with `tools/mkiso.py leacteos.bin out.iso`), plus the README section for the version.
* Never ask the owner to paste secrets (API keys) in chat; keys go in environment variables or a local file.
* The owner is a hobbyist who tests by running QEMU: give exact commands, keep answers short and plain, confirm each step works before the next big one.
* Apps are untrusted for the kernel: validate API arguments, clamp sizes, guard NULL. Mouse/keyboard numbers from apps or the harness can be huge.
* ClassiCube source files use CRLF line endings; edit them preserving CRLF and regenerate the patch with `git diff`.
* FPU: only one app uses it at a time and the kernel never does; if you ever add preemption or several float apps, add FPU state save/restore first.
* Do not reproduce copyrighted game data (no Mojang or id Software assets); the ClassiCube texture pack bundled with its source and Freedoom are fine.
