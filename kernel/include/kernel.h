#ifndef AIROS_KERNEL_H
#define AIROS_KERNEL_H

#include "types.h"
#include "bootinfo.h"

/* Linker symbols */
extern uint8_t _kernel_start[];
extern uint8_t _kernel_end[];

/* VGA color palette (4-bit foreground / background) */
enum VgaColor {
    VGA_BLACK         = 0,
    VGA_BLUE          = 1,
    VGA_GREEN         = 2,
    VGA_CYAN          = 3,
    VGA_RED           = 4,
    VGA_MAGENTA       = 5,
    VGA_BROWN         = 6,
    VGA_LIGHT_GRAY    = 7,
    VGA_DARK_GRAY     = 8,
    VGA_LIGHT_BLUE    = 9,
    VGA_LIGHT_GREEN   = 10,
    VGA_LIGHT_CYAN    = 11,
    VGA_LIGHT_RED     = 12,
    VGA_PINK          = 13,
    VGA_YELLOW        = 14,
    VGA_WHITE         = 15,
};

/* Exact register layout pushed by kernel/arch/interrupts.asm */
typedef struct __attribute__((packed)) {
    uint64_t r15, r14, r13, r12, r11, r10, r9, r8;
    uint64_t rbp, rdi, rsi, rdx, rcx, rbx, rax;
    uint64_t vector;
    uint64_t error_code;
    uint64_t rip, cs, rflags, rsp, ss;
} InterruptFrame;

typedef struct __attribute__((packed)) {
    uint16_t limit;
    uint64_t base;
} IdtPtr;

/* Assembly helpers (kernel/arch/interrupts.asm & context.asm) */
void     load_idt(const IdtPtr *ptr);
void     cpu_cli(void);
void     cpu_sti(void);
void     cpu_hlt(void);
uint64_t read_cr2(void);
void     read_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4]);
void     context_switch(uint64_t *old_rsp, uint64_t new_rsp);

/* GDT & TSS (kernel/gdt.c) */
void     gdt_init(void);
void     tss_set_rsp0(uint64_t rsp0);
uint64_t tss_default_rsp0(void);

/* Serial (COM1 @ 0x3F8) */
void serial_init(void);
void serial_enable_irq(void);
void serial_handle_irq(void);
void serial_putc(char c);
void serial_write(const char *s, size_t len);
void serial_puts(const char *s);
int  serial_try_read_char(void);

/* VGA Text Mode (0xB8000, 80x25) */
void    vga_init(void);
void    vga_clear(void);
void    vga_set_color(uint8_t fg, uint8_t bg);
uint8_t vga_get_attr(void);
void    vga_set_attr(uint8_t attr);
void    vga_putc(char c);
void    vga_write(const char *s, size_t len);
void    vga_puts(const char *s);

/* Formatted kernel output (writes to BOTH VGA and Serial!) */
void kprintf(const char *fmt, ...);

/* IDT & 8259 PIC */
void idt_init(void);
void pic_remap(void);
void pic_send_eoi(uint8_t irq);
void pic_unmask_irq(uint8_t irq);
void interrupt_dispatch(InterruptFrame *frame);

/* PIT Timer (IRQ0 @ 100 Hz) */
#define PIT_HZ 100
void     pit_init(uint32_t freq_hz);
void     pit_handle_irq(void);
uint64_t pit_ticks(void);
void     pit_sleep_ms(uint64_t ms);

/* PS/2 Keyboard (IRQ1) */
#define KEY_UP    0x80
#define KEY_DOWN  0x81
#define KEY_LEFT  0x82
#define KEY_RIGHT 0x83
void kbd_init(void);
void kbd_handle_irq(void);
int  kbd_try_read_key(void);

/* Physical Memory Manager (4 KiB frames via bitmap) */
#define PAGE_SIZE 4096ULL
void     pmm_init(const BootInfo *info);
void     pmm_reserve_range(uint64_t start, uint64_t end);
uint64_t pmm_alloc_frame(void);
void     pmm_free_frame(uint64_t phys_addr);
uint64_t pmm_total_bytes(void);
uint64_t pmm_used_bytes(void);
uint64_t pmm_free_bytes(void);
uint64_t pmm_total_frames(void);
uint64_t pmm_used_frames(void);

