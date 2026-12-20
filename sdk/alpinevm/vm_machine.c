/*
 * RISC-V machine for the LeactedOS Alpine VM (derived from TinyEMU riscv_machine.c)
 * 
 * Copyright (c) 2016-2017 Fabrice Bellard
 *
 * Permission is hereby granted, free of charge, to any person obtaining a copy
 * of this software and associated documentation files (the "Software"), to deal
 * in the Software without restriction, including without limitation the rights
 * to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
 * copies of the Software, and to permit persons to whom the Software is
 * furnished to do so, subject to the following conditions:
 *
 * The above copyright notice and this permission notice shall be included in
 * all copies or substantial portions of the Software.
 *
 * THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
 * IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
 * FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL
 * THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
 * LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
 * OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN
 * THE SOFTWARE.
 */

#include <stdint.h>
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include "cutils.h"
#include "iomem.h"
#include "riscv_cpu.h"
#include "vm_machine.h"
#include "virtio.h"

uint64_t (*riscv_time_fn)(void *);
void *riscv_time_opaque;


#define VIRTIO_BASE_ADDR 0x40010000
#define VIRTIO_SIZE      0x1000
#define VIRTIO_IRQ       1
#define RAM_BASE_ADDR  0x80000000
#define CLINT_BASE_ADDR 0x02000000
#define CLINT_SIZE      0x000c0000
#define DEFAULT_HTIF_BASE_ADDR 0x40008000
#define PLIC_BASE_ADDR 0x40100000
#define PLIC_SIZE      0x00400000
#define UART_BASE_ADDR 0x10000000
#define UART_IRQ 10
#define LOW_RAM_SIZE   0x00010000 /* 64KB */
#define RTC_FREQ 10000000
#define RTC_FREQ_DIV 16 /* guest time = executed instructions / 16: the guest clock follows the work done, not the wall clock */

struct VM {
    PhysMemoryMap *mem_map;
    RISCVCPUState *cpu_state;
    uint64_t ram_size;
    uint64_t timecmp;
    uint32_t idle_hits;                 /* times vm_run found the guest asleep */
    uint64_t idle_skip;                 /* guest time added by skipping idle periods (wfi) */
    uint32_t plic_pending_irq, plic_served_irq;
    IRQSignal plic_irq[32];             /* IRQ 0 is not used */
    uint64_t htif_tohost, htif_fromhost;
    int powered_off;
    /* 16550 UART */
    uint8_t u_ier, u_lcr, u_mcr, u_dll, u_dlm, u_scr, u_rbr, u_rx_ready, u_thre_ip;
    uint8_t rxq[256]; int rxq_r, rxq_w;
    vm_tx_fn tx; void *tx_opaque;
    uint32_t seed[8];
    /* virtio-net (optional) */
    int virtio_count;
    VIRTIOBusDef vbus;
    EthernetDevice eth;
    vm_net_tx_fn net_tx; void *net_opaque;
};
typedef struct VM RISCVMachine;


static uint64_t rtc_get_time(RISCVMachine *m)
{
    return riscv_cpu_get_cycles(m->cpu_state) / RTC_FREQ_DIV + m->idle_skip;
}

static uint32_t htif_read(void *opaque, uint32_t offset,
                          int size_log2)
{
    RISCVMachine *s = opaque;
    uint32_t val;

    assert(size_log2 == 2);
    switch(offset) {
    case 0:
        val = s->htif_tohost;
        break;
    case 4:
        val = s->htif_tohost >> 32;
        break;
    case 8:
        val = s->htif_fromhost;
        break;
    case 12:
        val = s->htif_fromhost >> 32;
        break;
    default:
        val = 0;
        break;
    }
    return val;
}


static void htif_handle_cmd(RISCVMachine *s)
{
    if (s->htif_tohost == 1) s->powered_off = 1;       /* the guest asked to power off */
    s->htif_tohost = 0;
}

