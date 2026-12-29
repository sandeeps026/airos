/* ============================================================================
 * AirOS - PCI Configuration Space Scanner (I/O ports 0xCF8 / 0xCFC)
 * ============================================================================
 * Enumerates virtual/physical PCI devices on bus 0 (devices 0..31, func 0..7)
 * so learners can see the real hardware topology inside QEMU/VirtualBox!
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define PCI_CONFIG_ADDR 0xCF8
#define PCI_CONFIG_DATA 0xCFC

static inline void outl(uint16_t port, uint32_t val) {
    __asm__ volatile ("outl %0, %1" : : "a"(val), "Nd"(port));
}

static inline uint32_t inl(uint16_t port) {
    uint32_t ret;
    __asm__ volatile ("inl %1, %0" : "=a"(ret) : "Nd"(port));
    return ret;
}

static uint32_t pci_read32(uint8_t bus, uint8_t dev, uint8_t func, uint8_t offset) {
    uint32_t addr = (1u << 31)
                  | ((uint32_t)bus  << 16)
                  | ((uint32_t)dev  << 11)
                  | ((uint32_t)func << 8)
                  | ((uint32_t)offset & 0xFCu);
    outl(PCI_CONFIG_ADDR, addr);
    return inl(PCI_CONFIG_DATA);
}

static const char *pci_class_name(uint8_t cls, uint8_t sub) {
    switch (cls) {
        case 0x01:
            if (sub == 0x01) return "IDE Controller";
            if (sub == 0x06) return "SATA Controller";
            if (sub == 0x08) return "NVMe Controller";
            return "Mass Storage";
        case 0x02:
            if (sub == 0x00) return "Ethernet NIC";
            return "Network Controller";
        case 0x03:
            if (sub == 0x00) return "VGA Display";
            return "Display Controller";
        case 0x04: return "Multimedia/Audio";
        case 0x06:
            if (sub == 0x00) return "Host Bridge";
            if (sub == 0x01) return "ISA Bridge";
            if (sub == 0x04) return "PCI-to-PCI Bridge";
            if (sub == 0x80) return "Other Bridge";
            return "Bridge Device";
        case 0x0C:
            if (sub == 0x03) return "USB Controller";
            return "Serial Bus";
        default: return "PCI Device";
    }
}

void pci_list_devices(void) {
    int count = 0;
    kprintf("BUS:DEV.FN  VENDOR:DEVICE  CLASS   DESCRIPTION\n");
    kprintf("----------------------------------------------------\n");

    for (uint8_t dev = 0; dev < 32; dev++) {
        uint32_t id0 = pci_read32(0, dev, 0, 0x00);
        uint16_t vendor0 = (uint16_t)(id0 & 0xFFFF);
        if (vendor0 == 0xFFFF) continue;

        uint32_t hdr = pci_read32(0, dev, 0, 0x0C);
        uint8_t max_func = ((hdr >> 16) & 0x80) ? 8 : 1;

        for (uint8_t func = 0; func < max_func; func++) {
            uint32_t id = pci_read32(0, dev, func, 0x00);
            uint16_t vendor = (uint16_t)(id & 0xFFFF);
            if (vendor == 0xFFFF) continue;
            uint16_t device = (uint16_t)((id >> 16) & 0xFFFF);

            uint32_t cls_reg = pci_read32(0, dev, func, 0x08);
            uint8_t cls = (uint8_t)((cls_reg >> 24) & 0xFF);
            uint8_t sub = (uint8_t)((cls_reg >> 16) & 0xFF);

            kprintf(" 00:%02x.%u    %04x:%04x      %02x.%02x   %s\n",
                    dev, func, vendor, device, cls, sub, pci_class_name(cls, sub));
            count++;
        }
    }
    kprintf("\nFound %d PCI function(s) on bus 0.\n", count);
}
