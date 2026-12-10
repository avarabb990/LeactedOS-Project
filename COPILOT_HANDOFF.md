# Handoff for GitHub Copilot: LeactedOS / ClassiCube port

You are continuing work on **LeactedOS XP**, a hobby operating system (freestanding 32-bit x86, one big `kernel.c`, apps in the `.lapp` format). The owner (avarabb990) tests on real QEMU. Read `README.md` and `BUILDING.md` first. Be careful, test everything, and do not break what already works.

## Current state (v28 "Classic")
* Every release has a codename: v26 Mousey, v27 Blocky, v28 Classic. Keep the name "LeactedOS"; next release gets a new codename (set `OS_VERSION` / `OS_CODENAME` in `kernel.c`, files `releases/leacteos-vNN-codename.bin/.iso`).
* **Leacted3D** (`sdk/leacted3d.h`): our own integer software 3D renderer. Demo: `sdk/apps/l3dblocks.c` ("Leacted3D Blocks"). Tests: `tests/l3d_test.c`.
* **ClassiCube port** (`sdk/classicube/`): runs offline singleplayer, fixed-point software renderer (ClassiCube's own SoftFP backend, not Leacted3D), 256x160 scaled to a 640x400 window; the owner reported about 1 fps with the first float-based SoftGPU build under QEMU, so SoftFP was switched in, one game frame per `EV_TICK`. Build: `sh sdk/classicube/build.sh` (clones ClassiCube at the commit in `classicube.pin`, applies `classicube.patch`, copies our platform files in). Output `sdk/out/classicube.lapp` and `releases/classicube.lapp`.
  * `Platform_Leacted.c`: heap allocator, timing from `api->ticks()` (100 Hz), fake file system (every file call fails, making a folder "succeeds"), `Leacted_Setup()` / `Leacted_Frame()`.
  * `Window_Leacted.c`: scancode to key mapping via `key_held`, mouse capture via the API 3 calls, framebuffer handed to `cc_app.c`.
  * `cc_app.c`: the `LAPP_MAIN` event handler (EV_TICK runs a frame, EV_DRAW blits).
  * `ccrt.c`: 64-bit division helpers and a tiny libm using x87 instructions. The kernel turns the x87 unit on at boot (`kernel.c`, search for `fninit`).
* Verified only in the pretend-API test harness (`tests/run32.c`, scenario "ClassiCube"). **It has not yet been run on real QEMU. Ask the owner to try it before building on it.**

## Hard rules
* Apps run on the kernel stack (256 KB), one big app at a time (12 MB image + bss), no preemption, drawing is only allowed inside `EV_DRAW`.
* Never edit `tests/net_test` into git (it is an untracked build product): commit with `git add -f -A . ':!tests/net_test'` then `git reset -q tests/net_test`.
* Commit messages end with: `Co-Authored-By: Claude Sonnet 5.5 <noreply@anthropic.com>` is for Claude only; as Copilot use your own trailer.
* Tests: `sh tests/run_all.sh` (about 2.5 minutes; set `CLASSICUBE=1` to include the ClassiCube build). The only expected failure in the sandbox is the TLS interop test ("certificate not valid yet", clock related). Quick ClassiCube check: `./tests/run32 sdk/out/classicube.lapp`. Rebuild the harness with: `gcc -m32 -std=gnu11 -O1 -Wall -Wextra -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -nostdlib -static -Wl,-N -Wl,--no-warn-rwx-segments -o tests/run32 tests/run32.c`.
* ClassiCube files use CRLF line endings: when scripting edits to the cloned source keep them (open with `newline=''`), then regenerate `sdk/classicube/classicube.patch` with `git diff`.
* Never ask the owner to paste secrets (API keys) in chat.

## Next steps, in order
1. **Real-QEMU check** of `releases/classicube.lapp`: copy it to a FAT disk (see the DOOM section of the README, `tools/mkfat.py`), open it, click the window. Fix anything that differs from the harness (speed, keys, mouse capture, wheel). Report the fps number shown in-game (top-left).
2. **Speed**: if it is slow, try 256x160 (`LC_FB_W/LC_FB_H` in `Window_Leacted.c`, and the 2x scale in `Leacted_Pointer`/`cc_app.c`), smaller view distance (`DEFAULT_VIEWDIST` in the patch), or fixed-point ideas.
3. **Saving**: give apps a file API (new `LAPP_API_VERSION 4` in `sdk/leact.h`: open/read/write/close on LeactedFS and FAT, files bigger than 4 KB). Then implement the `File_*` and `Directory_*` functions in `Platform_Leacted.c` so options and maps persist.
4. **Networking for ClassiCube**: the kernel has TCP and TLS. Add socket calls to the app API (API v4/v5: connect, send, recv, close, non-blocking, DNS), implement the socket functions in `Platform_Leacted.c`, undefine `CC_NO_SOCKETS`, enable `CC_BUILD_NETWORKING`, add the HTTP/TLS client bits ClassiCube needs (see `Http.c`, `SSL.c`; the console ports use `CC_NET_BACKEND_BUILTIN`). First goal: join a classic server over plain TCP (`mc://` args), then the texture pack download.
5. **Sound** (optional), a main-menu entry in the app so the player can pick singleplayer/multiplayer, and adding the ClassiCube build to `tests/run_all.sh` by default.

## Working style
Small, tested steps; run the tests before every commit; explain results to the owner in plain words. If something cannot be tested here (QEMU is not available in the sandbox), say so clearly and ask the owner to test.
