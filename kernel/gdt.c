/* ============================================================================
 * AirOS - 64-bit GDT & Task State Segment (TSS)
 * ============================================================================
 * Selector layout intentionally matches x86_64 SYSRET requirements:
 *   0x00 : Null descriptor
 *   0x08 : Kernel Code (Ring 0, L=1)    [STAR[47:32] = 0x08 -> CS=0x08, SS=0x10]
 *   0x10 : Kernel Data (Ring 0)
 *   0x18 : User Data   (Ring 3, DPL=3)  [STAR[63:48] = 0x10 -> SS=0x1B, CS=0x23]
 *   0x20 : User Code   (Ring 3, L=1)
 *   0x28 : 64-bit TSS  (16 bytes, occupies slots 0x28..0x37)
 * ========================================================================== */

#include "include/kernel.h"

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} GdtPtr;

typedef struct __attribute__((packed)) {
    uint32_t reserved0;
    uint64_t rsp0;       /* Kernel stack loaded on Ring 3 -> Ring 0 interrupt! */
    uint64_t rsp1;
    uint64_t rsp2;
    uint64_t reserved1;
    uint64_t ist[7];
    uint64_t reserved2;
    uint16_t reserved3;
    uint16_t iopb_offset;
} Tss64;

/* 7 x 8-byte slots (5 segment descriptors + 1 16-byte TSS descriptor) */
static uint64_t gdt[7];
static Tss64    tss;

/* Dedicated 16 KiB Ring 0 stack used when interrupts/syscalls trap from Ring 3 */
static uint8_t  ring0_trap_stack[16384] __attribute__((aligned(16)));

extern void gdt_flush(const GdtPtr *ptr, uint16_t tss_sel);

static void write_tss_descriptor(int slot, uint64_t base, uint32_t limit) {
    uint64_t lo = 0;
    lo |= (uint64_t)(limit & 0xFFFF);
    lo |= (base & 0xFFFFFFULL) << 16;
    lo |= (0x89ULL) << 40;              /* Present | Available 64-bit TSS */
    lo |= (uint64_t)((limit >> 16) & 0xF) << 48;
    lo |= ((base >> 24) & 0xFFULL) << 56;

    uint64_t hi = (base >> 32) & 0xFFFFFFFFULL;

    gdt[slot]     = lo;
    gdt[slot + 1] = hi;
}

void gdt_init(void) {
    memset(&tss, 0, sizeof(tss));
    tss.rsp0 = (uint64_t)(uintptr_t)(ring0_trap_stack + sizeof(ring0_trap_stack));
    tss.iopb_offset = sizeof(Tss64);

    gdt[0] = 0x0000000000000000ULL; /* 0x00: Null */
    gdt[1] = 0x00AF9A000000FFFFULL; /* 0x08: Kernel Code (Ring 0, 64-bit) */
    gdt[2] = 0x00CF92000000FFFFULL; /* 0x10: Kernel Data (Ring 0) */
    gdt[3] = 0x00CFF2000000FFFFULL; /* 0x18: User Data   (Ring 3, DPL=3) */
    gdt[4] = 0x00AFFA000000FFFFULL; /* 0x20: User Code   (Ring 3, 64-bit, DPL=3) */
    write_tss_descriptor(5, (uint64_t)(uintptr_t)&tss, sizeof(Tss64) - 1);

    GdtPtr ptr = {
        .limit = (uint16_t)(sizeof(gdt) - 1),
        .base  = (uint64_t)(uintptr_t)gdt,
    };
    gdt_flush(&ptr, 0x28);
}

void tss_set_rsp0(uint64_t rsp0) {
    tss.rsp0 = rsp0;
}

uint64_t tss_default_rsp0(void) {
    return (uint64_t)(uintptr_t)(ring0_trap_stack + sizeof(ring0_trap_stack));
}
