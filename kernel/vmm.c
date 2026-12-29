/* ============================================================================
 * AirOS - 4 KiB Virtual Memory Manager (4-Level Paging: PML4->PDPT->PD->PT)
 * ============================================================================
 * Upgrades Stage 2's coarse 2 MiB RWX pages into fine-grained 4 KiB pages:
 *   - Page 0 (0x0000_0000..0x0000_0FFF) is UNMAPPED (null-pointer guard!)
 *   - 0x0000_1000..0x07FF_FFFF is identity-mapped supervisor-only (U/S = 0)
 *   - User space lives cleanly under PDPT[1] (0x4000_0000+, U/S = 1), so
 *     Ring 3 code CANNOT read or write kernel memory!
 *   - High dynamic virtual mappings (e.g. 0x0000_0001_0000_0000 = 4 GiB) can
 *     be mapped to any physical 4 KiB frame via vmm_map_page().
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define ADDR_MASK 0x000FFFFFFFFFF000ULL

static uint64_t *kernel_pml4 = NULL;
static uint64_t  kernel_pml4_phys = 0;
static uint64_t  pt_pages_used = 0;

static uint64_t *alloc_table(uint64_t *out_phys) {
    uint64_t phys = pmm_alloc_frame();
    if (phys == 0) {
        vga_set_color(VGA_WHITE, VGA_RED);
        kprintf("\nFATAL: VMM out of physical frames!\n");
        while (1) { cpu_cli(); cpu_hlt(); }
    }
    memset((void *)(uintptr_t)phys, 0, PAGE_SIZE);
    pt_pages_used++;
    if (out_phys) *out_phys = phys;
    return (uint64_t *)(uintptr_t)phys;
}

static uint64_t *get_or_alloc_child(uint64_t *table, size_t index, uint64_t dir_flags) {
    uint64_t entry = table[index];
    if (entry & VMM_PRESENT) {
        /* Propagate USER flag upward if caller requests a user-accessible child */
        if (dir_flags & VMM_USER) {
            table[index] |= VMM_USER;
        }
        return (uint64_t *)(uintptr_t)(entry & ADDR_MASK);
    }
    uint64_t child_phys = 0;
    uint64_t *child = alloc_table(&child_phys);
    table[index] = child_phys | VMM_PRESENT | VMM_WRITABLE | (dir_flags & VMM_USER);
    return child;
}

void vmm_map_page(uint64_t virt, uint64_t phys, uint64_t flags) {
    uint64_t irq = irq_save();
    virt &= ~0xFFFULL;
    phys &= ~0xFFFULL;

    size_t i_pml4 = (size_t)((virt >> 39) & 0x1FF);
    size_t i_pdpt = (size_t)((virt >> 30) & 0x1FF);
    size_t i_pd   = (size_t)((virt >> 21) & 0x1FF);
    size_t i_pt   = (size_t)((virt >> 12) & 0x1FF);

    uint64_t dir_flags = (flags & VMM_USER) ? VMM_USER : 0;
    uint64_t *pdpt = get_or_alloc_child(kernel_pml4, i_pml4, dir_flags);
    uint64_t *pd   = get_or_alloc_child(pdpt, i_pdpt, dir_flags);
    uint64_t *pt   = get_or_alloc_child(pd, i_pd, dir_flags);

    pt[i_pt] = phys | (flags & 0xFFFULL) | VMM_PRESENT;
    invlpg(virt);
    irq_restore(irq);
}

void vmm_unmap_page(uint64_t virt) {
    uint64_t irq = irq_save();
    virt &= ~0xFFFULL;

    size_t i_pml4 = (size_t)((virt >> 39) & 0x1FF);
    size_t i_pdpt = (size_t)((virt >> 30) & 0x1FF);
    size_t i_pd   = (size_t)((virt >> 21) & 0x1FF);
    size_t i_pt   = (size_t)((virt >> 12) & 0x1FF);

    if (!(kernel_pml4[i_pml4] & VMM_PRESENT)) { irq_restore(irq); return; }
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(kernel_pml4[i_pml4] & ADDR_MASK);
    if (!(pdpt[i_pdpt] & VMM_PRESENT)) { irq_restore(irq); return; }
    uint64_t *pd = (uint64_t *)(uintptr_t)(pdpt[i_pdpt] & ADDR_MASK);
    if (!(pd[i_pd] & VMM_PRESENT)) { irq_restore(irq); return; }
    uint64_t *pt = (uint64_t *)(uintptr_t)(pd[i_pd] & ADDR_MASK);

    pt[i_pt] = 0;
    invlpg(virt);
    irq_restore(irq);
}

