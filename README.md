# LeactedOS-Project
LeactedOS a Hobby OS made from scatch starting from a unuseable OS to a useable OS Fully Ai coded useing claude 

## Run it
```
qemu-system-i386 -cdrom releases/leacteos-v30-archive.iso -boot d -m 256 -nic user,model=rtl8139 -drive file=disk.img,format=raw,if=ide
```
Add `-drive file=disk.img,format=raw,if=ide` (up to four drives, shown as C: to F:) to give the File Manager something to browse. `-nic user,model=rtl8139` gives the OS a network card (the Realtek RTL8139 is the only one supported) for the Browser, `wget`, `ping` and `leact-get`.

### Apps from this repository (leact-get)
The [`repo/`](repo/) folder is the default online app repository. In the OS terminal: `leact-get list`, `leact-get install snake`, `run snake`.
GitHub speaks HTTPS; since v20 LeactedOS has its own TLS, so no gateway is needed any more.
Apps available right now:

| Name | What it is |
|------|------------|
| `minesweeper` | Minesweeper 9x9, flags, chording, best time |
| `tetris` | Tetris with ghost piece, levels, high score |
| `game2048` | 2048 sliding tile puzzle (installs as "2048") |
| `pong` | Pong against the computer, first to 7 |
| `stopwatch` | Stopwatch with laps and a countdown timer |
| `mousemaze` | Ray-cast maze with mouse look (needs v26 or newer) |
| `l3dblocks` | Block world drawn by the Leacted3D software renderer: mouse look, break and place blocks (needs v26 or newer) |
| `cube3d`, `maze3d` | Spinning cube and a ray-cast maze (made by Grok) |
| `crashtest` | Stress test that tries to break the OS; can freeze it on purpose |
| `snake`, `doodle`, `hello` | Snake, a drawing pad, and the SDK demo |
| `classicube` | ClassiCube offline singleplayer with FAT-backed options, worlds, and texture packs (needs API 4) |

To add your own app: write it in `sdk/apps/`, run `make -C sdk`, then `python3 tools/mkrepo.py --dir repo sdk/out/*.lapp` and push.

See "Networking and TLS" in [BUILDING.md](BUILDING.md). Build instructions and the app SDK guide are in [BUILDING.md](BUILDING.md).

## Versions
Every version is a git tag, so you can browse the source of any of them (`git checkout v3`). Ready-made kernels are in `releases/`.

| Tag | What it added |
|-----|---------------|
| v1 | The original kernel (`releases/leacteos-v1-original.bin`, binary only) |
| v2 | Rebuilt in C from the original binary, with bug fixes and new apps |
| v3 | Settings, Task Manager, three themes (Windows XP, Unity, KDE) |
| v4 | Calculator and the LeactedOS logo |
| v5 | File Manager (FAT12/16/32 and LeactedFS), Open With, Hex and Image viewers |
| v6 | App format (`.lapp`), loader, SDK and sample apps |
| v7 | LeactedFS v2 (64 files of 128 KB), many more terminal commands, `leact-get` from a repository disk |
| v8 | Networking (RTL8139, DHCP, DNS, TCP, HTTP), `ping`/`wget`, and the Browser |
| v9 | HTTPS through a host gateway, online `leact-get` with this repository's `repo/` folder |
| v10 | Browser: CSS and JavaScript (`js.h`), external `.css`/`.js` files, DOM, timers |
| v11 | Real installer: writes a boot loader and the system to a disk, which then boots on its own (no `-kernel`) |
| v12 | Leact-Loader 1.2 boot menu: LeactedOS desktop (Normal) or LeactedCmd (full-screen command line) |
| v13 | Bootable install CD (`releases/leacteos-v13.iso`, built by `tools/mkiso.py`) |

v7, v8 and v9 were built in one go and share a single source commit (the binaries of each are in `releases/`).

The `leacteos-v*.bin` files in the top folder were uploaded by hand earlier. `leacteos-v2.bin` there is the same file as `releases/leacteos-v3.bin`, so go by the `releases/` names.

## License
MIT, see [LICENSE](LICENSE).