static void htif_write(void *opaque, uint32_t offset, uint32_t val,
                       int size_log2)
{
    RISCVMachine *s = opaque;

    assert(size_log2 == 2);
    switch(offset) {
    case 0:
        s->htif_tohost = (s->htif_tohost & ~0xffffffff) | val;
        break;
    case 4:
        s->htif_tohost = (s->htif_tohost & 0xffffffff) | ((uint64_t)val << 32);
        htif_handle_cmd(s);
        break;
    case 8:
        s->htif_fromhost = (s->htif_fromhost & ~0xffffffff) | val;
        break;
    case 12:
        s->htif_fromhost = (s->htif_fromhost & 0xffffffff) |
            (uint64_t)val << 32;
        break;
    default:
        break;
    }
}

static uint32_t clint_read(void *opaque, uint32_t offset, int size_log2)
{
    RISCVMachine *m = opaque;
    uint32_t val;

    assert(size_log2 == 2);
    switch(offset) {
    case 0xbff8:
        val = rtc_get_time(m);
        break;
    case 0xbffc:
        val = rtc_get_time(m) >> 32;
        break;
    case 0x4000:
        val = m->timecmp;
        break;
    case 0x4004:
        val = m->timecmp >> 32;
        break;
    default:
        val = 0;
        break;
    }
    return val;
}
 
static void clint_write(void *opaque, uint32_t offset, uint32_t val,
                      int size_log2)
{
    RISCVMachine *m = opaque;

    assert(size_log2 == 2);
    switch(offset) {
    case 0x4000:
        m->timecmp = (m->timecmp & ~0xffffffff) | val;
        riscv_cpu_reset_mip(m->cpu_state, MIP_MTIP);
        break;
    case 0x4004:
        m->timecmp = (m->timecmp & 0xffffffff) | ((uint64_t)val << 32);
        riscv_cpu_reset_mip(m->cpu_state, MIP_MTIP);
        break;
    default:
        break;
    }
}

static void plic_update_mip(RISCVMachine *s)
{
    RISCVCPUState *cpu = s->cpu_state;
    uint32_t mask;
    mask = s->plic_pending_irq & ~s->plic_served_irq;
    if (mask) {
        riscv_cpu_set_mip(cpu, MIP_MEIP | MIP_SEIP);
    } else {
        riscv_cpu_reset_mip(cpu, MIP_MEIP | MIP_SEIP);
    }
}

#define PLIC_HART_BASE 0x200000
#define PLIC_HART_SIZE 0x1000

static uint32_t plic_read(void *opaque, uint32_t offset, int size_log2)
{
    RISCVMachine *s = opaque;
    uint32_t val, mask;
    int i;
    assert(size_log2 == 2);
    switch(offset) {
    case PLIC_HART_BASE:
        val = 0;
        break;
    case PLIC_HART_BASE + 4:
        mask = s->plic_pending_irq & ~s->plic_served_irq;
        if (mask != 0) {
            i = ctz32(mask);
            s->plic_served_irq |= 1 << i;
            plic_update_mip(s);
            val = i + 1;
        } else {
            val = 0;
        }
        break;
    default:
        val = 0;
        break;
    }
    return val;
}

static void plic_write(void *opaque, uint32_t offset, uint32_t val,
                       int size_log2)
{
    RISCVMachine *s = opaque;
    
    assert(size_log2 == 2);
    switch(offset) {
    case PLIC_HART_BASE + 4:
        val--;
        if (val < 32) {
            s->plic_served_irq &= ~(1 << val);
            plic_update_mip(s);
        }
        break;
    default:
        break;
    }
}

static void plic_set_irq(void *opaque, int irq_num, int state)
{
    RISCVMachine *s = opaque;
    uint32_t mask;

    mask = 1 << (irq_num - 1);
    if (state) 
        s->plic_pending_irq |= mask;
    else
        s->plic_pending_irq &= ~mask;
    plic_update_mip(s);
}