uint64_t vmm_virt_to_phys(uint64_t virt) {
    size_t i_pml4 = (size_t)((virt >> 39) & 0x1FF);
    size_t i_pdpt = (size_t)((virt >> 30) & 0x1FF);
    size_t i_pd   = (size_t)((virt >> 21) & 0x1FF);
    size_t i_pt   = (size_t)((virt >> 12) & 0x1FF);

    if (!(kernel_pml4[i_pml4] & VMM_PRESENT)) return 0;
    uint64_t *pdpt = (uint64_t *)(uintptr_t)(kernel_pml4[i_pml4] & ADDR_MASK);
    if (!(pdpt[i_pdpt] & VMM_PRESENT)) return 0;
    uint64_t *pd = (uint64_t *)(uintptr_t)(pdpt[i_pdpt] & ADDR_MASK);
    if (!(pd[i_pd] & VMM_PRESENT)) return 0;
    uint64_t *pt = (uint64_t *)(uintptr_t)(pd[i_pd] & ADDR_MASK);
    if (!(pt[i_pt] & VMM_PRESENT)) return 0;

    return (pt[i_pt] & ADDR_MASK) | (virt & 0xFFFULL);
}

void vmm_init(void) {
    pt_pages_used = 0;
    kernel_pml4 = alloc_table(&kernel_pml4_phys);

    /* Identity-map 0x0000_1000..0x07FF_FFFF (128 MiB minus page 0!) in 4 KiB pages.
     * Page 0 stays UNMAPPED so NULL dereferences trigger a real hardware #PF! */
    for (uint64_t addr = PAGE_SIZE; addr < (128ULL * 1024ULL * 1024ULL); addr += PAGE_SIZE) {
        vmm_map_page(addr, addr, VMM_PRESENT | VMM_WRITABLE);
    }

    /* Switch CPU to our new 4 KiB page tables! */
    write_cr3(kernel_pml4_phys);
}

uint64_t vmm_cr3(void) {
    return kernel_pml4_phys;
}

uint64_t vmm_table_pages(void) {
    return pt_pages_used;
}

/* Demonstrates mapping a brand new virtual address (4 GiB!) to a real 4 KiB
 * physical frame, writing through the virtual address, verifying translation,
 * and unmapping it cleanly. */
void vmm_run_demo(void) {
    const uint64_t demo_virt = 0x0000000100000000ULL; /* 4 GiB virtual address! */
    uint64_t phys = pmm_alloc_frame();
    if (!phys) {
        kprintf("VMM demo failed: out of physical frames.\n");
        return;
    }

    uint8_t saved = vga_get_attr();
    vga_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("VMM 4-Level Paging (CR3 = %p, %lu table pages allocated)\n",
            (void *)kernel_pml4_phys, pt_pages_used);
    kprintf("  NULL guard   : vmm_virt_to_phys(0x0)        = %p (unmapped -> #PF!)\n",
            (void *)vmm_virt_to_phys(0));
    kprintf("  Kernel code  : vmm_virt_to_phys(0x100000)   = %p (supervisor)\n",
            (void *)vmm_virt_to_phys(0x100000));

    vmm_map_page(demo_virt, phys, VMM_PRESENT | VMM_WRITABLE);
    volatile uint64_t *vp = (volatile uint64_t *)(uintptr_t)demo_virt;
    *vp = 0xA1B2C3D4DEADBEEFULL;
    uint64_t back_via_phys = *(volatile uint64_t *)(uintptr_t)phys;

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("  Dynamic map  : virt %p -> phys %p\n",
            (void *)demo_virt, (void *)vmm_virt_to_phys(demo_virt));
    kprintf("  Verify write : *virt = 0x%lx  |  *phys = 0x%lx (%s)\n",
            *vp, back_via_phys, (*vp == back_via_phys) ? "MATCH!" : "MISMATCH");

    vmm_unmap_page(demo_virt);
    pmm_free_frame(phys);
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("  Cleaned up   : vmm_unmap_page(4 GiB) -> phys = %p\n",
            (void *)vmm_virt_to_phys(demo_virt));
    vga_set_attr(saved);
}
