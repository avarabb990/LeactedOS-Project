#!/bin/sh
# Build the "LeactedOS Alpine" app:  sh sdk/alpinevm/build.sh
# Needs: git, gcc -m32, ld, python3 and (first time) network for cloning TinyEMU (MIT).  clang+lld only if you change fw.S.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../..
work=${AVM_WORK:-/tmp/alpinevm-build}
pin=$(cat "$here/tinyemu.pin")
if [ ! -d "$work/tinyemu/.git" ]; then
    mkdir -p "$work"; git clone https://github.com/fernandotcl/TinyEMU "$work/tinyemu"
    git -C "$work/tinyemu" checkout -q "$pin"
fi
cd "$work/tinyemu"
git checkout -q -- . 2>/dev/null || true
git apply "$here/tinyemu-lvm.patch"
if [ "$REBUILD_FW" = 1 ]; then
    clang --target=riscv64 -march=rv64imac -mabi=lp64 -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x80000000 -Wl,--no-rosegment -o "$work/fw.elf" "$here/fw.S"
    llvm-objcopy -O binary "$work/fw.elf" "$work/fw.bin"
    python3 -c "d=open('$work/fw.bin','rb').read(); open('$here/fw_blob.h','w').write('/* generated from fw.S by build.sh (clang --target=riscv64) */\nstatic const unsigned char fw_blob[%d] = {\n%s\n};\n'%(len(d),','.join(str(b) for b in d)))"
fi
mkdir -p "$work/out"; rm -f "$work/out"/*.o
CF="-m32 -std=gnu11 -O2 -w -ffreestanding -fno-pic -fno-pie -fno-stack-protector -fno-builtin -fno-asynchronous-unwind-tables -fcf-protection=none -mno-sse -mno-mmx -nostdinc \
  -I$here/shim -I$here -I$work/tinyemu -I$root/sdk -isystem $root/sdk/doom/libc -isystem $(gcc -print-file-name=include) -D_GNU_SOURCE -DCONFIG_RISCV_MAX_XLEN=64 $AVM_EXTRA"
gcc $CF -DMAX_XLEN=64 -c riscv_cpu.c -o "$work/out/cpu64.o"
gcc $CF -DMAX_XLEN=32 -c riscv_cpu.c -o "$work/out/cpu32.o"
for f in softfp cutils iomem virtio; do gcc $CF -c $f.c -o "$work/out/$f.o"; done
for f in vm_machine vmrt alpinenet alpinevm_app; do gcc $CF -c "$here/$f.c" -o "$work/out/$f.o"; done
ld -m elf_i386 --no-warn-rwx-segments -nostdlib -q -T "$root/sdk/app.ld" "$work/out"/*.o -o "$work/out/alpinevm.elf"
mkdir -p "$root/sdk/out"
python3 "$root/tools/mkapp.py" "$work/out/alpinevm.elf" -o "$root/sdk/out/alpinevm.lapp" --name "LeactedOS Alpine" --size 640x294 --big --api 6
ls -l "$root/sdk/out/alpinevm.lapp"