/* ---- 16550 UART: output goes to the app's terminal, input comes from its keyboard queue ---- */
static void uart_update_irq(RISCVMachine *s)
{
    int level = ((s->u_ier & 1) && s->u_rx_ready) || ((s->u_ier & 2) && s->u_thre_ip);
    set_irq(&s->plic_irq[UART_IRQ], level);
}
static uint32_t uart_read(void *opaque, uint32_t off, int size_log2)
{
    RISCVMachine *s = opaque;
    uint32_t v = 0;
    switch (off) {
    case 0:
        if (s->u_lcr & 0x80) v = s->u_dll;
        else { v = s->u_rbr; s->u_rx_ready = 0; uart_update_irq(s); }
        break;
    case 1: v = (s->u_lcr & 0x80) ? s->u_dlm : s->u_ier; break;
    case 2:
        if ((s->u_ier & 1) && s->u_rx_ready) v = 0xc4;
        else if ((s->u_ier & 2) && s->u_thre_ip) { v = 0xc2; s->u_thre_ip = 0; uart_update_irq(s); }
        else v = 0xc1;
        break;
    case 3: v = s->u_lcr; break;
    case 4: v = s->u_mcr; break;
    case 5: v = 0x60 | (s->u_rx_ready ? 1 : 0); break;
    case 6: v = 0xb0; break;
    case 7: v = s->u_scr; break;
    }
    return v;
}
static void uart_write(void *opaque, uint32_t off, uint32_t val, int size_log2)
{
    RISCVMachine *s = opaque;
    uint8_t ch = (uint8_t)val;
    switch (off) {
    case 0:
        if (s->u_lcr & 0x80) { s->u_dll = ch; break; }
        if (s->tx) s->tx(s->tx_opaque, ch);
        s->u_thre_ip = 1; uart_update_irq(s);
        break;
    case 1:
        if (s->u_lcr & 0x80) { s->u_dlm = ch; break; }
        s->u_ier = ch & 0xf;
        if (s->u_ier & 2) s->u_thre_ip = 1;
        uart_update_irq(s);
        break;
    case 3: s->u_lcr = ch; break;
    case 4: s->u_mcr = ch; break;
    case 7: s->u_scr = ch; break;
    }
}
static void uart_poll(RISCVMachine *s)
{
    if (s->u_rx_ready || s->rxq_r == s->rxq_w) return;
    s->u_rbr = s->rxq[s->rxq_r]; s->rxq_r = (s->rxq_r + 1) & 255; s->u_rx_ready = 1; uart_update_irq(s);
}

/* FDT machine description */

#define FDT_MAGIC	0xd00dfeed
#define FDT_VERSION	17

struct fdt_header {
    uint32_t magic;
    uint32_t totalsize;
    uint32_t off_dt_struct;
    uint32_t off_dt_strings;
    uint32_t off_mem_rsvmap;
    uint32_t version;
    uint32_t last_comp_version; /* <= 17 */
    uint32_t boot_cpuid_phys;
    uint32_t size_dt_strings;
    uint32_t size_dt_struct;
};

struct fdt_reserve_entry {
       uint64_t address;
       uint64_t size;
};

#define FDT_BEGIN_NODE	1
#define FDT_END_NODE	2
#define FDT_PROP	3
#define FDT_NOP		4
#define FDT_END		9

typedef struct {
    uint32_t *tab;
    int tab_len;
    int tab_size;
    int open_node_count;
    
    char *string_table;
    int string_table_len;
    int string_table_size;
} FDTState;

static FDTState *fdt_init(void)
{
    FDTState *s;
    s = mallocz(sizeof(*s));
    return s;
}

static void fdt_alloc_len(FDTState *s, int len)
{
    int new_size;
    if (unlikely(len > s->tab_size)) {
        new_size = max_int(len, s->tab_size * 3 / 2);
        s->tab = realloc(s->tab, new_size * sizeof(uint32_t));
        s->tab_size = new_size;
    }
}

static void fdt_put32(FDTState *s, int v)
{
    fdt_alloc_len(s, s->tab_len + 1);
    s->tab[s->tab_len++] = cpu_to_be32(v);
}

/* the data is zero padded */
static void fdt_put_data(FDTState *s, const uint8_t *data, int len)
{
    int len1;
    
    len1 = (len + 3) / 4;
    fdt_alloc_len(s, s->tab_len + len1);
    memcpy(s->tab + s->tab_len, data, len);
    memset((uint8_t *)(s->tab + s->tab_len) + len, 0, -len & 3);
    s->tab_len += len1;
}

static void fdt_begin_node(FDTState *s, const char *name)
{
    fdt_put32(s, FDT_BEGIN_NODE);
    fdt_put_data(s, (uint8_t *)name, strlen(name) + 1);
    s->open_node_count++;
}

