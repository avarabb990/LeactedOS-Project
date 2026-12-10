# Command to run LeactedOS with the app disk

Run this from the repository folder in the Codespaces terminal:

```bash
qemu-system-i386 -boot c -m 256 -vga std -nic user,model=rtl8139 -drive file=leacted.img,format=raw,if=ide,index=0 -drive file=apps.img,format=raw,if=ide,index=1
```

## Install v30 Archive onto `leacted.img`

Boot the v30 installer ISO with `leacted.img` attached as the target hard disk:

```bash
qemu-system-i386 -cdrom releases/leacteos-v30-archive.iso -boot d -m 256 -vga std -nic user,model=rtl8139 -drive file=leacted.img,format=raw,if=ide,index=0
```

In LeactedOS, open **Installer** and install to the attached hard disk (`leacted.img`).
