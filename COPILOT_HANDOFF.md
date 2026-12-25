# Handoff for GitHub Copilot: LeactedOS / ClassiCube port

You are continuing work on **LeactedOS XP**, a hobby operating system (freestanding 32-bit x86, one big `kernel.c`, apps in the `.lapp` format). The owner (avarabb990) tests on real QEMU. Read `README.md` and `BUILDING.md` first. Be careful, test everything, and do not break what already works.

## Current state (v31.2 "Arcade")
* v31.2 adds Start menu > LeactedOS Alpine (`alpine_launch`, runs `ALPINE/ALPINEVM.LAPP`; the installer copies the app too) and 7 repo apps (`breakout`, `connect4`, `memory`, `asteroids`, `inputtest`, `gfxtest`, `bench`; sources in `sdk/apps/`, packages in `repo/pkg/`). Release files: `releases/leacteos-v31.2-arcade.bin` and `.iso`.

## Previous state (v31.1 "Modern")
* v31.1 adds app API 7 (smooth shapes: `circle_aa`, `ring_aa`, `rrect`, `line_aa`; kernel `aa_*` helpers) and the LModern theme (light XFCE-style top panel, floating dock, rounded windows; `TH_LMODERN`, `bar_lmodern`, `lm_window`). Release files: `releases/leacteos-v31.1-modern.bin` and `.iso`. Tested in real QEMU by the owner.

## Previous state (v31 "Pinecone")
* v31 adds LeactedOS Alpine: a real Alpine Linux guest (RISC-V, TinyEMU) as a big app (`sdk/alpinevm/`), app API 6 (network: `dns_lookup`, `tcp_*`), a user-mode NAT gateway in the app (`alpinenet.c`), and Settings > "Install LeactedOS Alpine..." (kernel.c, `alpinst_*`). Alpine files live in `ALPINE/` on the first FAT drive that holds `ALPINE/KERNEL.IMG`.
* Release files: `releases/leacteos-v31-pinecone.bin` and `.iso`. Tested in real QEMU by the owner: boot, `net-up`/`apk`, installer.

## Previous state (v30 "Archive")
* Every release has a codename. Keep the name "LeactedOS"; the next release needs a new codename (set `OS_VERSION` / `OS_CODENAME` in `kernel.c`, files `releases/leacteos-vNN-codename.bin/.iso`).
* **Leacted3D** (`sdk/leacted3d.h`): our own integer software 3D renderer. Demo: `sdk/apps/l3dblocks.c` ("Leacted3D Blocks"). Tests: `tests/l3d_test.c`.
* **ClassiCube port** (`sdk/classicube/`): runs offline singleplayer, fixed-point software renderer (ClassiCube's own SoftFP backend, not Leacted3D), 256x160 scaled to a 640x400 window; one game frame per `EV_TICK`. Build: `sh sdk/classicube/build.sh` (clones the pinned ClassiCube commit, applies `classicube.patch`, copies our platform files in). Output `sdk/out/classicube.lapp`; the App Store copy is `repo/pkg/classicube.lapp`.
  * `Platform_Leacted.c`: heap allocator, timing from `api->ticks()` (100 Hz), and FAT-backed file/directory access in `CLASSIC/`; options, texture packs, and world data persist on the FAT disk. `Leacted_Setup()` / `Leacted_Frame()`.
  * ClassiCube now requires app API 4. Existing v29 installations need the v30 kernel before installing the updated `classicube` App Store package.
  * `Window_Leacted.c`: scancode to key mapping via `key_held`, mouse capture via the API 3 calls, framebuffer handed to `cc_app.c`.
  * `cc_app.c`: the `LAPP_MAIN` event handler (EV_TICK runs a frame, EV_DRAW blits).
  * `ccrt.c`: 64-bit division helpers and a tiny libm using x87 instructions. The kernel turns the x87 unit on at boot (`kernel.c`, search for `fninit`).
* FAT operations are covered by the host integration tests and ClassiCube builds/runs in the pretend-API harness (`tests/run32.c`). **The new storage behavior has not yet been tested on real QEMU.**
* Release files: `releases/leacteos-v30-archive.bin` and `releases/leacteos-v30-archive.iso`.
* **v31 experimental Linux VM work has started.** The `vmprobe` terminal command reports CPU vendor and whether VMX/SVM and a hypervisor are exposed through CPUID; it does not test VM launch or nested virtualization. No VM engine or Settings installer exists yet. The kernel currently has no paging or virtualization support, so prove a guest can boot before building the UI.

## Hard rules
* Apps run on the kernel stack (256 KB), one big app at a time (12 MB image + bss), no preemption, drawing is only allowed inside `EV_DRAW`.
* Never edit `tests/net_test` into git (it is an untracked build product): commit with `git add -f -A . ':!tests/net_test'` then `git reset -q tests/net_test`.
* Commit messages: add your own co-author trailer; keep the Claude trailers only on commits Claude made.
* Tests: `sh tests/run_all.sh` (about 2.5 minutes; set `CLASSICUBE=1` to include the ClassiCube build). The only expected failure in the sandbox is the TLS interop test ("certificate not valid yet", clock related). Quick ClassiCube check: `./tests/run32 sdk/out/classicube.lapp`. Rebuild the harness with: `gcc -m32 -std=gnu11 -O1 -Wall -Wextra -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -nostdlib -static -Wl,-N -Wl,--no-warn-rwx-segments -o tests/run32 tests/run32.c`.
* ClassiCube files use CRLF line endings: when scripting edits to the cloned source keep them (open with `newline=''`), then regenerate `sdk/classicube/classicube.patch` with `git diff`.
* Never ask the owner to paste secrets (API keys) in chat.

## Next steps, in order
1. **Real-QEMU check**: boot the rebuilt kernel with a FAT disk, open ClassiCube, change options, browse texture packs, and save/reload a world. Confirm the `CLASSIC/` folder and files appear on the FAT disk.
2. **Speed**: if it is slow, try 256x160 (`LC_FB_W/LC_FB_H` in `Window_Leacted.c`, and the 2x scale in `Leacted_Pointer`/`cc_app.c`), smaller view distance (`DEFAULT_VIEWDIST` in the patch), or fixed-point ideas.
3. **Networking for ClassiCube**: the kernel has TCP and TLS. Add socket calls to the app API (next API version: connect, send, recv, close, non-blocking, DNS), implement socket functions in `Platform_Leacted.c`, enable `CC_BUILD_NETWORKING`, and add the HTTP/TLS client bits ClassiCube needs. First goal: join a classic server over plain TCP (`mc://` args), then texture-pack downloads.
4. **Sound** (optional), a main-menu entry in the app so the player can pick singleplayer/multiplayer, and adding the ClassiCube build to `tests/run_all.sh` by default.

## Working style
Small, tested steps; run the tests before every commit; explain results to the owner in plain words. If something cannot be tested here (QEMU is not available in the sandbox), say so clearly and ask the owner to test.
