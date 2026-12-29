/* ============================================================================
 * AirOS - C Kernel Entry Point & Rust FFI Bridge
 * ============================================================================
 * Hardware initialization sequence:
 *   1. COM1 Serial (for live host logging)
 *   2. VGA Text Mode (80x25 screen at 0xB8000)
 *   3. IDT & 8259 PIC (exceptions 0..31, IRQs 32..47)
 *   4. PIT Timer (100 Hz tick on IRQ0)
 *   5. PS/2 Keyboard (IRQ1 ring buffer)
 *   6. Physical Memory Manager (from BIOS E820 map)
 *   7. Kernel Heap (4 MiB region at 2 MiB physical for C + Rust!)
 *   8. Enable interrupts (`sti`) and hand off control to Rust!
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define KERNEL_HEAP_PHYS 0x00200000ULL          /* 2 MiB (safe above kernel) */
#define KERNEL_HEAP_SIZE (4ULL * 1024ULL * 1024ULL) /* 4 MiB heap */

static const BootInfo *saved_boot_info = NULL;

void kmain(BootInfo *boot_info) {
    saved_boot_info = boot_info;

    serial_init();
    vga_init();

    vga_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
    kprintf("========================================================================\n");
    kprintf("   AirOS v0.1  |  64-bit x86_64 Teaching OS (Assembly + C + Rust)\n");
    kprintf("========================================================================\n");

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ASM ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("Stage1(16) -> Stage2(16->32->64) -> Long Mode + Paging OK\n");

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ C  ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    if (boot_info && boot_info->magic == BOOT_INFO_MAGIC) {
        kprintf("BootInfo magic OK | %u E820 regions | %u kernel sectors\n",
                boot_info->e820_count, boot_info->kernel_sectors);
    } else {
        kprintf("WARNING: BootInfo magic mismatch!\n");
    }

    idt_init();
    pit_init(PIT_HZ);
    kbd_init();
    serial_enable_irq();
    pmm_init(boot_info);
    pmm_reserve_range(KERNEL_HEAP_PHYS, KERNEL_HEAP_PHYS + KERNEL_HEAP_SIZE);
    heap_init(KERNEL_HEAP_PHYS, KERNEL_HEAP_SIZE);

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ C  ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("IDT/PIC, PIT(%dHz), PS/2 KBD, PMM(%lu MiB free), Heap(4 MiB) OK\n",
            PIT_HZ, pmm_free_bytes() / (1024 * 1024));

    /* Enable hardware interrupts (timer + keyboard are now live!) */
    cpu_sti();

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[RUST] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("Handing control to rust_kernel_main()...\n\n");

    rust_kernel_main();

    /* Should never return */
    while (1) {
        cpu_cli();
        cpu_hlt();
    }
}

/* ============================================================================
 * FFI Functions Exported to Rust (`rust_kernel/src/ffi.rs`)
 * ========================================================================== */

void k_write(const uint8_t *ptr, size_t len) {
    for (size_t i = 0; i < len; i++) {
        char c = (char)ptr[i];
        vga_putc(c);
        serial_putc(c);
    }
}

void k_clear(void) {
    vga_clear();
}

void k_set_color(uint8_t fg, uint8_t bg) {
    vga_set_color(fg, bg);
}

/* Reads next key from PS/2 keyboard OR COM1 serial; returns -1 if none */
int32_t k_try_read_key(void) {
    int k = kbd_try_read_key();
    if (k >= 0) return (int32_t)k;
    int s = serial_try_read_char();
    if (s >= 0) return (int32_t)s;
    return -1;
}

/* Halts CPU until next interrupt (energy-friendly wait) */
void k_idle_hlt(void) {
    cpu_hlt();
}

uint64_t k_ticks(void) {
    return pit_ticks();
}

void k_sleep_ms(uint64_t ms) {
    pit_sleep_ms(ms);
}

void k_mem_stats(MemStats *out) {
    if (!out) return;
    out->phys_total   = pmm_total_bytes();
    out->phys_used    = pmm_used_bytes();
    out->phys_free    = pmm_free_bytes();
    out->frames_total = pmm_total_frames();
    out->frames_used  = pmm_used_frames();
    out->heap_total   = heap_total_bytes();
    out->heap_used    = heap_used_bytes();
    out->heap_free    = heap_free_bytes();
    out->heap_allocs  = heap_alloc_count();
    out->kernel_start = (uint64_t)(uintptr_t)_kernel_start;
    out->kernel_end   = (uint64_t)(uintptr_t)_kernel_end;
}

uint32_t k_e820_count(void) {
    if (!saved_boot_info || saved_boot_info->magic != BOOT_INFO_MAGIC) return 0;
    return saved_boot_info->e820_count;
}

bool k_e820_entry(uint32_t index, E820Entry *out) {
    if (!saved_boot_info || !out) return false;
    if (index >= saved_boot_info->e820_count) return false;
    const E820Entry *entries = (const E820Entry *)(uintptr_t)saved_boot_info->e820_addr;
    *out = entries[index];
    return true;
}

void *k_alloc(size_t size, size_t align) {
    return kmalloc(size, align);
}

void k_free(void *ptr) {
    kfree(ptr);
}

void k_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4]) {
    read_cpuid(leaf, subleaf, out);
}

void k_run_tasks_demo(void) {
    tasks_run_demo();
}

void k_trigger_div0(void) {
    volatile int zero = 0;
    volatile int x = 42 / zero;
    (void)x;
}

void k_reboot(void) {
    /* Pulse CPU reset line via 8042 PS/2 keyboard controller */
    while (inb(0x64) & 0x02) {}
    outb(0x64, 0xFE);
    /* Fallback: triple fault / halt */
    while (1) {
        cpu_cli();
        cpu_hlt();
    }
}

void k_halt(void) {
    /* Try QEMU / Bochs power-off ports, then fall back to CLI+HLT */
    outw(0x604,  0x2000); /* QEMU ACPI poweroff */
    outw(0xB004, 0x2000); /* Bochs / older QEMU */
    while (1) {
        cpu_cli();
        cpu_hlt();
    }
}
