# Alpine Linux VM prototype (experimental, v31 work)

Status: Alpine Linux (riscv64, kernel 7.3.8-lts, Alpine 3.25.0 minirootfs) boots to a shell and runs `apk`
inside a patched TinyEMU on a normal Linux host, and in real `qemu-system-riscv64`. It does NOT run inside
LeactedOS yet (that needs the emulator as a LeactedOS app plus RAM, disk and console APIs).

Files
- `tinyemu-lvm.patch`  patch against fernandotcl/TinyEMU (MIT): 16550 UART, modern device-tree ISA properties,
  reserved memory for the firmware, `time` CSR, rng-seed, initrd placement.
- `fw.S`               tiny M-mode firmware (SBI base/timer/legacy console/reset). Build:
  `clang --target=riscv64 -march=rv64imac -mabi=lp64 -nostdlib -static -fuse-ld=lld -Wl,-Ttext=0x80000000 -o fw.elf fw.S && llvm-objcopy -O binary fw.elf fw.bin`
- `mkinitramfs.py`     turns the Alpine minirootfs tarball into a gzip cpio initramfs with a small /init.
- `alpine.cfg`, `runvm.py`  TinyEMU config and a test runner that types commands.

Kernel/rootfs come from Alpine (`linux-lts-*.apk` boot/vmlinuz-lts, gunzipped to `Image`; minirootfs tarball).
Known quirk: with the 16550 as the only console the kernel's own messages stop after ~1 s; the cmdline
keeps the early console (`keep_bootcon quiet`).