## Browser: real layout, forms and images (v22)
The Browser now builds a real page: HTML is parsed into a DOM (`webdom.h`), styled by a CSS engine (`webcss.h`), laid out in pixels (`weblay.h`), painted (`webpaint.h`) and made interactive (`webui.h`, `browser.h`). Scripts run on `js.h` against that same DOM.

**Layout:** the box model (margin, padding, borders, width/height/min/max, `box-sizing`), margin collapsing, inline text with wrapping, `display: block/inline/inline-block/flex/grid/table/none`, **flexbox** (row/column, wrap, grow/shrink/basis, `gap`, `justify-content`, `align-items/self`, `order`, auto margins), simple grid (`px`/`fr`/`repeat`), tables (colspan, valign), `position` relative/absolute/fixed, `z-index`, `overflow`, `@media` width/height.
**Look:** backgrounds, `linear-gradient`, `border-radius`, border styles, `box-shadow`, `opacity`/rgba colours, fonts sizes/bold/italic/underline, lists with real markers.
**Controls:** drawn buttons, text boxes, password, textarea, checkboxes, radio buttons, dropdowns, range, progress. Hover/active/focus states, Tab between fields, labels, Enter submits, forms send GET and POST (`http_start_post` in `net.h`).
**Images:** `<img>` (BMP, GIF, PNG, JPEG incl. progressive) with alt text while loading, scaled to the width/height you give. Large pictures are shrunk when decoded.
**JavaScript:** as before, plus click/input/change/submit/keydown/focus events that bubble, `value`/`checked` on fields, `style`, `classList`, `createElement`, `innerHTML`, `form.submit()`, timers.
**Limits:** no `float` (drawn as inline-block), no `calc()`, no web fonts or SVG, one frame per page, numbers in JS are fixed point.

## Installing LeactedOS on a disk
The Installer app (desktop icon, or `install` in the Terminal) makes a disk that boots by itself.

```
qemu-img create -f raw disk.img 64M
qemu-system-i386 -kernel leacteos-v11.bin -m 256 -nic user,model=rtl8139 -drive file=disk.img,format=raw,if=ide
```
Open **Installer**, pick the drive, click *Install Now* twice. It formats LeactedFS, writes the boot loader and a copy of the running system, copies your files, then reads everything back to check it. Close QEMU and start again **without `-kernel`**:
```
qemu-system-i386 -drive file=disk.img,format=raw,if=ide -m 256 -nic user,model=rtl8139
```
Disk layout: sector 0 boot sector + partition table, 1 LeactedFS super block, 3-7 directory, 8-15 boot loader stage 2, 16- the system image, then file data. The loader (`boot/stage1.asm`, `boot/stage2.asm`) needs a BIOS with LBA disk reads and about 20 MB of RAM; it enables A20, loads the image to 1 MB and starts it like a multiboot loader. `python3 tools/mkboot.py` rebuilds `boot_bin.h` from the sources (needs `nasm`; the generated header is checked in). `tests/boot_emu.py` boots an installed disk image on a small x86 emulator as part of `tests/run_all.sh`.

## Leact-Loader 1.2 (boot menu)
A disk made by the Installer starts with a GRUB-style menu: **LeactedOS desktop (Normal)** or **LeactedCmd (command line)**. Use the up/down keys (or 1 / 2) and Enter; if you press nothing the highlighted entry starts after 5 seconds. LeactedCmd is a full-screen console without the desktop: the same commands as the Terminal, 78x46 characters. Type `desktop` to start the desktop from it, and `cmdmode` in the desktop Terminal to go the other way. The menu choice reaches the kernel as the multiboot command line (`desktop` or `cmd`), so `qemu-system-i386 -kernel leacteos-v12.bin -append cmd ...` starts LeactedCmd without any disk.
Disks installed with an older version keep the old loader (no menu): run the Installer again to update it.

