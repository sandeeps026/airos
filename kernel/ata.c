/* ============================================================================
 * AirOS - ATA PIO LBA28 Disk Driver + Persistent DiskFS
 * ============================================================================
 * Reads and writes 512-byte sectors directly to the primary IDE drive
 * (`0x1F0..0x1F7`) using polling PIO mode — no DMA setup required!
 *
 * AirOS reserves LBA 2048..2184 (at 1 MiB inside the 2 MiB disk image) for
 * a tiny persistent filesystem so files survive VM reboots & power-offs!
 *   LBA 2048       : Superblock (magic "AFDS", version 1)
 *   LBA 2049..2050 : 16 file table entries (name[28], size, slot, used)
 *   LBA 2056..2183 : 16 file data slots (8 sectors = 4 KiB each)
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define ATA_DATA    0x1F0
#define ATA_ERR     0x1F1
#define ATA_SECCNT  0x1F2
#define ATA_LBA_LO  0x1F3
#define ATA_LBA_MID 0x1F4
#define ATA_LBA_HI  0x1F5
#define ATA_DRIVE   0x1F6
#define ATA_STATUS  0x1F7
#define ATA_CMD     0x1F7

#define ATA_SR_BSY  0x80
#define ATA_SR_DRQ  0x08
#define ATA_SR_ERR  0x01

#define DISKFS_SUPER_LBA   2048u
#define DISKFS_TABLE_LBA   2049u
#define DISKFS_DATA_LBA    2056u
#define DISKFS_MAGIC       0x53444641u /* "AFDS" */
#define DISKFS_MAX_FILES   16
#define DISKFS_SLOT_SECS   8           /* 4 KiB per file */
#define DISKFS_MAX_BYTES   (DISKFS_SLOT_SECS * 512)

typedef struct __attribute__((packed)) {
    uint32_t magic;
    uint32_t version;
    uint32_t max_files;
    uint8_t  pad[500];
} DiskSuper;

typedef struct __attribute__((packed)) {
    char     name[24];
    uint32_t size;
    uint32_t used;
} DiskEntry;

static bool ata_present = false;

static bool ata_wait_not_bsy(void) {
    for (int i = 0; i < 100000; i++) {
        uint8_t st = inb(ATA_STATUS);
        if (st == 0xFF) return false; /* Floating bus = no drive */
        if (!(st & ATA_SR_BSY)) return true;
    }
    return false;
}

static bool ata_wait_drq(void) {
    for (int i = 0; i < 100000; i++) {
        uint8_t st = inb(ATA_STATUS);
        if (st & ATA_SR_ERR) return false;
        if (!(st & ATA_SR_BSY) && (st & ATA_SR_DRQ)) return true;
    }
    return false;
}

bool ata_init(void) {
    outb(ATA_DRIVE, 0xE0); /* Primary master, LBA mode */
    io_wait();
    uint8_t st = inb(ATA_STATUS);
    ata_present = (st != 0x00 && st != 0xFF);
    return ata_present;
}

