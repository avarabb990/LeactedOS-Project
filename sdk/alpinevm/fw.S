/* Minimal M-mode firmware for the LeactedOS VM: a tiny SBI (base, timer, legacy console, reset).
 * Loaded at 0x80000000 by the emulator; starts the kernel at 0x80200000 in S-mode. */
#define UART   0x10000000
#define CLINT_CMP 0x02004000
#define HTIF   0x40008000
        .section .text
        .globl _start
_start:
        la      t0, trap
        csrw    mtvec, t0
        la      t0, save
        csrw    mscratch, t0
        li      t0, 0xb1ff
        csrw    medeleg, t0
        li      t0, 0x222
        csrw    mideleg, t0
        csrw    mie, zero
        li      t0, 7
        csrw    mcounteren, t0
        li      t0, 0x1800
        csrc    mstatus, t0
        li      t0, 0x800
        csrs    mstatus, t0
        li      t0, 0x80200000
        csrw    mepc, t0
        mret

        .align 2
trap:
        csrrw   t6, mscratch, t6
        sd      t0, 0(t6)
        sd      t1, 8(t6)
        sd      t2, 16(t6)
        csrr    t0, mcause
        bgez    t0, exc
        /* machine timer interrupt: hand it to the kernel as a supervisor timer interrupt */
        li      t1, 0x80
        csrc    mie, t1
        li      t1, 0x20
        csrs    mip, t1
        j       ret
exc:
        li      t1, 9
        bne     t0, t1, bad
        csrr    t1, mepc
        addi    t1, t1, 4
        csrw    mepc, t1
        li      t0, 0x10
        beq     a7, t0, base
        li      t0, 0x54494D45
        beq     a7, t0, time_ext
        li      t0, 0x53525354
        beq     a7, t0, srst
        beqz    a7, set_timer
        li      t0, 1
        beq     a7, t0, putchar
        li      t0, 2
        beq     a7, t0, getchar
        li      t0, 8
        beq     a7, t0, shutdown
        li      a0, -2
        li      a1, 0
        j       ret
time_ext:
        bnez    a6, notsup
set_timer:
        li      t1, CLINT_CMP
        sw      a0, 0(t1)
        srli    t2, a0, 32
        sw      t2, 4(t1)
        li      t1, 0x20
        csrc    mip, t1
        li      t1, 0x80
        csrs    mie, t1
        li      a0, 0
        li      a1, 0
        j       ret
putchar:
        li      t1, UART
        sb      a0, 0(t1)
        li      a0, 0
        j       ret
getchar:
        li      a0, -1
        j       ret
srst:
shutdown:
        li      t1, HTIF
        li      t2, 1
        sw      t2, 0(t1)
        sw      zero, 4(t1)
1:      j       1b
base:
        li      a0, 0
        li      a1, 0
        beqz    a6, b_spec
        li      t0, 1
        beq     a6, t0, b_id
        li      t0, 2
        beq     a6, t0, b_ver
        li      t0, 3
        beq     a6, t0, b_probe
        j       ret              /* mvendorid / marchid / mimpid: 0 */
b_spec: li      a1, 2            /* SBI v0.2 */
        j       ret
b_id:   li      a1, 0x4c
        j       ret
b_ver:  li      a1, 1
        j       ret
b_probe:
        /* a0 = extension id asked about; a1 = 1 if we have it */
        li      t0, 0x10
        beq     a0, t0, yes
        li      t0, 0x54494D45
        beq     a0, t0, yes
        li      t0, 0x53525354
        beq     a0, t0, yes
        li      a1, 0
        li      a0, 0
        j       ret
yes:    li      a1, 1
        li      a0, 0
        j       ret
notsup:
        li      a0, -2
        li      a1, 0
        j       ret
bad:    /* an exception the kernel should have handled itself: stop */
        li      t1, UART
        li      t2, '!'
        sb      t2, 0(t1)
        csrr    t2, mcause
        j       srst
ret:
        ld      t0, 0(t6)
        ld      t1, 8(t6)
        ld      t2, 16(t6)
        csrrw   t6, mscratch, t6
        mret

        .section .bss
        .align 4
save:   .space 64