## Install CD (ISO)
`releases/leacteos-v13.iso` boots from a CD/DVD drive or a virtual machine (BIOS, El Torito, no emulation) into Leact-Loader 1.2 and then LeactedOS or LeactedCmd, running from the CD. Attach a hard disk, open **Installer** and install as usual; the installed disk gets the same loader and menu and boots on its own.
```
qemu-img create -f raw disk.img 64M
qemu-system-i386 -cdrom leacteos-v13.iso -boot d -m 256 -nic user,model=rtl8139 -drive file=disk.img,format=raw,if=ide
```
After the install, remove `-cdrom ... -boot d` to boot the disk. Build your own ISO from a kernel with `python3 tools/mkiso.py leacteos.bin leacteos.iso` (no external tools needed). The ISO also contains `LEACTEOS.BIN` (the multiboot kernel, for GRUB or `qemu -kernel`) and a README. The system itself is one kernel image, so there are no separate system files on the CD or the disk to delete: your files live in LeactedFS next to it.

## v14: folders, system files and first-boot Setup

* **Folders** on LeactedFS (File Manager "Folder" button, terminal `mkdir`, `cd`, `mv`, `rm -r`).
* **System files** in `SYSTEM\`: `KERNEL.SYS` and `LOADER.SYS` are the real kernel and boot loader on the disk, `BOOT.CFG` is read by Leact-Loader (`timeout=N|off`, `default=1|2`), `STARTUP.CMD` runs at every start, plus `SETTINGS.CFG` and `USER.CFG`. You can edit or delete them (File Manager asks twice, terminal needs `rm -y`). Deleting KERNEL.SYS or LOADER.SYS really wipes it from the disk; boot from the install CD and reinstall to repair.
* **Setup** runs on the first boot of an installed disk (user name, computer name, look) and creates `USERS\<NAME>\Documents, Downloads, Desktop, Pictures`. Run it again with `setup`. Downloads from the browser/wget now go to your Downloads folder.
* Loader: press **S** for safe mode (skips STARTUP.CMD). Disks installed by older versions must be reinstalled once to get the new loader; their files get the SYSTEM folder automatically.

## v15: blue screen

A CPU exception (or the `crash` command) shows a blue screen with a sad face, "Your Leacted PC ran into an error and needs to be repaired or reinstalled." and a stop code; any key restarts. The boot loader shows the same screen when `LOADER.SYS` or `KERNEL.SYS` is missing or damaged (`BOOT_LOADER_NOT_FOUND`, `KERNEL_IMAGE_CORRUPT`). Disks need a reinstall once to get the new loader.

## v16: login screen

Setup can set a password (stored only as a hash in `SYSTEM\USER.CFG`). When one is set, boot shows a login screen with a grey profile picture and your user name. Terminal: `lock` locks the desktop, `passwd NEW` changes the password, `passwd` alone removes it. LeactedCmd (command-line mode) has no login yet. Forgot the password? Delete `SYSTEM\USER.CFG` from another OS/disk, or reinstall.

## v17: Recovery

Leact-Loader has a third entry, **LeactedOS Recovery** (also on the install CD). It opens a blue screen with **Automatic Repair**, **Command Prompt**, **Continue to LeactedOS** and **Restart PC**. Automatic Repair checks the installed disk (boot sector, `LOADER.SYS`, `KERNEL.SYS`, the SYSTEM folder and its files) and puts back anything missing or damaged using the running system as the source. In the command prompt, `repair` runs the same check and `recovery` returns to the blue screen. `BOOT.CFG` accepts `default=3`.

## v18: fix for the boot menu entries

The kernel's entry code overwrote the multiboot magic number, so the kernel never saw what the loader menu told it: **LeactedCmd** and **Recovery** both started the normal desktop, and memory size showed "unknown". Fixed. If a disk shows `BOOT_LOADER_NOT_FOUND`, boot the v18 install CD, choose **LeactedOS Recovery** and click **Automatic Repair**.

## v19: audio

* **Intel AC97 sound card** driver (QEMU: `-audiodev dsound,id=snd0 -device AC97,audiodev=snd0`), 48 kHz stereo through a DMA ring, with a software mixer.
* **Sound app** (Start menu > Sound, or `sound`): volume, mute, startup sound, test tone, demo tune, level meter, WAV progress.
* **Terminal:** `beep [HZ MS]`, `play FILE.WAV`, `play demo`, `play "C4:200 E4:200 G4:400"`, `play stop`, `volume [0-100]`, `mute`, `unmute`.
* **WAV files** (PCM, 8/16 bit, mono/stereo, 8-96 kHz): double-click in the File Manager (Open With > Sound Player). Files on LeactedFS are limited to 128 KB; files on FAT drives can be up to 4 MB.
* System sounds: startup chime after login/Setup, error sound on a wrong password. Volume, mute and startup sound are saved in `SYSTEM\SETTINGS.CFG`.

## v20: TLS (https:// without a gateway)
* **Built-in TLS 1.2 client** (`tls.h`, `tlscrypto.h`): ECDHE with X25519, AES-128-GCM, RSA and ECDSA (P-256/P-384) certificates, SHA-256/384/512.
* **Certificates are checked**: the chain must end at one of the 119 built-in root CAs (`roots.h`, from the Mozilla list), the host name must match, and dates are checked when the PC clock looks set.
* The Browser, `wget` and `leact-get` use it automatically for `https://`. `leact-get` now works from GitHub without `tools/leact-gateway.py`.
* Terminal: `tls` (status), `tls verify off|on` (off = encrypted but not authenticated, for self-signed test servers). `proxy on` still sends https through the old gateway.
* Not supported: TLS 1.3-only servers, client certificates, revocation checks, session resumption. Entropy comes from timers (fine for a hobby OS, not for secrets that matter).
* Tests: `sh tests/run_all.sh` runs crypto known-answer tests, a check of the root table against the CA bundle, and the TLS client against a real `openssl s_server` (RSA, ECDSA, P-384, wrong host, expired, untrusted, 300 KB download).

