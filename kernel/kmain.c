/* ============================================================================
 * AirOS v0.2 - C Kernel Entry Point & Rust FFI Bridge
 * ============================================================================
 * Hardware initialization sequence:
 *   1. Copy BootInfo & BIOS E820 map into kernel .bss (before unmapping page 0!)
 *   2. COM1 Serial & VGA Text Mode (80x25 at 0xB8000)
 *   3. 64-bit GDT + TSS (Ring 0 & Ring 3 segments + trap stack)
 *   4. IDT & 8259 PIC (exceptions 0..31, IRQs 32..47)
 *   5. PIT Timer (100 Hz), PS/2 Keyboard (IRQ1), COM1 RX (IRQ4)
 *   6. Physical Memory Manager (E820 bitmap) + 4 MiB IRQ-safe Heap
 *   7. 4 KiB Virtual Memory Manager (replaces Stage 2 paging, unmaps page 0!)
 *   8. x86_64 `syscall`/`sysret` MSRs, Preemptive Scheduler, ATA PIO Disk
 *   9. Enable interrupts (`sti`) and hand off control to Rust!
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define KERNEL_HEAP_PHYS 0x00200000ULL              /* 2 MiB (above kernel) */
#define KERNEL_HEAP_SIZE (4ULL * 1024ULL * 1024ULL) /* 4 MiB heap */
#define MAX_SAVED_E820   64

static BootInfo  saved_boot_info;
static E820Entry saved_e820[MAX_SAVED_E820];
static bool      has_disk = false;

static void copy_boot_info(const BootInfo *src) {
    memset(&saved_boot_info, 0, sizeof(saved_boot_info));
    memset(saved_e820, 0, sizeof(saved_e820));
    if (!src || src->magic != BOOT_INFO_MAGIC) return;

    saved_boot_info = *src;
    uint32_t count = src->e820_count;
    if (count > MAX_SAVED_E820) count = MAX_SAVED_E820;
    const E820Entry *entries = (const E820Entry *)(uintptr_t)src->e820_addr;
    for (uint32_t i = 0; i < count; i++) {
        saved_e820[i] = entries[i];
    }
    saved_boot_info.e820_count = count;
    saved_boot_info.e820_addr  = (uint64_t)(uintptr_t)saved_e820;
}

