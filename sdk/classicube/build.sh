#!/bin/sh
# Build ClassiCube as a LeactedOS app:  sh sdk/classicube/build.sh   (needs git, gcc -m32, ld, python3, network for the first clone)
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
work=${CC_WORK:-/tmp/classicube-build}
pin=${CC_PIN:-$(cat "$here/classicube.pin")}
if [ ! -d "$work/src/.git" ]; then
    mkdir -p "$work"; git clone --depth 1 https://github.com/ClassiCube/ClassiCube.git "$work/src"
    [ -n "$pin" ] && git -C "$work/src" fetch --depth 1 origin "$pin" && git -C "$work/src" checkout "$pin"
fi
cd "$work/src"
git checkout -q -- . 2>/dev/null || true
git apply "$here/classicube.patch"
mkdir -p src/leacted out; rm -f out/*.o
python3 - <<PY
d=open("misc/cc_textures.zip","rb").read()
open("misc/leacted_tex.h","w").write("const char ccTextures[%d] = {\n"%len(d)+",".join(str(b) for b in d)+"\n};\nconst int ccTextures_length = %d;\n"%len(d))
PY
cp "$here/Platform_Leacted.c" "$here/Window_Leacted.c" src/leacted/
CFLAGS="-m32 -std=gnu11 -O2 $CC_EXTRA -w -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables \
  -fcf-protection=none -mno-sse -mno-mmx -mfpmath=387 -nostdlib -U__linux__ -U__linux -Ulinux -U__unix__ -U__unix -Uunix -DPLAT_LEACTED \
  -I$here/libc -I$root/sdk -I$here"
for f in src/*.c src/leacted/*.c; do
    case $f in
        src/Launcher.c|src/LScreens.c|src/LWeb.c|src/LWidgets.c) continue;;
        src/Window_*|src/Platform_*|src/Audio_*|src/Graphics_*|src/LBackend*|src/_*|src/SSL.c|src/Certs.c) 
            case $f in src/Graphics_SoftGPU.c|src/Graphics_SoftFP.c|src/Audio_Null.c) ;; *) continue;; esac;;
    esac
    gcc $CFLAGS -c $f -o out/$(basename $f .c).o
done
gcc $CFLAGS -c "$here/cc_app.c" -o out/cc_app.o
gcc $CFLAGS -c "$here/ccrt.c" -o out/ccrt.o
gcc $CFLAGS -c "$root/sdk/leact_rt.c" -o out/leact_rt.o
ld -m elf_i386 --no-warn-rwx-segments -nostdlib -q -T "$root/sdk/app.ld" out/*.o -o out/classicube.elf
python3 "$root/tools/mkapp.py" out/classicube.elf -o "$root/sdk/out/classicube.lapp" --name "ClassiCube" --size 640x400 --big --api 3
