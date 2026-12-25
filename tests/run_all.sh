#!/bin/sh
# Build the sample apps and run every test:  sh tests/run_all.sh   (from the project folder)
set -e
cd "$(dirname "$0")/.."
make -C sdk >/dev/null
python3 tests/gen_images.py >/dev/null
# 1. real compiled apps, executed as 32-bit code at two different addresses
gcc -m32 -std=gnu11 -O1 -Wall -Wextra -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -nostdlib -static \
    -Wl,-N -Wl,--no-warn-rwx-segments -o tests/run32 tests/run32.c
for a in hello snake doodle minesweeper tetris game2048 pong stopwatch mousemaze l3dblocks breakout connect4 memory asteroids inputtest gfxtest bench; do ./tests/run32 sdk/out/$a.lapp tests/out/app_$a.ppm | tail -1; done
for a in cube3d maze3d crashtest; do ./tests/run32 repo/pkg/$a.lapp tests/out/app_$a.ppm | tail -1; done
# 1a00. ClassiCube port (optional: needs git access to GitHub the first time)
if [ -n "$CLASSICUBE" ]; then sh sdk/classicube/build.sh && ./tests/run32 sdk/out/classicube.lapp | tail -2; fi
# 1a0. Leacted3D, the software 3D renderer (sdk/leacted3d.h): exact maths, depth, textures, fog, clipping, fuzzing under ASan/UBSan
gcc -m64 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=undefined -Wall -Wextra -Wno-unused-function -o tests/out/l3d_test tests/l3d_test.c -lm
./tests/out/l3d_test | tail -1
# the engine must also build as 32-bit freestanding code with no libgcc helpers
gcc -m32 -std=gnu11 -O2 -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -c tests/l3d_link.c -o tests/out/l3d_link.o
if nm tests/out/l3d_link.o | grep -q ' U '; then echo 'FAIL: leacted3d.h needs library helpers'; exit 1; fi
# 1a. look inside the games: line clears, merges, random-play soak under ASan
for d in TETRIS 2048; do
    gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -DAPP_$d -o tests/out/unit_$d tests/app_unit.c
    ./tests/out/unit_$d
done
# 1a2. DOOM: build the port; with game data (DOOM_WAD=/path/to/any.wad) also run it for real as 32-bit code
make -C sdk/doom >/dev/null
if [ -n "$ALPINE_DIR" ]; then ./tests/run32 sdk/out/alpinevm.lapp tests/out/alpine "$ALPINE_DIR" | tail -5; fi   # dir holding ALPINE/KERNEL.IMG and ALPINE/INITRD.CPI (with the net modules the web fetch is tested too)
if [ -n "$DOOM_WAD" ]; then ./tests/run32 sdk/out/doom.lapp tests/out/doom "$DOOM_WAD" | tail -1; fi
# 1b. the TCP/IP stack and HTTP client against a fake network (DHCP, DNS, TCP, loss, redirects...)
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -I. -o tests/net_test tests/net_test.c
./tests/net_test | tail -1
# 1b2. TLS: crypto known-answer tests (SHA-2, AES-GCM, X25519, RSA, ECDSA), the root table against the real CA bundle,
#      then the TLS client against a real openssl s_server (needs openssl; skipped without it)
python3 tests/crypto_vectors.py >/dev/null
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -I. -o tests/out/crypto_test tests/crypto_test.c
./tests/out/crypto_test tests/out/vectors.txt
python3 tests/crypto_vectors.py check | tail -1
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -I. -o tests/out/roots_test tests/roots_test.c
./tests/out/roots_test
gcc -m32 -std=gnu11 -O2 -Wall -Wextra -Wno-unused-function -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -mno-sse -mno-mmx -nostdlib -static -Wl,--no-warn-rwx-segments -I. -o tests/out/crypto32 tests/crypto32.c
./tests/out/crypto32
sh tests/tls_interop.sh | tail -1
# 1c. the JavaScript interpreter, the web engine (DOM, CSS, layout, forms) and the image decoders on their own
for t in js_test web_dom_test web_css_test web_lay_test web_ui_test; do
    gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wextra -Wno-unused-function -Wno-misleading-indentation -o tests/out/$t tests/$t.c
    ./tests/out/$t | tail -1
done
# 1d. the boot loader (stage 1 + 2) is run on a small x86 emulator against the disk the Installer wrote
#     (host_test writes tests/out/installed_disk.img below; checked after it)
# 2. the whole OS (File Manager, apps, windows...) on the PC with the same app sources built natively
for a in hello snake doodle; do
    gcc -m64 -O1 -g -fsanitize=address,undefined -Dlapp_main=${a}_main -c sdk/apps/$a.c -o tests/out/$a.o
done
gcc -m64 -O1 -g -fsanitize=address,undefined -Wall -Wno-unused-function -o host_test host_test.c tests/out/hello.o tests/out/snake.o tests/out/doodle.o
ASAN_OPTIONS=detect_leaks=0 ./host_test
# 3. boot the disk the Installer just wrote, then the install CD built from the kernel (needs python3)
python3 tests/boot_emu.py tests/out/installed_disk.img
make -s
python3 tools/mkiso.py leacteos.bin tests/out/leacteos.iso
python3 tests/boot_emu.py tests/out/leacteos.iso
# the multiboot magic and info pointer must survive the segment setup in _start (loading AX used to destroy the magic)
objdump -d leacteos.bin --start-address=0x100010 --stop-address=0x100060 | awk '/mov +%eax,%edi/{a=1} /mov +\$0x10,%ax/{if(!a){print "FAIL: EAX clobbered before it is saved"; exit 1}} /push +%edi/{p=1} END{if(!p){print "FAIL: magic not pushed"; exit 1} print "entry: magic kept (ok)"}'