/* Virtual Memory Manager (4-level 4 KiB paging) */
#define VMM_PRESENT  (1ULL << 0)
#define VMM_WRITABLE (1ULL << 1)
#define VMM_USER     (1ULL << 2)
void     vmm_init(void);
void     vmm_map_page(uint64_t virt, uint64_t phys, uint64_t flags);
void     vmm_unmap_page(uint64_t virt);
uint64_t vmm_virt_to_phys(uint64_t virt);
uint64_t vmm_cr3(void);
uint64_t vmm_table_pages(void);
void     vmm_run_demo(void);

/* Kernel Heap (IRQ-safe first-fit free-list allocator backing C & Rust!) */
void   heap_init(uint64_t start_addr, size_t size_bytes);
void  *kmalloc(size_t size, size_t align);
void   kfree(void *ptr);
size_t heap_total_bytes(void);
size_t heap_used_bytes(void);
size_t heap_free_bytes(void);
size_t heap_alloc_count(void);

/* Preemptive Round-Robin Scheduler (kernel/sched.c) */
typedef enum {
    TASK_UNUSED = 0,
    TASK_READY,
    TASK_RUNNING,
    TASK_SLEEPING,
    TASK_DEAD,
} TaskState;

typedef struct {
    uint32_t  pid;
    TaskState state;
    char      name[20];
    uint64_t  rsp;
    uint8_t  *stack_base;
    void    (*entry)(void *);
    void     *arg;
    uint64_t  ticks_total;
    uint64_t  wake_tick;
    uint64_t  switches;
    uint64_t  counter;
} TaskControlBlock;

void     sched_init(void);
void     sched_preempt_disable(void);
void     sched_preempt_enable(void);
uint32_t sched_current_pid(void);
int      sched_spawn(const char *name, void (*entry)(void *), void *arg);
int      sched_spawn_counter(const char *name);
void     sched_yield(void);
void     sched_sleep_ms(uint64_t ms);
void     sched_exit(void);
bool     sched_kill(uint32_t pid);
void     sched_on_tick(void);
void     sched_print_ps(void);
void     tasks_run_demo(void);

/* Syscalls & Ring 3 User Mode (kernel/syscall.c) */
void     syscall_init(void);
uint64_t syscall_dispatch(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3);
void     usermode_run_demo(void);
void     usermode_run_fault_demo(void);

/* CMOS Real-Time Clock (kernel/rtc.c) */
typedef struct __attribute__((packed)) {
    uint16_t year;
    uint8_t  month;
    uint8_t  day;
    uint8_t  hour;
    uint8_t  minute;
    uint8_t  second;
} RtcTime;
void rtc_read(RtcTime *out);

/* PCI Configuration Space Scanner (kernel/pci.c) */
void pci_list_devices(void);

/* ATA PIO Disk Driver + Persistent DiskFS (kernel/ata.c) */
bool ata_init(void);
bool ata_read_sector(uint32_t lba, uint8_t *buf);
bool ata_write_sector(uint32_t lba, const uint8_t *buf);
void diskfs_list(void);
bool diskfs_write(const char *name, const char *data, size_t len);
bool diskfs_cat(const char *name);
bool diskfs_remove(const char *name);

/* Rust kernel entry point (rust_kernel/src/lib.rs) */
void rust_kernel_main(void);

/* C -> Rust FFI structs */
typedef struct __attribute__((packed)) {
    uint64_t phys_total;
    uint64_t phys_used;
    uint64_t phys_free;
    uint64_t frames_total;
    uint64_t frames_used;
    uint64_t heap_total;
    uint64_t heap_used;
    uint64_t heap_free;
    uint64_t heap_allocs;
    uint64_t kernel_start;
    uint64_t kernel_end;
    uint64_t cr3;
    uint64_t vmm_table_pages;
} MemStats;

#endif
