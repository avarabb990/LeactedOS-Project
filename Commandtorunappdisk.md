# Command to run LeactedOS with the app disk

Run this from the repository folder in the Codespaces terminal:

```bash
qemu-system-i386 -boot c -m 256 -vga std -nic user,model=rtl8139 -drive file=leacted.img,format=raw,if=ide,index=0 -drive file=apps.img,format=raw,if=ide,index=1
```
