#ifndef VM_MACHINE_H
#define VM_MACHINE_H
#include <stdint.h>
typedef struct VM VM;
typedef void (*vm_tx_fn)(void *opaque, uint8_t ch);
/* a RISC-V 64 machine (CLINT, PLIC, 16550 UART, power-off device) with ram_mb MB of RAM; fw = M-mode firmware (at RAM base) */
VM *vm_create(uint32_t ram_mb, const uint8_t *fw, uint32_t fw_len, vm_tx_fn tx, void *tx_opaque, const uint32_t seed[8]);
uint8_t *vm_ram(VM *s);                 /* guest RAM (guest physical 0x80000000); copy the kernel to +0x200000 */
uint32_t vm_ram_size(VM *s);
void vm_boot(VM *s, uint32_t kernel_size, uint32_t initrd_off, uint32_t initrd_size, const char *cmdline);
void vm_key(VM *s, uint8_t ch);         /* a byte typed on the console */
uint32_t vm_idle_hits(VM *s);   /* how many times the guest was found asleep (the app uses it to hand the frame back to the desktop) */
void vm_run(VM *s, int max_cycles);
int vm_powered_off(VM *s);
uint64_t vm_cycles(VM *s);
uint64_t vm_time(VM *s);
#endif
