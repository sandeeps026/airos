/* ============================================================================
 * AirOS - COM1 Serial Port Driver (16550 UART at I/O port 0x3F8)
 * ============================================================================
 * Serial output is mirrored to the host terminal when running QEMU with
 * `-serial stdio`. Incoming bytes are captured on IRQ4 into a 256-byte ring
 * buffer so fast pastes and scripts never overflow the 16-byte UART FIFO!
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define COM1 0x3F8
#define SERIAL_BUF_SIZE 256

static volatile uint8_t rx_buf[SERIAL_BUF_SIZE];
static volatile size_t  rx_head = 0;
static volatile size_t  rx_tail = 0;

static void rx_push(uint8_t b) {
    if (b == '\r') b = '\n';
    else if (b == 0x7F) b = '\b'; /* Terminal DEL -> backspace */
    size_t next = (rx_head + 1) % SERIAL_BUF_SIZE;
    if (next != rx_tail) {
        rx_buf[rx_head] = b;
        rx_head = next;
    }
}

void serial_init(void) {
    rx_head = 0;
    rx_tail = 0;
    outb(COM1 + 1, 0x00); /* Disable interrupts during setup */
    outb(COM1 + 3, 0x80); /* Enable DLAB (set baud rate divisor) */
    outb(COM1 + 0, 0x01); /* Divisor = 1 -> 115200 baud (lo) */
    outb(COM1 + 1, 0x00); /*                            (hi) */
    outb(COM1 + 3, 0x03); /* 8 bits, no parity, 1 stop bit (8N1) */
    outb(COM1 + 2, 0x07); /* Enable FIFO, clear RX/TX, 1-byte trigger threshold */
    outb(COM1 + 4, 0x0B); /* IRQs enabled, RTS/DSR set */
}

void serial_enable_irq(void) {
    /* Drain any stale bytes, enable RX Data Available interrupt (IER bit 0) */
    while (inb(COM1 + 5) & 0x01) {
        (void)inb(COM1);
    }
    outb(COM1 + 1, 0x01);
    pic_unmask_irq(4);
}

void serial_handle_irq(void) {
    while (inb(COM1 + 5) & 0x01) {
        rx_push(inb(COM1));
    }
}

static bool serial_tx_empty(void) {
    return (inb(COM1 + 5) & 0x20) != 0;
}

void serial_putc(char c) {
    if (c == '\n') {
        while (!serial_tx_empty()) {}
        outb(COM1, '\r');
    }
    while (!serial_tx_empty()) {}
    outb(COM1, (uint8_t)c);
}

void serial_write(const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        serial_putc(s[i]);
    }
}

void serial_puts(const char *s) {
    while (*s) {
        serial_putc(*s++);
    }
}

int serial_try_read_char(void) {
    if (rx_tail == rx_head) {
        return -1;
    }
    uint8_t b = rx_buf[rx_tail];
    rx_tail = (rx_tail + 1) % SERIAL_BUF_SIZE;
    return (int)b;
}
