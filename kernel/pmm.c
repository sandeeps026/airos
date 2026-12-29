/* ============================================================================
 * AirOS - Physical Memory Manager (PMM)
 * ============================================================================
 * Tracks every 4 KiB physical page frame inside our identity-mapped 128 MiB
 * window using a simple bitmap (1 bit = 1 frame; 1 = used, 0 = free).
 *   1. Starts with ALL frames marked used (safe default).
 *   2. Parses BIOS E820 map and frees frames inside type==1 (Usable RAM).
 *   3. Re-reserves low memory (< 2 MiB: IVT, BDA, page tables, bootloader,
 *      VGA buffer, and the kernel image itself).
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

/* Manage up to 128 MiB (matches Stage 2's identity-mapped page tables) */
#define PMM_MAX_BYTES   (128ULL * 1024ULL * 1024ULL)
#define PMM_MAX_FRAMES  (PMM_MAX_BYTES / PAGE_SIZE)       /* 32768 frames */
#define PMM_BITMAP_SIZE (PMM_MAX_FRAMES / 8)              /* 4096 bytes   */

static uint8_t  bitmap[PMM_BITMAP_SIZE];
static uint64_t total_frames = 0;
static uint64_t used_frames  = 0;

static inline void bit_set(uint64_t frame) {
    bitmap[frame / 8] |= (uint8_t)(1u << (frame % 8));
}

static inline void bit_clear(uint64_t frame) {
    bitmap[frame / 8] &= (uint8_t)~(1u << (frame % 8));
}

static inline bool bit_test(uint64_t frame) {
    return (bitmap[frame / 8] & (1u << (frame % 8))) != 0;
}

static void mark_range_free(uint64_t start, uint64_t end) {
    if (start >= PMM_MAX_BYTES) return;
    if (end > PMM_MAX_BYTES) end = PMM_MAX_BYTES;
    uint64_t first = (start + PAGE_SIZE - 1) / PAGE_SIZE;
    uint64_t last  = end / PAGE_SIZE;
    for (uint64_t f = first; f < last; f++) {
        if (bit_test(f)) {
            bit_clear(f);
            used_frames--;
        }
    }
}

static void mark_range_used(uint64_t start, uint64_t end) {
    if (start >= PMM_MAX_BYTES) return;
    if (end > PMM_MAX_BYTES) end = PMM_MAX_BYTES;
    uint64_t first = start / PAGE_SIZE;
    uint64_t last  = (end + PAGE_SIZE - 1) / PAGE_SIZE;
    for (uint64_t f = first; f < last; f++) {
        if (!bit_test(f)) {
            bit_set(f);
            used_frames++;
        }
    }
}

void pmm_init(const BootInfo *info) {
    memset(bitmap, 0xFF, sizeof(bitmap));
    total_frames = PMM_MAX_FRAMES;
    used_frames  = PMM_MAX_FRAMES;

    if (info && info->magic == BOOT_INFO_MAGIC && info->e820_count > 0) {
        const E820Entry *entries = (const E820Entry *)(uintptr_t)info->e820_addr;
        for (uint32_t i = 0; i < info->e820_count; i++) {
            if (entries[i].type == 1) { /* Usable RAM */
                mark_range_free(entries[i].base, entries[i].base + entries[i].length);
            }
        }
    } else {
        /* Fallback if BIOS didn't give E820: assume 16 MiB usable */
        mark_range_free(0x200000ULL, 16ULL * 1024ULL * 1024ULL);
    }

    /* Always reserve 0x00000000..0x00200000 (BIOS, page tables, VGA, bootloader, kernel < 2 MiB) */
    mark_range_used(0, 0x200000ULL);
    /* Also reserve kernel range if it ever grows past 2 MiB */
    mark_range_used((uint64_t)(uintptr_t)_kernel_start, (uint64_t)(uintptr_t)_kernel_end);
}

void pmm_reserve_range(uint64_t start, uint64_t end) {
    mark_range_used(start, end);
}

uint64_t pmm_alloc_frame(void) {
    uint64_t flags = irq_save();
    for (uint64_t i = 0; i < PMM_BITMAP_SIZE; i++) {
        if (bitmap[i] == 0xFF) continue;
        for (int b = 0; b < 8; b++) {
            uint64_t frame = i * 8 + (uint64_t)b;
            if (!bit_test(frame)) {
                bit_set(frame);
                used_frames++;
                irq_restore(flags);
                return frame * PAGE_SIZE;
            }
        }
    }
    irq_restore(flags);
    return 0; /* Out of physical memory */
}

void pmm_free_frame(uint64_t phys_addr) {
    if (phys_addr == 0 || (phys_addr % PAGE_SIZE) != 0) return;
    uint64_t flags = irq_save();
    uint64_t frame = phys_addr / PAGE_SIZE;
    if (frame >= total_frames) {
        irq_restore(flags);
        return;
    }
    if (bit_test(frame)) {
        bit_clear(frame);
        used_frames--;
    }
    irq_restore(flags);
}

uint64_t pmm_total_bytes(void)  { return total_frames * PAGE_SIZE; }
uint64_t pmm_used_bytes(void)   { return used_frames * PAGE_SIZE; }
uint64_t pmm_free_bytes(void)   { return (total_frames - used_frames) * PAGE_SIZE; }
uint64_t pmm_total_frames(void) { return total_frames; }
uint64_t pmm_used_frames(void)  { return used_frames; }