static void fdt_begin_node_num(FDTState *s, const char *name, uint64_t n)
{
    char buf[256];
    int k = 0, h = 0; char hex[20];
    while (name[k] && k < 200) { buf[k] = name[k]; k++; }
    buf[k++] = '@';
    do { hex[h++] = "0123456789abcdef"[n & 15]; n >>= 4; } while (n);
    while (h) buf[k++] = hex[--h];
    buf[k] = 0;
    fdt_begin_node(s, buf);
}

static void fdt_end_node(FDTState *s)
{
    fdt_put32(s, FDT_END_NODE);
    s->open_node_count--;
}

static int fdt_get_string_offset(FDTState *s, const char *name)
{
    int pos, new_size, name_size, new_len;

    pos = 0;
    while (pos < s->string_table_len) {
        if (!strcmp(s->string_table + pos, name))
            return pos;
        pos += strlen(s->string_table + pos) + 1;
    }
    /* add a new string */
    name_size = strlen(name) + 1;
    new_len = s->string_table_len + name_size;
    if (new_len > s->string_table_size) {
        new_size = max_int(new_len, s->string_table_size * 3 / 2);
        s->string_table = realloc(s->string_table, new_size);
        s->string_table_size = new_size;
    }
    pos = s->string_table_len;
    memcpy(s->string_table + pos, name, name_size);
    s->string_table_len = new_len;
    return pos;
}

static void fdt_prop(FDTState *s, const char *prop_name,
                     const void *data, int data_len)
{
    fdt_put32(s, FDT_PROP);
    fdt_put32(s, data_len);
    fdt_put32(s, fdt_get_string_offset(s, prop_name));
    fdt_put_data(s, data, data_len);
}

static void fdt_prop_tab_u32(FDTState *s, const char *prop_name,
                             uint32_t *tab, int tab_len)
{
    int i;
    fdt_put32(s, FDT_PROP);
    fdt_put32(s, tab_len * sizeof(uint32_t));
    fdt_put32(s, fdt_get_string_offset(s, prop_name));
    for(i = 0; i < tab_len; i++)
        fdt_put32(s, tab[i]);
}

static void fdt_prop_u32(FDTState *s, const char *prop_name, uint32_t val)
{
    fdt_prop_tab_u32(s, prop_name, &val, 1);
}

static void fdt_prop_tab_u64(FDTState *s, const char *prop_name,
                             uint64_t v0)
{
    uint32_t tab[2];
    tab[0] = v0 >> 32;
    tab[1] = v0;
    fdt_prop_tab_u32(s, prop_name, tab, 2);
}

static void fdt_prop_tab_u64_2(FDTState *s, const char *prop_name,
                               uint64_t v0, uint64_t v1)
{
    uint32_t tab[4];
    tab[0] = v0 >> 32;
    tab[1] = v0;
    tab[2] = v1 >> 32;
    tab[3] = v1;
    fdt_prop_tab_u32(s, prop_name, tab, 4);
}

static void fdt_prop_str(FDTState *s, const char *prop_name,
                         const char *str)
{
    fdt_prop(s, prop_name, str, strlen(str) + 1);
}

/* NULL terminated string list */
static void fdt_prop_tab_str(FDTState *s, const char *prop_name,
                             ...)
{
    va_list ap;
    int size, str_size;
    char *ptr, *tab;

    va_start(ap, prop_name);
    size = 0;
    for(;;) {
        ptr = va_arg(ap, char *);
        if (!ptr)
            break;
        str_size = strlen(ptr) + 1;
        size += str_size;
    }
    va_end(ap);
    
    tab = malloc(size);
    va_start(ap, prop_name);
    size = 0;
    for(;;) {
        ptr = va_arg(ap, char *);
        if (!ptr)
            break;
        str_size = strlen(ptr) + 1;
        memcpy(tab + size, ptr, str_size);
        size += str_size;
    }
    va_end(ap);
    
    fdt_prop(s, prop_name, tab, size);
    free(tab);
}