void kmain(BootInfo *boot_info) {
    /* Copy BootInfo & E820 map out of page 0 BEFORE vmm_init() unmaps 0x0! */
    copy_boot_info(boot_info);

    serial_init();
    vga_init();

    vga_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
    kprintf("========================================================================\n");
    kprintf("   AirOS v0.2  |  64-bit x86_64 Teaching OS (Assembly + C + Rust)\n");
    kprintf("========================================================================\n");

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ASM ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("Stage1(16) -> Stage2(16->32->64) -> Long Mode OK\n");

    gdt_init();
    idt_init();
    pit_init(PIT_HZ);
    kbd_init();
    serial_enable_irq();

    pmm_init(&saved_boot_info);
    pmm_reserve_range(KERNEL_HEAP_PHYS, KERNEL_HEAP_PHYS + KERNEL_HEAP_SIZE);
    heap_init(KERNEL_HEAP_PHYS, KERNEL_HEAP_SIZE);

    vmm_init();
    syscall_init();
    sched_init();
    has_disk = ata_init();

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ C  ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("GDT+TSS, IDT/PIC, PIT(%dHz), KBD, COM1(IRQ4), %u E820 regions\n",
            PIT_HZ, saved_boot_info.e820_count);

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ C  ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("PMM(%lu MiB free), VMM(4K paging, NULL guard), Heap(4 MiB), Syscalls\n",
            pmm_free_bytes() / (1024 * 1024));

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[ C  ] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("Preemptive Scheduler (50ms quantum), ATA Disk: %s\n",
            has_disk ? "OK" : "not found");

    /* Enable hardware interrupts (timer preemption, keyboard, serial RX live!) */
    cpu_sti();

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("[RUST] ");
    vga_set_color(VGA_LIGHT_GRAY, VGA_BLACK);
    kprintf("Handing control to rust_kernel_main()...\n\n");

    rust_kernel_main();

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

int32_t k_try_read_key(void) {
    int k = kbd_try_read_key();
    if (k >= 0) return (int32_t)k;
    int s = serial_try_read_char();
    if (s >= 0) return (int32_t)s;
    return -1;
}

void k_idle_hlt(void) {
    cpu_hlt();
}

uint64_t k_ticks(void) {
    return pit_ticks();
}

void k_sleep_ms(uint64_t ms) {
    sched_sleep_ms(ms);
}

void k_mem_stats(MemStats *out) {
    if (!out) return;
    out->phys_total      = pmm_total_bytes();
    out->phys_used       = pmm_used_bytes();
    out->phys_free       = pmm_free_bytes();
    out->frames_total    = pmm_total_frames();
    out->frames_used     = pmm_used_frames();
    out->heap_total      = heap_total_bytes();
    out->heap_used       = heap_used_bytes();
    out->heap_free       = heap_free_bytes();
    out->heap_allocs     = heap_alloc_count();
    out->kernel_start    = (uint64_t)(uintptr_t)_kernel_start;
    out->kernel_end      = (uint64_t)(uintptr_t)_kernel_end;
    out->cr3             = vmm_cr3();
    out->vmm_table_pages = vmm_table_pages();
}

uint32_t k_e820_count(void) {
    if (saved_boot_info.magic != BOOT_INFO_MAGIC) return 0;
    return saved_boot_info.e820_count;
}

bool k_e820_entry(uint32_t index, E820Entry *out) {
    if (!out || index >= saved_boot_info.e820_count) return false;
    *out = saved_e820[index];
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

int32_t k_sched_spawn_counter(const uint8_t *name, size_t len) {
    char buf[20];
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    for (size_t i = 0; i < len; i++) buf[i] = (char)name[i];
    buf[len] = '\0';
    return (int32_t)sched_spawn_counter(buf);
}

void k_sched_ps(void) {
    sched_print_ps();
}

bool k_sched_kill(uint32_t pid) {
    return sched_kill(pid);
}

void k_vmm_demo(void) {
    vmm_run_demo();
}

void k_usermode_demo(void) {
    usermode_run_demo();
}

void k_usermode_fault(void) {
    usermode_run_fault_demo();
}

void k_rtc_read(RtcTime *out) {
    rtc_read(out);
}

void k_pci_list(void) {
    pci_list_devices();
}

void k_disk_list(void) {
    diskfs_list();
}

bool k_disk_write(const uint8_t *name, size_t nlen, const uint8_t *data, size_t dlen) {
    char nbuf[24];
    if (nlen >= sizeof(nbuf)) nlen = sizeof(nbuf) - 1;
    for (size_t i = 0; i < nlen; i++) nbuf[i] = (char)name[i];
    nbuf[nlen] = '\0';
    return diskfs_write(nbuf, (const char *)data, dlen);
}

bool k_disk_cat(const uint8_t *name, size_t nlen) {
    char nbuf[24];
    if (nlen >= sizeof(nbuf)) nlen = sizeof(nbuf) - 1;
    for (size_t i = 0; i < nlen; i++) nbuf[i] = (char)name[i];
    nbuf[nlen] = '\0';
    return diskfs_cat(nbuf);
}

bool k_disk_rm(const uint8_t *name, size_t nlen) {
    char nbuf[24];
    if (nlen >= sizeof(nbuf)) nlen = sizeof(nbuf) - 1;
    for (size_t i = 0; i < nlen; i++) nbuf[i] = (char)name[i];
    nbuf[nlen] = '\0';
    return diskfs_remove(nbuf);
}

void k_trigger_null_pf(void) {
    volatile uint64_t *p = (volatile uint64_t *)0;
    volatile uint64_t x = *p;
    (void)x;
}

void k_trigger_div0(void) {
    volatile int zero = 0;
    volatile int x = 42 / zero;
    (void)x;
}

void k_reboot(void) {
    while (inb(0x64) & 0x02) {}
    outb(0x64, 0xFE);
    while (1) { cpu_cli(); cpu_hlt(); }
}

void k_halt(void) {
    outw(0x604,  0x2000); /* QEMU ACPI poweroff */
    outw(0xB004, 0x2000); /* Bochs / older QEMU */
    while (1) { cpu_cli(); cpu_hlt(); }
}
