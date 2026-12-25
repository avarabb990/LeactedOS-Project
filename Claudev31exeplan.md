# Claude task: LeactedOS v31 experimental Alpine Linux VM

You are working in the `avarabb990/LeactedOS-Project` repository. Read `README.md`, `COPILOT_CONTEXT.md`, `COPILOT_HANDOFF.md`, and `BUILDING.md` before changing code.

## Release and project status

- The current released OS is **LeactedOS v31.2 "Arcade"** (v31.1 "Modern", v31 "Pinecone" added the Alpine VM; v30 was "Archive").
- The next release being planned is **v31**, an experimental release focused on running a lightweight Alpine Linux guest.
- v31 does not have a codename yet. Do not invent one, change the OS version, or create v31 release artifacts without asking the owner.
- The existing kernel `vmprobe` command only reports CPU virtualization-related CPUID flags. It is not a VM, does not boot a guest, and does not prove nested virtualization works.
- The desired result is a real Alpine Linux terminal running as a guest, where Alpine's own `apk` package manager can be used. This is **not** Android APK support.

## Goal

Investigate and, if technically feasible, implement a small experimental Linux VM for LeactedOS. The owner's desired eventual UX is a **Settings** button to install Alpine and open a guest terminal. Do not add a UI that claims to install or run Linux until the guest actually boots and accepts terminal input.

## Work in this order

1. **Inspect and report the architecture constraints.** LeactedOS is a freestanding 32-bit x86 kernel. Check its current CPU mode, memory map/allocator, disk and FAT support, timer, keyboard/input handling, interrupts, and QEMU launch setup. Verify how the existing `vmprobe` is used. Do not assume a `vmprobe` result means VMX/SVM is usable: actual hardware virtualization setup, nested virtualization, memory management, and device emulation are separate requirements.
2. **Choose and prove the smallest viable execution approach.** Compare hardware-assisted virtualization with a small software emulator/interpreter suitable for this kernel. Establish whether Alpine's architecture, kernel, init, memory needs, and storage/network expectations can work. Prefer a tiny Alpine guest/image and minimal emulated devices. Do not download or bundle a large distro image until the architecture path is proven.
3. **Build a minimal end-to-end prototype before UI work.** It must boot a Linux guest and reach a usable shell. Demonstrate that `apk` runs in the guest (network access can be a later milestone if necessary). Keep guest files in an explicitly selected FAT disk/image and never overwrite the OS disk or user data without clear confirmation.
4. **Only after the prototype works**, add a clearly labeled experimental Settings install/start/stop flow, with resource limits and honest error messages. If the VM requires host/QEMU configuration, document the exact requirements.
5. **Test and report limitations.** Run the smallest relevant tests after each milestone, then the required kernel/host tests. Ask the owner to run QEMU tests when a real QEMU environment is required. Do not claim real-QEMU validation if it was not performed.

## Scope and safety rails

- Keep v31 experimental and incremental. Do not implement unrelated features, bump the release number, choose a codename, publish packages, or build a v31 ISO/binary until asked.
- Do not write a fake terminal or demo output that looks like Linux; the shell must be provided by a booted guest.
- Do not assume Alpine x86_64 can run inside this 32-bit kernel. Verify guest architecture compatibility and explain any requirement to move LeactedOS or the guest to another CPU mode.
- Avoid implementing an entire PC emulator from scratch in one step. If no viable path is available, stop after a tested feasibility report and propose a narrow next step rather than adding a nonfunctional Settings button.
- Preserve existing user changes. Inspect `git status` before work and do not revert unrelated or generated changes.
- Keep changes surgical, use existing project conventions, and add focused tests for new behavior.

## First response expected

Before substantial implementation, summarize the concrete feasibility findings: whether a guest can realistically run under the current 32-bit protected-mode kernel, what the first technical blocker is, and the smallest testable prototype. If a necessary architectural choice is ambiguous, ask the owner before committing to a large implementation.
