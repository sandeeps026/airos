/* ============================================================================
 * AirOS - 64-bit Interrupt Descriptor Table (IDT) & 8259 PIC Driver
 * ============================================================================
 * By default, the legacy 8259 PIC maps hardware IRQs 0..7 to CPU vectors
 * 8..15 — which COLLIDES with CPU exceptions (e.g. Double Fault #DF is 8!).
 * We remap master PIC IRQs to 32..39 and slave PIC IRQs to 40..47.
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define IDT_ENTRIES 256
#define KERNEL_CODE_SEL 0x08

/* 8259 PIC I/O ports */
#define PIC1_CMD  0x20
#define PIC1_DATA 0x21
#define PIC2_CMD  0xA0
#define PIC2_DATA 0xA1

typedef struct __attribute__((packed)) {
    uint16_t offset_low;
    uint16_t selector;
    uint8_t  ist;        /* Interrupt Stack Table offset (0 = unused) */
    uint8_t  type_attr;  /* 0x8E = Present | Ring 0 | 64-bit Interrupt Gate */
    uint16_t offset_mid;
    uint32_t offset_high;
    uint32_t reserved;
} IdtEntry;

extern uint64_t isr_stub_table[48];

static IdtEntry idt[IDT_ENTRIES];

static const char *EXCEPTION_NAMES[32] = {
    "Divide-by-Zero (#DE)",
    "Debug (#DB)",
    "Non-Maskable Interrupt (NMI)",
    "Breakpoint (#BP)",
    "Overflow (#OF)",
    "Bound Range Exceeded (#BR)",
    "Invalid Opcode (#UD)",
    "Device Not Available (#NM)",
    "Double Fault (#DF)",
    "Coprocessor Segment Overrun",
    "Invalid TSS (#TS)",
    "Segment Not Present (#NP)",
    "Stack-Segment Fault (#SS)",
    "General Protection Fault (#GP)",
    "Page Fault (#PF)",
    "Reserved (15)",
    "x87 FPU Error (#MF)",
    "Alignment Check (#AC)",
    "Machine Check (#MC)",
    "SIMD Floating-Point (#XM)",
    "Virtualization Exception (#VE)",
    "Control Protection (#CP)",
    "Reserved (22)", "Reserved (23)", "Reserved (24)", "Reserved (25)",
    "Reserved (26)", "Reserved (27)", "Reserved (28)", "Reserved (29)",
    "Reserved (30)", "Reserved (31)"
};

static void idt_set_gate(int vec, uint64_t handler, uint8_t type_attr) {
    idt[vec].offset_low  = (uint16_t)(handler & 0xFFFF);
    idt[vec].selector    = KERNEL_CODE_SEL;
    idt[vec].ist         = 0;
    idt[vec].type_attr   = type_attr;
    idt[vec].offset_mid  = (uint16_t)((handler >> 16) & 0xFFFF);
    idt[vec].offset_high = (uint32_t)((handler >> 32) & 0xFFFFFFFF);
    idt[vec].reserved    = 0;
}

void pic_remap(void) {
    /* ICW1: begin initialization in cascade mode */
    outb(PIC1_CMD, 0x11); io_wait();
    outb(PIC2_CMD, 0x11); io_wait();

    /* ICW2: vector offsets (IRQ0..7 -> 32..39, IRQ8..15 -> 40..47) */
    outb(PIC1_DATA, 0x20); io_wait();
    outb(PIC2_DATA, 0x28); io_wait();

    /* ICW3: tell master there is a slave at IRQ2, tell slave its cascade ID */
    outb(PIC1_DATA, 0x04); io_wait();
    outb(PIC2_DATA, 0x02); io_wait();

    /* ICW4: 8086/88 mode */
    outb(PIC1_DATA, 0x01); io_wait();
    outb(PIC2_DATA, 0x01); io_wait();

    /* Mask ALL IRQs initially; individual drivers unmask what they need */
    outb(PIC1_DATA, 0xFF);
    outb(PIC2_DATA, 0xFF);
}

void pic_unmask_irq(uint8_t irq) {
    uint16_t port = (irq < 8) ? PIC1_DATA : PIC2_DATA;
    uint8_t  bit  = (irq < 8) ? irq : (uint8_t)(irq - 8);
    uint8_t  mask = inb(port) & (uint8_t)~(1u << bit);
    outb(port, mask);
}

void pic_send_eoi(uint8_t irq) {
    if (irq >= 8) {
        outb(PIC2_CMD, 0x20);
    }
    outb(PIC1_CMD, 0x20);
}

void idt_init(void) {
    memset(idt, 0, sizeof(idt));

    for (int i = 0; i < 48; i++) {
        idt_set_gate(i, isr_stub_table[i], 0x8E);
    }

    IdtPtr ptr = {
        .limit = (uint16_t)(sizeof(idt) - 1),
        .base  = (uint64_t)(uintptr_t)idt,
    };
    load_idt(&ptr);

    pic_remap();
}

void interrupt_dispatch(InterruptFrame *frame) {
    if (frame->vector < 32) {
        /* CPU Exception: print rich diagnostic dump and halt cleanly */
        vga_set_color(VGA_WHITE, VGA_RED);
        kprintf("\n====================================================================\n");
        kprintf("  KERNEL EXCEPTION: %s (vector %lu)\n",
                EXCEPTION_NAMES[frame->vector], frame->vector);
        kprintf("====================================================================\n");
        vga_set_color(VGA_YELLOW, VGA_BLACK);
        kprintf("  RIP = %p   CS = 0x%lx   RFLAGS = 0x%lx\n",
                (void *)frame->rip, frame->cs, frame->rflags);
        kprintf("  RSP = %p   SS = 0x%lx   ERR    = 0x%lx\n",
                (void *)frame->rsp, frame->ss, frame->error_code);
        kprintf("  RAX = %p   RBX = %p\n", (void *)frame->rax, (void *)frame->rbx);
        kprintf("  RCX = %p   RDX = %p\n", (void *)frame->rcx, (void *)frame->rdx);
        kprintf("  RSI = %p   RDI = %p\n", (void *)frame->rsi, (void *)frame->rdi);
        if (frame->vector == 14) {
            uint64_t ec = frame->error_code;
            kprintf("  CR2 (faulting address) = %p\n", (void *)read_cr2());
            kprintf("  #PF reason: %s | %s | %s\n",
                    (ec & 1) ? "Protection violation" : "Page not present",
                    (ec & 2) ? "Write" : "Read",
                    (ec & 4) ? "User mode (Ring 3)" : "Supervisor mode (Ring 0)");
        }
        kprintf("\n  System halted. Reset the VM to reboot.\n");
        while (1) {
            cpu_cli();
            cpu_hlt();
        }
    }

    /* Hardware IRQ (vectors 32..47) */
    uint8_t irq = (uint8_t)(frame->vector - 32);
    if (irq == 0) {
        pit_handle_irq();
        /* Send EOI BEFORE context switching so timer IRQs keep firing! */
        pic_send_eoi(irq);
        sched_on_tick();
        return;
    } else if (irq == 1) {
        kbd_handle_irq();
    } else if (irq == 4) {
        serial_handle_irq();
    }
    pic_send_eoi(irq);
}
