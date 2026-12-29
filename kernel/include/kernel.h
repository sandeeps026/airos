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

/* Kernel Heap (first-fit free-list allocator backing C & Rust!) */
void   heap_init(uint64_t start_addr, size_t size_bytes);
void  *kmalloc(size_t size, size_t align);
void   kfree(void *ptr);
size_t heap_total_bytes(void);
size_t heap_used_bytes(void);
size_t heap_free_bytes(void);
size_t heap_alloc_count(void);

/* Cooperative multitasking demo (kernel/tasks.c) */
void tasks_run_demo(void);

/* Rust kernel entry point (rust_kernel/src/lib.rs) */
void rust_kernel_main(void);

/* C -> Rust FFI structs & functions */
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
} MemStats;

#endif