/* write the FDT to 'dst1'. return the FDT size in bytes */
int fdt_output(FDTState *s, uint8_t *dst)
{
    struct fdt_header *h;
    struct fdt_reserve_entry *re;
    int dt_struct_size;
    int dt_strings_size;
    int pos;

    assert(s->open_node_count == 0);
    
    fdt_put32(s, FDT_END);
    
    dt_struct_size = s->tab_len * sizeof(uint32_t);
    dt_strings_size = s->string_table_len;

    h = (struct fdt_header *)dst;
    h->magic = cpu_to_be32(FDT_MAGIC);
    h->version = cpu_to_be32(FDT_VERSION);
    h->last_comp_version = cpu_to_be32(16);
    h->boot_cpuid_phys = cpu_to_be32(0);
    h->size_dt_strings = cpu_to_be32(dt_strings_size);
    h->size_dt_struct = cpu_to_be32(dt_struct_size);

    pos = sizeof(struct fdt_header);

    h->off_dt_struct = cpu_to_be32(pos);
    memcpy(dst + pos, s->tab, dt_struct_size);
    pos += dt_struct_size;

    /* align to 8 */
    while ((pos & 7) != 0) {
        dst[pos++] = 0;
    }
    h->off_mem_rsvmap = cpu_to_be32(pos);
    re = (struct fdt_reserve_entry *)(dst + pos);
    re->address = 0; /* no reserved entry */
    re->size = 0;
    pos += sizeof(struct fdt_reserve_entry);

    h->off_dt_strings = cpu_to_be32(pos);
    memcpy(dst + pos, s->string_table, dt_strings_size);
    pos += dt_strings_size;

    /* align to 8, just in case */
    while ((pos & 7) != 0) {
        dst[pos++] = 0;
    }

    h->totalsize = cpu_to_be32(pos);
    return pos;
}

void fdt_end(FDTState *s)
{
    free(s->tab);
    free(s->string_table);
    free(s);
}

