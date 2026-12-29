/* ============================================================================
 * AirOS - CMOS Real-Time Clock (RTC) Driver (I/O ports 0x70 / 0x71)
 * ============================================================================
 * Reads wall-clock date/time directly from motherboard/VM CMOS registers.
 * Handles both BCD and binary modes, plus 12-hour/24-hour formatting.
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define CMOS_ADDR 0x70
#define CMOS_DATA 0x71

static uint8_t cmos_read(uint8_t reg) {
    outb(CMOS_ADDR, reg);
    return inb(CMOS_DATA);
}

static bool rtc_updating(void) {
    return (cmos_read(0x0A) & 0x80) != 0;
}

static uint8_t bcd_to_bin(uint8_t val) {
    return (uint8_t)((val & 0x0F) + ((val / 16) * 10));
}

void rtc_read(RtcTime *out) {
    if (!out) return;

    uint8_t sec, min, hour, day, month, year;
    uint8_t last_sec, last_min, last_hour, last_day, last_month, last_year;

    /* Read twice until identical to prevent mid-second rollover glitches */
    do {
        while (rtc_updating()) {}
        sec   = cmos_read(0x00);
        min   = cmos_read(0x02);
        hour  = cmos_read(0x04);
        day   = cmos_read(0x07);
        month = cmos_read(0x08);
        year  = cmos_read(0x09);

        while (rtc_updating()) {}
        last_sec   = cmos_read(0x00);
        last_min   = cmos_read(0x02);
        last_hour  = cmos_read(0x04);
        last_day   = cmos_read(0x07);
        last_month = cmos_read(0x08);
        last_year  = cmos_read(0x09);
    } while (sec != last_sec || min != last_min || hour != last_hour ||
             day != last_day || month != last_month || year != last_year);

    uint8_t reg_b = cmos_read(0x0B);
    bool is_binary = (reg_b & 0x04) != 0;
    bool is_24h    = (reg_b & 0x02) != 0;

    if (!is_binary) {
        sec   = bcd_to_bin(sec);
        min   = bcd_to_bin(min);
        hour  = (uint8_t)(((hour & 0x0F) + (((hour & 0x70) / 16) * 10)) | (hour & 0x80));
        day   = bcd_to_bin(day);
        month = bcd_to_bin(month);
        year  = bcd_to_bin(year);
    }

    if (!is_24h && (hour & 0x80)) {
        hour = (uint8_t)(((hour & 0x7F) + 12) % 24);
    }

    out->year   = (uint16_t)(2000 + year);
    out->month  = month;
    out->day    = day;
    out->hour   = hour;
    out->minute = min;
    out->second = sec;
}