## v21: copy / paste, shortcuts and the Desktop folder
* **File Manager:** new **Copy**, **Cut**, **Paste** and **Shortcut** buttons, also Ctrl+C / Ctrl+X / Ctrl+V. Works for files and whole folders on LeactedFS; files from FAT drives can be copied in. A name that already exists becomes `NAME (2).TXT`. System files are protected, and a folder cannot be pasted into itself.
* **The desktop shows your Desktop folder.** Everything in `USERS\you\Desktop` appears as an icon next to the built-in ones (folders first, then by name). Double-click opens it: text in Notepad, `.wav` in Sound, `.bmp` in the Image Viewer, `.lapp` and other files through Open With, folders in the File Manager.
* **Shortcuts** are `.LNK` files with a little arrow on the icon. They point to a file, a folder or an app. Make them with the **Shortcut** button (File Manager), the terminal (`shortcut FILE [NAME]`, `shortcut app:Notepad`), or by right-clicking an app in the Start menu > *Add to desktop*.
* **Right-click** on the desktop: Paste, New folder, New text file, Open Desktop folder. On a desktop icon: Open, Copy, Cut, Delete. Click the desktop and use Ctrl+C / Ctrl+X / Ctrl+V / Delete on the selected icon.
* Up to 16 desktop items fit (12 in the Unity theme); the rest stay in the folder. *Show desktop icons* in Settings hides them all.

## v22: a real Browser
* Pages are laid out in pixels with CSS boxes, flexbox, grid and tables; buttons, text boxes, checkboxes and dropdowns look and work like real ones; images (BMP/GIF/PNG/JPEG) show up. See *Browser: real layout, forms and images* above.
* Hover highlights and the link address in the status bar, scrolling in pixels, POST forms.
* The kernel stack is 256 KB and the kernel uses about 34 MB of RAM when running (use `-m 128` or more).