static int riscv_build_fdt(RISCVMachine *m, uint8_t *dst,
                           uint64_t kernel_start, uint64_t kernel_size,
                           const char *cmd_line,
                           uint64_t initrd_start, uint64_t initrd_size)
{
    FDTState *s;
    int size, max_xlen, i, cur_phandle, intc_phandle, plic_phandle;
    char isa_string[128], *q;
    uint32_t misa;
    uint32_t tab[4];
    
    s = fdt_init();

    cur_phandle = 1;
    
    fdt_begin_node(s, "");
    fdt_prop_u32(s, "#address-cells", 2);
    fdt_prop_u32(s, "#size-cells", 2);
    fdt_prop_str(s, "compatible", "ucbbar,riscvemu-bar_dev");
    fdt_prop_str(s, "model", "ucbbar,riscvemu-bare");

    /* CPU list */
    fdt_begin_node(s, "cpus");
    fdt_prop_u32(s, "#address-cells", 1);
    fdt_prop_u32(s, "#size-cells", 0);
    fdt_prop_u32(s, "timebase-frequency", RTC_FREQ);

    /* cpu */
    fdt_begin_node_num(s, "cpu", 0);
    fdt_prop_str(s, "device_type", "cpu");
    fdt_prop_u32(s, "reg", 0);
    fdt_prop_str(s, "status", "okay");
    fdt_prop_str(s, "compatible", "riscv");

    max_xlen = 64;
    misa = riscv_cpu_get_misa(m->cpu_state);
    q = isa_string;
    *q++ = 'r'; *q++ = 'v'; *q++ = '0' + max_xlen / 10; *q++ = '0' + max_xlen % 10;
    for(i = 0; i < 26; i++) {
        if (misa & (1 << i))
            *q++ = 'a' + i;
    }
    *q = '\0';
    fdt_prop_str(s, "riscv,isa", isa_string);
    fdt_prop_str(s, "riscv,isa-base", max_xlen <= 32 ? "rv32i" : "rv64i");
    fdt_prop_tab_str(s, "riscv,isa-extensions", "i", "m", "a", "f", "d", "c", "zicsr", "zifencei", NULL);
    
    fdt_prop_str(s, "mmu-type", max_xlen <= 32 ? "riscv,sv32" : "riscv,sv48");
    fdt_prop_u32(s, "clock-frequency", 2000000000);

    fdt_begin_node(s, "interrupt-controller");
    fdt_prop_u32(s, "#interrupt-cells", 1);
    fdt_prop(s, "interrupt-controller", NULL, 0);
    fdt_prop_str(s, "compatible", "riscv,cpu-intc");
    intc_phandle = cur_phandle++;
    fdt_prop_u32(s, "phandle", intc_phandle);
    fdt_end_node(s); /* interrupt-controller */
    
    fdt_end_node(s); /* cpu */
    
    fdt_end_node(s); /* cpus */

    fdt_begin_node_num(s, "memory", RAM_BASE_ADDR);
    fdt_prop_str(s, "device_type", "memory");
    tab[0] = (uint64_t)RAM_BASE_ADDR >> 32;
    tab[1] = RAM_BASE_ADDR;
    tab[2] = m->ram_size >> 32;
    tab[3] = m->ram_size;
    fdt_prop_tab_u32(s, "reg", tab, 4);
    
    fdt_end_node(s); /* memory */

    fdt_begin_node(s, "reserved-memory");
    fdt_prop_u32(s, "#address-cells", 2);
    fdt_prop_u32(s, "#size-cells", 2);
    fdt_prop(s, "ranges", NULL, 0);
    fdt_begin_node_num(s, "mmode_resv", RAM_BASE_ADDR);
    fdt_prop_tab_u64_2(s, "reg", RAM_BASE_ADDR, 0x10000);
    fdt_prop(s, "no-map", NULL, 0);
    fdt_end_node(s); /* mmode_resv */
    fdt_end_node(s); /* reserved-memory */

    fdt_begin_node(s, "htif");
    fdt_prop_str(s, "compatible", "ucb,htif0");
    fdt_end_node(s); /* htif */

    fdt_begin_node(s, "soc");
    fdt_prop_u32(s, "#address-cells", 2);
    fdt_prop_u32(s, "#size-cells", 2);
    fdt_prop_tab_str(s, "compatible",
                     "ucbbar,riscvemu-bar-soc", "simple-bus", NULL);
    fdt_prop(s, "ranges", NULL, 0);

    fdt_begin_node_num(s, "clint", CLINT_BASE_ADDR);
    fdt_prop_str(s, "compatible", "riscv,clint0");

    tab[0] = intc_phandle;
    tab[1] = 3; /* M IPI irq */
    tab[2] = intc_phandle;
    tab[3] = 7; /* M timer irq */
    fdt_prop_tab_u32(s, "interrupts-extended", tab, 4);

    fdt_prop_tab_u64_2(s, "reg", CLINT_BASE_ADDR, CLINT_SIZE);
    
    fdt_end_node(s); /* clint */

    fdt_begin_node_num(s, "plic", PLIC_BASE_ADDR);
    fdt_prop_u32(s, "#interrupt-cells", 1);
    fdt_prop(s, "interrupt-controller", NULL, 0);
    fdt_prop_str(s, "compatible", "riscv,plic0");
    fdt_prop_u32(s, "riscv,ndev", 31);
    fdt_prop_tab_u64_2(s, "reg", PLIC_BASE_ADDR, PLIC_SIZE);

    tab[0] = intc_phandle;
    tab[1] = 9; /* S ext irq */
    tab[2] = intc_phandle;
    tab[3] = 11; /* M ext irq */
    fdt_prop_tab_u32(s, "interrupts-extended", tab, 4);

    plic_phandle = cur_phandle++;
    fdt_prop_u32(s, "phandle", plic_phandle);

    fdt_end_node(s); /* plic */
    
    fdt_begin_node_num(s, "serial", UART_BASE_ADDR);
    fdt_prop_str(s, "compatible", "ns16550a");
    fdt_prop_tab_u64_2(s, "reg", UART_BASE_ADDR, 8);
    fdt_prop_u32(s, "clock-frequency", 3686400);
    fdt_prop_u32(s, "current-speed", 115200);
    tab[0] = plic_phandle;
    tab[1] = UART_IRQ;
    fdt_prop_tab_u32(s, "interrupts-extended", tab, 2);
    fdt_end_node(s); /* serial */

    for (i = 0; i < m->virtio_count; i++) {
        fdt_begin_node_num(s, "virtio", VIRTIO_BASE_ADDR + i * VIRTIO_SIZE);
        fdt_prop_str(s, "compatible", "virtio,mmio");
        fdt_prop_tab_u64_2(s, "reg", VIRTIO_BASE_ADDR + i * VIRTIO_SIZE, VIRTIO_SIZE);
        tab[0] = plic_phandle;
        tab[1] = VIRTIO_IRQ + i;
        fdt_prop_tab_u32(s, "interrupts-extended", tab, 2);
        fdt_end_node(s); /* virtio */
    }

    
    fdt_end_node(s); /* soc */

    fdt_begin_node(s, "chosen");
    fdt_prop_str(s, "bootargs", cmd_line ? cmd_line : "");
    fdt_prop(s, "rng-seed", m->seed, sizeof m->seed);
    if (kernel_size > 0) {
        fdt_prop_tab_u64(s, "riscv,kernel-start", kernel_start);
        fdt_prop_tab_u64(s, "riscv,kernel-end", kernel_start + kernel_size);
    }
    if (initrd_size > 0) {
        fdt_prop_tab_u64(s, "linux,initrd-start", initrd_start);
        fdt_prop_tab_u64(s, "linux,initrd-end", initrd_start + initrd_size);
    }
    
    fdt_end_node(s); /* chosen */
    
    fdt_end_node(s); /* / */

    size = fdt_output(s, dst);
    fdt_end(s);
    return size;
}

