#ifndef AIROS_PORTS_H
#define AIROS_PORTS_H

#include "types.h"

/* x86 Port I/O instructions (talking directly to legacy hardware controllers) */
static inline void outb(uint16_t port, uint8_t value) {
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint8_t inb(uint16_t port) {
    uint8_t ret;
    __asm__ volatile ("inb %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static inline void outw(uint16_t port, uint16_t value) {
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline uint16_t inw(uint16_t port) {
    uint16_t ret;
    __asm__ volatile ("inw %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

/* Tiny delay (~1-4 us) for older PIC/PS2 hardware by writing to unused port 0x80 */
static inline void io_wait(void) {
    outb(0x80, 0);
}

#endif