bool ata_read_sector(uint32_t lba, uint8_t *buf) {
    if (!ata_present) return false;
    sched_preempt_disable();

    bool ok = false;
    if (!ata_wait_not_bsy()) goto done;

    outb(ATA_DRIVE,  (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    outb(ATA_SECCNT, 1);
    outb(ATA_LBA_LO, (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID,(uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HI, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_CMD,    0x20); /* READ SECTORS */

    if (!ata_wait_drq()) goto done;
    uint16_t *w = (uint16_t *)buf;
    for (int i = 0; i < 256; i++) {
        w[i] = inw(ATA_DATA);
    }
    ok = true;
done:
    sched_preempt_enable();
    return ok;
}

bool ata_write_sector(uint32_t lba, const uint8_t *buf) {
    if (!ata_present) return false;
    sched_preempt_disable();

    bool ok = false;
    if (!ata_wait_not_bsy()) goto done;

    outb(ATA_DRIVE,  (uint8_t)(0xE0 | ((lba >> 24) & 0x0F)));
    outb(ATA_SECCNT, 1);
    outb(ATA_LBA_LO, (uint8_t)(lba & 0xFF));
    outb(ATA_LBA_MID,(uint8_t)((lba >> 8) & 0xFF));
    outb(ATA_LBA_HI, (uint8_t)((lba >> 16) & 0xFF));
    outb(ATA_CMD,    0x30); /* WRITE SECTORS */

    if (!ata_wait_drq()) goto done;
    const uint16_t *w = (const uint16_t *)buf;
    for (int i = 0; i < 256; i++) {
        outw(ATA_DATA, w[i]);
    }
    outb(ATA_CMD, 0xE7); /* CACHE FLUSH so data lands on host image immediately */
    ata_wait_not_bsy();
    ok = true;
done:
    sched_preempt_enable();
    return ok;
}

/* ---------------------------------------------------------------------------
 * Simple Persistent DiskFS (built on top of ATA PIO LBA28)
 * ------------------------------------------------------------------------- */
static bool diskfs_format_if_needed(void) {
    if (!ata_present) return false;
    DiskSuper sb;
    if (!ata_read_sector(DISKFS_SUPER_LBA, (uint8_t *)&sb)) return false;
    if (sb.magic == DISKFS_MAGIC && sb.version == 1) return true;

    memset(&sb, 0, sizeof(sb));
    sb.magic     = DISKFS_MAGIC;
    sb.version   = 1;
    sb.max_files = DISKFS_MAX_FILES;
    if (!ata_write_sector(DISKFS_SUPER_LBA, (const uint8_t *)&sb)) return false;

    uint8_t zero[512];
    memset(zero, 0, sizeof(zero));
    return ata_write_sector(DISKFS_TABLE_LBA, zero);
}

static bool name_eq(const char *a, const char *b) {
    for (int i = 0; i < 24; i++) {
        if (a[i] != b[i]) return false;
        if (a[i] == '\0') return true;
    }
    return true;
}

void diskfs_list(void) {
    if (!diskfs_format_if_needed()) {
        kprintf("Disk unavailable (no primary ATA IDE drive).\n");
        return;
    }
    DiskEntry table[DISKFS_MAX_FILES];
    if (!ata_read_sector(DISKFS_TABLE_LBA, (uint8_t *)table)) {
        kprintf("Disk read error.\n");
        return;
    }
    int count = 0;
    for (int i = 0; i < DISKFS_MAX_FILES; i++) {
        if (table[i].used) {
            kprintf("  %4u B  %s\n", table[i].size, table[i].name);
            count++;
        }
    }
    if (count == 0) {
        kprintf("(diskfs empty — try: disksave note.txt hello persistent world!)\n");
    }
}

bool diskfs_write(const char *name, const char *data, size_t len) {
    if (!diskfs_format_if_needed()) return false;
    if (!name || !name[0]) return false;
    if (len > DISKFS_MAX_BYTES) len = DISKFS_MAX_BYTES;

    DiskEntry table[DISKFS_MAX_FILES];
    if (!ata_read_sector(DISKFS_TABLE_LBA, (uint8_t *)table)) return false;

    int slot = -1;
    for (int i = 0; i < DISKFS_MAX_FILES; i++) {
        if (table[i].used && name_eq(table[i].name, name)) {
            slot = i;
            break;
        }
        if (!table[i].used && slot < 0) {
            slot = i;
        }
    }
    if (slot < 0) return false;

    /* Write file payload across up to 8 sectors */
    uint32_t base_lba = DISKFS_DATA_LBA + (uint32_t)(slot * DISKFS_SLOT_SECS);
    uint8_t sec[512];
    for (uint32_t s = 0; s < DISKFS_SLOT_SECS; s++) {
        size_t off = (size_t)s * 512;
        if (off >= len) break;
        memset(sec, 0, sizeof(sec));
        size_t chunk = len - off;
        if (chunk > 512) chunk = 512;
        memcpy(sec, data + off, chunk);
        if (!ata_write_sector(base_lba + s, sec)) return false;
    }

    memset(table[slot].name, 0, sizeof(table[slot].name));
    size_t nlen = strlen(name);
    if (nlen > 23) nlen = 23;
    memcpy(table[slot].name, name, nlen);
    table[slot].size = (uint32_t)len;
    table[slot].used = 1;

    return ata_write_sector(DISKFS_TABLE_LBA, (const uint8_t *)table);
}

bool diskfs_cat(const char *name) {
    if (!diskfs_format_if_needed()) return false;
    DiskEntry table[DISKFS_MAX_FILES];
    if (!ata_read_sector(DISKFS_TABLE_LBA, (uint8_t *)table)) return false;

    int slot = -1;
    for (int i = 0; i < DISKFS_MAX_FILES; i++) {
        if (table[i].used && name_eq(table[i].name, name)) {
            slot = i;
            break;
        }
    }
    if (slot < 0) return false;

    uint32_t remaining = table[slot].size;
    uint32_t base_lba  = DISKFS_DATA_LBA + (uint32_t)(slot * DISKFS_SLOT_SECS);
    uint8_t sec[512];
    for (uint32_t s = 0; s < DISKFS_SLOT_SECS && remaining > 0; s++) {
        if (!ata_read_sector(base_lba + s, sec)) return false;
        uint32_t chunk = remaining > 512 ? 512 : remaining;
        for (uint32_t j = 0; j < chunk; j++) {
            vga_putc((char)sec[j]);
            serial_putc((char)sec[j]);
        }
        remaining -= chunk;
    }
    kprintf("\n");
    return true;
}

bool diskfs_remove(const char *name) {
    if (!diskfs_format_if_needed()) return false;
    DiskEntry table[DISKFS_MAX_FILES];
    if (!ata_read_sector(DISKFS_TABLE_LBA, (uint8_t *)table)) return false;

    for (int i = 0; i < DISKFS_MAX_FILES; i++) {
        if (table[i].used && name_eq(table[i].name, name)) {
            table[i].used = 0;
            table[i].size = 0;
            table[i].name[0] = '\0';
            return ata_write_sector(DISKFS_TABLE_LBA, (const uint8_t *)table);
        }
    }
    return false;
}
