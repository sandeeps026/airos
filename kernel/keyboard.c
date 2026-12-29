/* ============================================================================
 * AirOS - PS/2 Keyboard Driver (IRQ1, I/O port 0x60)
 * ============================================================================
 * Decodes Scancode Set 1 make/break codes into ASCII (plus arrow keys) and
 * pushes them into a lock-free single-producer/single-consumer ring buffer.
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define KBD_DATA_PORT 0x60
#define KBD_BUF_SIZE  256

static const char SCANCODE_NORMAL[128] = {
    0,    27,  '1', '2', '3', '4', '5', '6', '7', '8', '9', '0', '-', '=', '\b',
    '\t', 'q', 'w', 'e', 'r', 't', 'y', 'u', 'i', 'o', 'p', '[', ']', '\n', 0,
    'a',  's', 'd', 'f', 'g', 'h', 'j', 'k', 'l', ';', '\'', '`', 0, '\\',
    'z',  'x', 'c', 'v', 'b', 'n', 'm', ',', '.', '/', 0,   '*', 0, ' ', 0
};

static const char SCANCODE_SHIFT[128] = {
    0,    27,  '!', '@', '#', '$', '%', '^', '&', '*', '(', ')', '_', '+', '\b',
    '\t', 'Q', 'W', 'E', 'R', 'T', 'Y', 'U', 'I', 'O', 'P', '{', '}', '\n', 0,
    'A',  'S', 'D', 'F', 'G', 'H', 'J', 'K', 'L', ':', '"', '~', 0, '|',
    'Z',  'X', 'C', 'V', 'B', 'N', 'M', '<', '>', '?', 0,   '*', 0, ' ', 0
};

static volatile uint8_t key_buf[KBD_BUF_SIZE];
static volatile size_t  head = 0;
static volatile size_t  tail = 0;

static bool shift_down = false;
static bool ctrl_down  = false;
static bool caps_lock  = false;
static bool extended   = false;

static void push_key(uint8_t k) {
    size_t next = (head + 1) % KBD_BUF_SIZE;
    if (next != tail) {
        key_buf[head] = k;
        head = next;
    }
}

void kbd_init(void) {
    head = 0;
    tail = 0;
    shift_down = false;
    ctrl_down = false;
    caps_lock = false;
    extended = false;
    /* Drain any stale byte waiting in the keyboard controller */
    while (inb(0x64) & 0x01) {
        (void)inb(KBD_DATA_PORT);
    }
    pic_unmask_irq(1);
}

void kbd_handle_irq(void) {
    uint8_t sc = inb(KBD_DATA_PORT);

    if (sc == 0xE0) {
        extended = true;
        return;
    }

    bool released = (sc & 0x80) != 0;
    uint8_t code  = sc & 0x7F;

    if (extended) {
        extended = false;
        if (!released) {
            switch (code) {
                case 0x48: push_key(KEY_UP);    break;
                case 0x50: push_key(KEY_DOWN);  break;
                case 0x4B: push_key(KEY_LEFT);  break;
                case 0x4D: push_key(KEY_RIGHT); break;
                default: break;
            }
        }
        return;
    }

    /* Modifier keys */
    if (code == 0x2A || code == 0x36) { /* Left / Right Shift */
        shift_down = !released;
        return;
    }
    if (code == 0x1D) { /* Left Ctrl */
        ctrl_down = !released;
        return;
    }
    if (code == 0x3A && !released) { /* Caps Lock toggle */
        caps_lock = !caps_lock;
        return;
    }

    if (released) return;

    char ch = shift_down ? SCANCODE_SHIFT[code] : SCANCODE_NORMAL[code];
    if (ch == 0) return;

    if (caps_lock && ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 'A');
    } else if (caps_lock && shift_down && ch >= 'A' && ch <= 'Z') {
        ch = (char)(ch - 'A' + 'a');
    }

    if (ctrl_down && ch >= 'a' && ch <= 'z') {
        ch = (char)(ch - 'a' + 1);
    }

    push_key((uint8_t)ch);
}

int kbd_try_read_key(void) {
    if (tail == head) {
        return -1;
    }
    uint8_t k = key_buf[tail];
    tail = (tail + 1) % KBD_BUF_SIZE;
    return (int)k;
}