## v23: big apps and DOOM
* **LAPP API 2 / big apps.** An app built with `mkapp.py --big` may use up to **12 MB** of memory (and 64K relocations; the file can be up to 3 MB). One big app runs at a time; small apps (64 KB, API 1) are unchanged. New API calls: `key_held` (is a key down, by scancode), `blit_scaled` (stretched picture), and `bigfile_open/size/read/close` (read any file of any size at any offset: LeactedFS root, then the root and first-level folders of every FAT drive).
* **DOOM** (`sdk/doom/`, built with `make -C sdk/doom`): the doomgeneric engine plus a tiny C library (`sdk/doom/libc.c`, no floating point). Window 512x384. Needs a game file on a FAT drive: `DOOM1.WAD`, `DOOM.WAD`, `DOOM2.WAD` or `FREEDOOM1.WAD` (Freedoom is free: https://freedoom.github.io). Copy `doom.lapp` (from `releases/`) and the WAD onto a FAT disk (see `tools/mkfat.py`), attach it with `-drive`, open the drive in the File Manager and double-click `DOOM.LAPP`. Controls: arrows move, Ctrl fire, Space use, Shift run, Alt strafe, `,` `.` strafe, 1-7 weapons, Esc menu, Tab map. No sound yet.
* The kernel now uses about 50 MB of RAM (run QEMU with `-m 128` or more).

## v24: bigger screens
* **Screen size** in Settings (or `screen 800` in the Terminal): 640x480, 800x600, 1024x768 or 1280x1024. It switches at once (no reboot), is saved in `SETTINGS.CFG`, and is applied again at every start. Needs the QEMU standard VGA (`-vga std`, the default).
* The Browser window grows to fill the screen, LeactedCmd uses the whole screen (up to 158 columns), and DOOM picks the biggest 4:3 window that fits (up to 1024x768).
* Apps: new API calls `screen_size` and `set_size`; app windows may now be up to 1274x960.
* Memory: the screen buffers are sized for 1280x1024, so the kernel uses about 62 MB of RAM (`-m 128` or more).

## v25: App Store
* **Start menu > App Store** (or `store` in the Terminal): a window that lists the apps of the repository (the `repo/` folder of this project on GitHub by default, the same one `leact-get` uses) with name, version and description. Each app has an **Install** button (**Update** if it is already installed), **Run** and **Remove**. **Refresh** reloads the list. Up/Down, PgUp/PgDn, Enter (install) and R (refresh) work too.
* Needs a network card (`-nic user,model=rtl8139`). If a repository disk is attached (see `leact-get repo`), the Store lists that instead. Installed apps are saved in LeactedFS as `NAME.LAPP`; the choice of repository is shared with `leact-get repo URL`.
* To publish your own app: build it (`make -C sdk`), copy the `.lapp` into `repo/pkg/`, add a line to `repo/leact-repo.txt` (`name|pkg/file.lapp|version|description`, or run `python3 tools/mkrepo.py`) and push. Apps up to 128 KB are saved in LeactedFS; larger packages up to 3 MB are saved in the root of the first FAT drive.

## v26 "Mousey": mouse capture for games
From v26 every release has a **codename** next to its number: v26 is **"Mousey"** (shown in the boot splash, `about`, the About window and the first-boot README).
* **Mouse capture (LAPP API 3).** An app can ask for the mouse with `mouse_capture(1)`: the arrow is hidden and frozen, clicks no longer reach the desktop, and the app reads motion itself with `mouse_rel(&dx, &dy)` (raw counts, right/down positive), `mouse_buttons()` (bit 0 left, 1 right, 2 middle) and `mouse_wheel()` (notches, up positive). Games should ask after a click, not at start-up.
* **You are never trapped:** **Ctrl+Alt** gives the mouse back at any time (a short notice appears), and clicking the window captures it again. It is also released when the app closes, is minimised, or another window comes to the front. In QEMU, Ctrl+Alt+G frees QEMU's own grab as usual.
* **Wheel mice.** The PS/2 driver now switches on the wheel (IntelliMouse) when the mouse has one; QEMU's mouse does.
* **Mousey Maze** (`sdk/apps/mousemaze.c`, in the App Store as `mousemaze`): a ray-cast first-person maze. Click the window, look around with the mouse, move with W A S D or the arrows (Shift runs), the wheel zooms, Esc gives the mouse back. It is the sample for the new API.
* **DOOM** has mouse look: click the window, turn with the mouse, left button fires, right button is "use". It still runs on v25 (without the mouse).
* Apps that only use API 1 or 2 are unchanged. An app that needs the new calls is built with `mkapp.py --api 3` and refuses to start on an older LeactedOS.
* Tests: `host_test.c` covers wheel packets, capture, Ctrl+Alt and window changes; `tests/run32.c` runs Mousey Maze and DOOM with a pretend mouse.
* Release files: `releases/leacteos-v26-mousey.bin` and `.iso`.

## v27 "Blocky": Leacted3D, a software 3D renderer
* **Leacted3D** (`sdk/leacted3d.h`, one header, no libraries): a real 3D renderer for LeactedOS apps. Integer maths only (no FPU, no libgcc), so it builds into any app. You give it two buffers (colour and depth) and it draws **perspective-correct textured triangles** with a depth buffer, near and side clipping, alpha-tested textures (leaves, fences), flat tint per face (cheap lighting) and distance fog. A camera has a position, yaw, pitch and field of view; coordinates are 1/1024 of a block, angles quarter degrees.
* **Leacted3D Blocks** (`sdk/apps/l3dblocks.c`, in the App Store as `l3dblocks`): a 48x24x48 block world with hills, beaches, trees and a little plaza, drawn 256x160 and scaled 2x onto the 512x320 window. Click the window to capture the mouse and look around. W A S D walk (Shift runs), Space jumps, **F** flies, the **left button breaks** and the **right button places** the selected block, the wheel or 1-7 picks the block, Esc or Ctrl+Alt gives the mouse back. The title line shows frames per second and how many triangles and pixels were drawn, so you can see how fast it runs on your machine. It is a big app (API 3), so it needs v26 or newer.
* This is the first step towards porting ClassiCube: the renderer is the part ClassiCube needs from a graphics card. Networking and more of the C library still have to come.
* Tests: `tests/l3d_test.c` checks the sine table against libm, the 64/32 divide, exact pixel counts and depths of walls, culling, draw-order independence, textures, tint, alpha, a perspective-correct floor, fog, clipping, camera turns and 30,000 random wild triangles under ASan/UBSan; it also checks that the header builds as freestanding 32-bit code with no helper calls. `tests/run32.c` plays the demo (look, walk, jump, break and place blocks, hostile mouse values).
* Release files: `releases/leacteos-v27-blocky.bin` and `.iso`.

## v28 "Classic": ClassiCube runs on LeactedOS (first port, offline singleplayer)
* **ClassiCube** (the free Minecraft Classic-style game, https://www.classicube.net) now builds as a LeactedOS big app: `sh sdk/classicube/build.sh` clones ClassiCube at the pinned commit (`sdk/classicube/classicube.pin`), applies `classicube.patch` (a new `PLAT_LEACTED` platform block), adds our platform layer (`Platform_Leacted.c`, `Window_Leacted.c`, `cc_app.c`) and links it with `ccrt.c` (64-bit division and a small libm on the x87 unit). Output: `sdk/out/classicube.lapp`, copied to `releases/classicube.lapp`.
* It uses ClassiCube's own fixed-point software renderer (SoftFP, no floating point in the drawing) at 256x160, scaled up onto a 640x400 window, with its bundled free texture pack and a 64x64x64 generated singleplayer world. Click the window to capture the mouse; W A S D, Space, mouse look, left/right button break and place blocks, number keys and wheel pick blocks, Esc opens the pause menu and gives the mouse back. One game frame runs per desktop tick, so the rest of the OS stays responsive.
* The kernel now switches the x87 floating point unit on at boot (apps may use floats now; the kernel itself still does not).
* At the v28 release, multiplayer, saving maps/options, and sound were not implemented. FAT-backed saves and texture packs were added in v30; multiplayer and sound remain future work. ClassiCube installs to the root of the first FAT drive as a package up to 3 MB.
* Install on the disk image: `python3 tools/mkfat.py` (see the DOOM section), open the drive, double-click `CLASSICU.LAPP`.
* Test: `sh tests/run_all.sh` builds ClassiCube too when you set `CLASSICUBE=1` (needs network the first time) and runs `tests/run32.c` scenario "ClassiCube" (look, walk, jump, break/place, hostile mouse values).

## v29 "Depot": larger App Store packages
* The App Store and `leact-get` now download packages up to **3 MB**. Small apps remain in LeactedFS; larger apps are saved to the first attached FAT drive.
* The repository includes DOOM and ClassiCube. DOOM still needs a WAD on the FAT drive; ClassiCube is bundled for offline singleplayer.

## v30 "Archive": FAT storage and ClassiCube saves
* The File Manager can create folders and files, delete FAT entries, and copy or move files between FAT and LeactedFS. FAT directory copy is not supported.
* App API 4 adds FAT-backed storage. ClassiCube stores options, texture packs, and worlds under `CLASSIC/` on the first FAT drive.
* The updated ClassiCube package requires API 4; boot the v30 kernel before installing it on an older v29 system.
* Release files: `releases/leacteos-v30-archive.bin` and `releases/leacteos-v30-archive.iso`.

## v31 "Pinecone": LeactedOS Alpine (real Linux in a window)
* **LeactedOS Alpine** runs real Alpine Linux (RISC-V, with its own `apk` package manager) inside LeactedOS: a software RISC-V emulator (TinyEMU, MIT) built into a big app. It is emulated, so it is slow: the prompt appears in under a minute.
* **Install:** Settings > "Install LeactedOS Alpine...". Attach a FAT drive that holds `ALPINE/KERNEL.IMG` and `ALPINE/INITRD.CPI`; the installer lists the FAT drives with enough free space (a bigger external drive works) and copies the files into a new `ALPINE` folder. It never formats, overwrites or deletes anything. Needs QEMU `-m 256`.
* **Network:** app API 6 adds DNS and TCP calls. Add `-nic user,model=rtl8139` to QEMU, start Alpine, type `net-up`, then `apk update` / `apk add ...` work (http only; `ping` only answers from the gateway).
* Faster desktop: the memory copy/fill routines use `rep movs/stos`.
* Release files: `releases/leacteos-v31-pinecone.bin` and `releases/leacteos-v31-pinecone.iso`. Build details: `sdk/alpinevm/build.sh`, `vm/alpine-riscv/README.md`.

## v31.1 "Modern": LModern theme and smooth shapes
* App API 7 adds anti-aliased drawing: `circle_aa`, `ring_aa`, `rrect` (rounded rectangle, filled or outline) and `line_aa`. Edge pixels are blended with the background; only edge pixels are computed, the inside uses the fast fill. Kernel helpers: `fill_circle_aa`, `ring_circle_aa`, `rrect_aa`, `line_aa`, and `aa_alpha` for translucent shapes (for the planned LModern theme).
* **LModern theme:** a light, flat, XFCE-style desktop (Settings > Appearance, or `theme lmodern`): thin top panel with an Applications menu, window buttons, network/sound dots and the clock; a floating rounded dock at the bottom with the pinned apps; rounded windows with round close/minimise buttons; a soft blue wallpaper built from smooth circles. Settings is a little more compact to fit the fourth theme.
* The radio buttons and the Unity circles now use smooth circles. `isqrt` is now fast (it was a linear loop).
* Release files: `releases/leacteos-v31.1-modern.bin` and `releases/leacteos-v31.1-modern.iso`.

## v31.2 "Arcade": Alpine in the Start menu and 7 new apps
* Start menu > "LeactedOS Alpine" runs `ALPINE/ALPINEVM.LAPP` (or `ALPINEVM.LAPP` in the top folder of LeactedFS or a FAT drive); with no Alpine files it opens the installer. The installer now copies `ALPINEVM.LAPP` too when the pack has it.
* 7 new apps in the repo (App Store / `leact-get install NAME`): `breakout`, `connect4`, `memory`, `asteroids` (games) and `inputtest`, `gfxtest`, `bench` (Input Test, Display Test, Benchmark).
* Release files: `releases/leacteos-v31.2-arcade.bin` and `releases/leacteos-v31.2-arcade.iso`.
## v31.3 "React" : Windows exe runer and more not out yet still in devlepment
## New website Windows XP themed
* the website is powered By Github Pages
* website at https://avarabb990.github.io/LeactedOS-Project/
* With a Windows XP theme that looks like lindowsos or linspireos 
