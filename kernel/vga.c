/* ============================================================================
 * AirOS - VGA Text Mode Driver (80x25 at physical 0xB8000)
 * ============================================================================
 * Each screen cell is 2 bytes (uint16_t):
 *   low byte  = ASCII character code
 *   high byte = color attribute ((bg << 4) | fg)
 * Hardware cursor position is controlled via CRT controller ports 0x3D4/0x3D5.
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define VGA_MEMORY ((volatile uint16_t *)0xB8000)
#define VGA_WIDTH  80
#define VGA_HEIGHT 25

#define VGA_CTRL_PORT 0x3D4
#define VGA_DATA_PORT 0x3D5

static size_t  cursor_row = 0;
static size_t  cursor_col = 0;
static uint8_t current_attr = (VGA_BLACK << 4) | VGA_LIGHT_GRAY;

static inline uint16_t vga_cell(char c, uint8_t attr) {
    return (uint16_t)(uint8_t)c | ((uint16_t)attr << 8);
}

static void vga_update_cursor(void) {
    uint16_t pos = (uint16_t)(cursor_row * VGA_WIDTH + cursor_col);
    outb(VGA_CTRL_PORT, 0x0F);
    outb(VGA_DATA_PORT, (uint8_t)(pos & 0xFF));
    outb(VGA_CTRL_PORT, 0x0E);
    outb(VGA_DATA_PORT, (uint8_t)((pos >> 8) & 0xFF));
}

static void vga_scroll(void) {
    if (cursor_row < VGA_HEIGHT) return;
    /* Move rows 1..24 up to 0..23 */
    for (size_t row = 1; row < VGA_HEIGHT; row++) {
        for (size_t col = 0; col < VGA_WIDTH; col++) {
            VGA_MEMORY[(row - 1) * VGA_WIDTH + col] = VGA_MEMORY[row * VGA_WIDTH + col];
        }
    }
    /* Clear last row */
    uint16_t blank = vga_cell(' ', current_attr);
    for (size_t col = 0; col < VGA_WIDTH; col++) {
        VGA_MEMORY[(VGA_HEIGHT - 1) * VGA_WIDTH + col] = blank;
    }
    cursor_row = VGA_HEIGHT - 1;
}

void vga_init(void) {
    current_attr = (VGA_BLACK << 4) | VGA_LIGHT_GRAY;
    vga_clear();
}

void vga_clear(void) {
    uint16_t blank = vga_cell(' ', current_attr);
    for (size_t i = 0; i < VGA_WIDTH * VGA_HEIGHT; i++) {
        VGA_MEMORY[i] = blank;
    }
    cursor_row = 0;
    cursor_col = 0;
    vga_update_cursor();
}

void vga_set_color(uint8_t fg, uint8_t bg) {
    current_attr = (uint8_t)(((bg & 0x0F) << 4) | (fg & 0x0F));
}

uint8_t vga_get_attr(void) {
    return current_attr;
}

void vga_set_attr(uint8_t attr) {
    current_attr = attr;
}

void vga_putc(char c) {
    if (c == '\n') {
        cursor_col = 0;
        cursor_row++;
        vga_scroll();
    } else if (c == '\r') {
        cursor_col = 0;
    } else if (c == '\b') {
        if (cursor_col > 0) {
            cursor_col--;
            VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] = vga_cell(' ', current_attr);
        } else if (cursor_row > 0) {
            cursor_row--;
            cursor_col = VGA_WIDTH - 1;
            VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] = vga_cell(' ', current_attr);
        }
    } else if (c == '\t') {
        size_t next = (cursor_col + 4) & ~3u;
        while (cursor_col < next && cursor_col < VGA_WIDTH) {
            VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] = vga_cell(' ', current_attr);
            cursor_col++;
        }
        if (cursor_col >= VGA_WIDTH) {
            cursor_col = 0;
            cursor_row++;
            vga_scroll();
        }
    } else {
        VGA_MEMORY[cursor_row * VGA_WIDTH + cursor_col] = vga_cell(c, current_attr);
        cursor_col++;
        if (cursor_col >= VGA_WIDTH) {
            cursor_col = 0;
            cursor_row++;
            vga_scroll();
        }
    }
    vga_update_cursor();
}

void vga_write(const char *s, size_t len) {
    for (size_t i = 0; i < len; i++) {
        vga_putc(s[i]);
    }
}

void vga_puts(const char *s) {
    while (*s) {
        vga_putc(*s++);
    }
}

/* ---------------------------------------------------------------------------
 * Minimal freestanding kprintf (outputs to BOTH VGA and COM1 serial)
 * Supports: %s, %c, %d, %u, %x, %X, %p, %lu, %lx, %llu, %llx, %%
 * ------------------------------------------------------------------------- */
static void kput_char(char c) {
    vga_putc(c);
    serial_putc(c);
}

static void kput_str(const char *s) {
    if (!s) s = "(null)";
    while (*s) kput_char(*s++);
}

static void kput_uint(uint64_t val, uint32_t base, bool upper, int min_width, char pad) {
    static const char *DIG_LO = "0123456789abcdef";
    static const char *DIG_HI = "0123456789ABCDEF";
    const char *digits = upper ? DIG_HI : DIG_LO;
    char buf[32];
    int i = 0;

    if (val == 0) {
        buf[i++] = '0';
    } else {
        while (val > 0) {
            buf[i++] = digits[val % base];
            val /= base;
        }
    }
    while (i < min_width) {
        buf[i++] = pad;
    }
    while (i > 0) {
        kput_char(buf[--i]);
    }
}

void kprintf(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);

    while (*fmt) {
        if (*fmt != '%') {
            kput_char(*fmt++);
            continue;
        }
        fmt++;
        char pad = ' ';
        int width = 0;
        if (*fmt == '0') {
            pad = '0';
            fmt++;
        }
        while (*fmt >= '0' && *fmt <= '9') {
            width = width * 10 + (*fmt - '0');
            fmt++;
        }

        int long_count = 0;
        while (*fmt == 'l') {
            long_count++;
            fmt++;
        }

        switch (*fmt) {
            case 'c':
                kput_char((char)va_arg(args, int));
                break;
            case 's':
                kput_str(va_arg(args, const char *));
                break;
            case 'd': {
                int64_t v = (long_count > 0) ? va_arg(args, int64_t) : va_arg(args, int);
                if (v < 0) {
                    kput_char('-');
                    kput_uint((uint64_t)(-v), 10, false, width > 0 ? width - 1 : 0, pad);
                } else {
                    kput_uint((uint64_t)v, 10, false, width, pad);
                }
                break;
            }
            case 'u': {
                uint64_t v = (long_count > 0) ? va_arg(args, uint64_t) : va_arg(args, unsigned int);
                kput_uint(v, 10, false, width, pad);
                break;
            }
            case 'x': {
                uint64_t v = (long_count > 0) ? va_arg(args, uint64_t) : va_arg(args, unsigned int);
                kput_uint(v, 16, false, width, pad);
                break;
            }
            case 'X': {
                uint64_t v = (long_count > 0) ? va_arg(args, uint64_t) : va_arg(args, unsigned int);
                kput_uint(v, 16, true, width, pad);
                break;
            }
            case 'p': {
                uint64_t v = (uint64_t)(uintptr_t)va_arg(args, void *);
                kput_str("0x");
                kput_uint(v, 16, false, 16, '0');
                break;
            }
            case '%':
                kput_char('%');
                break;
            default:
                kput_char('%');
                kput_char(*fmt);
                break;
        }
        if (*fmt) fmt++;
    }

    va_end(args);
}
