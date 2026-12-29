/* ============================================================================
 * AirOS - Programmable Interval Timer (8253/8254 PIT, IRQ0)
 * ============================================================================
 * The PIT ticks at a base oscillator frequency of 1,193,182 Hz. We divide it
 * down to generate a periodic IRQ0 interrupt (default 100 Hz = every 10 ms).
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define PIT_CHANNEL0  0x40
#define PIT_CMD       0x43
#define PIT_BASE_FREQ 1193182u

static volatile uint64_t ticks = 0;
static uint32_t current_hz = PIT_HZ;

void pit_init(uint32_t freq_hz) {
    if (freq_hz == 0) freq_hz = PIT_HZ;
    current_hz = freq_hz;
    uint32_t divisor = PIT_BASE_FREQ / freq_hz;
    if (divisor > 65535u) divisor = 65535u;

    /* Channel 0 | lobyte/hibyte | mode 3 (square wave) | binary */
    outb(PIT_CMD, 0x36);
    outb(PIT_CHANNEL0, (uint8_t)(divisor & 0xFF));
    outb(PIT_CHANNEL0, (uint8_t)((divisor >> 8) & 0xFF));

    pic_unmask_irq(0);
}

void pit_handle_irq(void) {
    ticks++;
}

uint64_t pit_ticks(void) {
    return ticks;
}

void pit_sleep_ms(uint64_t ms) {
    uint64_t wait_ticks = (ms * current_hz + 999) / 1000;
    if (wait_ticks == 0 && ms > 0) wait_ticks = 1;
    uint64_t target = ticks + wait_ticks;
    while (ticks < target) {
        cpu_hlt(); /* Sleep CPU until next interrupt saves power! */
    }
}