/* ---- public interface (see vm_machine.h) ---- */
static void riscv_flush_tlb_write_range(void *opaque, uint8_t *ram_addr, size_t ram_size)
{
    RISCVMachine *s = opaque;
    riscv_cpu_flush_tlb_write_range_ram(s->cpu_state, ram_addr, ram_size);
}

VM *vm_create(uint32_t ram_mb, const uint8_t *fw, uint32_t fw_len, vm_tx_fn tx, void *tx_opaque, const uint32_t seed[8])
{
    RISCVMachine *s = mallocz(sizeof *s);
    int i;
    if (!s) return 0;
    s->ram_size = (uint64_t)ram_mb << 20;
    s->mem_map = phys_mem_map_init();
    s->mem_map->opaque = s;
    s->mem_map->flush_tlb_write_range = riscv_flush_tlb_write_range;
    s->cpu_state = riscv_cpu_init(s->mem_map, 64);
    if (!s->cpu_state) return 0;
    s->tx = tx; s->tx_opaque = tx_opaque;
    for (i = 0; i < 8; i++) s->seed[i] = seed[i];
    cpu_register_device(s->mem_map, DEFAULT_HTIF_BASE_ADDR, 16, s, htif_read, htif_write, DEVIO_SIZE32);
    cpu_register_ram(s->mem_map, RAM_BASE_ADDR, s->ram_size, 0);
    cpu_register_ram(s->mem_map, 0x00000000, LOW_RAM_SIZE, 0);
    riscv_time_fn = (uint64_t (*)(void *))rtc_get_time; riscv_time_opaque = s;
    cpu_register_device(s->mem_map, CLINT_BASE_ADDR, CLINT_SIZE, s, clint_read, clint_write, DEVIO_SIZE32);
    cpu_register_device(s->mem_map, PLIC_BASE_ADDR, PLIC_SIZE, s, plic_read, plic_write, DEVIO_SIZE32);
    for (i = 1; i < 32; i++) irq_init(&s->plic_irq[i], plic_set_irq, s, i);
    cpu_register_device(s->mem_map, UART_BASE_ADDR, 8, s, uart_read, uart_write, DEVIO_SIZE8);
    memcpy(phys_mem_get_ram_ptr(s->mem_map, RAM_BASE_ADDR, TRUE), fw, fw_len);     /* firmware at the bottom of RAM */
    return s;
}
/* ---- virtio-net: frames the guest sends go to net_tx, frames for the guest come in through vm_net_rx ---- */
static void eth_write_packet(EthernetDevice *net, const uint8_t *buf, int len)
{
    RISCVMachine *s = net->opaque;
    if (s->net_tx) s->net_tx(s->net_opaque, buf, len);
}
void vm_net_attach(VM *s, const uint8_t mac[6], vm_net_tx_fn tx, void *opaque)
{
    if (s->virtio_count) return;
    s->net_tx = tx; s->net_opaque = opaque;
    memset(&s->vbus, 0, sizeof s->vbus);
    s->vbus.mem_map = s->mem_map;
    s->vbus.addr = VIRTIO_BASE_ADDR;
    s->vbus.irq = &s->plic_irq[VIRTIO_IRQ];
    memset(&s->eth, 0, sizeof s->eth);
    memcpy(s->eth.mac_addr, mac, 6);
    s->eth.write_packet = eth_write_packet;
    s->eth.opaque = s;
    virtio_net_init(&s->vbus, &s->eth);
    s->virtio_count = 1;
}
int vm_net_can_rx(VM *s) { return s->virtio_count && s->eth.device_can_write_packet && s->eth.device_can_write_packet(&s->eth); }
void vm_net_rx(VM *s, const uint8_t *frame, int len) { if (vm_net_can_rx(s)) s->eth.device_write_packet(&s->eth, frame, len); }
uint8_t *vm_ram(VM *s) { return phys_mem_get_ram_ptr(s->mem_map, RAM_BASE_ADDR, TRUE); }
uint32_t vm_ram_size(VM *s) { return (uint32_t)s->ram_size; }

