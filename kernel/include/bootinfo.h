#ifndef AIROS_BOOTINFO_H
#define AIROS_BOOTINFO_H

#include "types.h"

#define BOOT_INFO_MAGIC 0x4149524Fu /* "AIRO" */

/* BIOS E820 memory map entry (24 bytes, matches stage2.asm) */
typedef struct __attribute__((packed)) {
    uint64_t base;
    uint64_t length;
    uint32_t type;     /* 1 = Usable RAM, 2 = Reserved, 3 = ACPI reclaimable, ... */
    uint32_t acpi_ext;
} E820Entry;

/* Handoff struct placed at 0x0500 by stage2.asm */
typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t e820_count;
    uint64_t e820_addr;
    uint32_t kernel_sectors;
    uint32_t boot_drive;
} BootInfo;

#endif