/* the kernel (already copied to RAM + 2 MB), the initramfs and the command line are in place: describe the machine and start */
void vm_boot(VM *s, uint32_t kernel_size, uint32_t initrd_off, uint32_t initrd_size, const char *cmdline)
{
    uint8_t *low = phys_mem_get_ram_ptr(s->mem_map, 0, TRUE);
    uint32_t *q;
    uint64_t fdt_addr = 0x1000 + 8 * 8;
    riscv_build_fdt(s, low + fdt_addr, RAM_BASE_ADDR + 0x200000, kernel_size, cmdline,
                    RAM_BASE_ADDR + initrd_off, initrd_size);
    q = (uint32_t *)(low + 0x1000);
    q[0] = 0x297 + 0x80000000 - 0x1000;                 /* auipc t0, jump_addr */
    q[1] = 0x597;                                        /* auipc a1, dtb */
    q[2] = 0x58593 + ((fdt_addr - 4) << 20);             /* addi a1, a1, dtb */
    q[3] = 0xf1402573;                                   /* csrr a0, mhartid */
    q[4] = 0x00028067;                                   /* jalr zero, t0, jump_addr */
}

void vm_key(VM *s, uint8_t ch)
{
    int n = (s->rxq_w + 1) & 255;
    if (n != s->rxq_r) { s->rxq[s->rxq_w] = ch; s->rxq_w = n; }
}
int vm_powered_off(VM *s) { return s->powered_off; }
uint64_t vm_cycles(VM *s) { return riscv_cpu_get_cycles(s->cpu_state); }
uint64_t vm_time(VM *s) { return rtc_get_time(s); }

/* run up to max_cycles instructions; when the guest sleeps, jump the guest clock to its next timer event */
uint32_t vm_idle_hits(VM *s) { return s->idle_hits; }
void vm_run(VM *s, int max_cycles)
{
    RISCVCPUState *c = s->cpu_state;
    if (!(riscv_cpu_get_mip(c) & MIP_MTIP)) {
        int64_t d = (int64_t)(s->timecmp - rtc_get_time(s));
        if (d <= 0) riscv_cpu_set_mip(c, MIP_MTIP);
        else if (riscv_cpu_get_power_down(c) && d < 100000000) { s->idle_skip += (uint64_t)d; riscv_cpu_set_mip(c, MIP_MTIP); s->idle_hits++; }   /* sleeping: skip ahead to the timer (at most 10 guest seconds) */
    }
    uart_poll(s);
    if (riscv_cpu_get_power_down(c) && !(riscv_cpu_get_mip(c) & MIP_MTIP) && s->rxq_r == s->rxq_w && !s->u_rx_ready) { s->idle_hits++; return; }
    riscv_cpu_interp(c, max_cycles);
}
