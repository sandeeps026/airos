/* ============================================================================
 * AirOS Linker Script
 * ============================================================================
 * Links Assembly + C + Rust into a single flat ELF loaded at 1 MiB (0x100000).
 * build.py converts the ELF to a raw binary (kernel.bin) via rust-objcopy.
 * ========================================================================== */

ENTRY(_start)

SECTIONS
{
    . = 0x00100000;
    _kernel_start = .;

    /* Pin kernel entry stub (_start) at exact byte 0 (0x00100000) */
    .text ALIGN(4096) : {
        KEEP(*(.text.boot))
        *(.text .text.*)
    }

    .rodata ALIGN(4096) : {
        *(.rodata .rodata.*)
    }

    .data ALIGN(4096) : {
        *(.data .data.*)
    }

    .bss ALIGN(4096) : {
        _bss_start = .;
        *(COMMON)
        *(.bss .bss.*)
        . = ALIGN(16);
        _bss_end = .;
    }

    _kernel_end = ALIGN(4096);

    /DISCARD/ : {
        *(.eh_frame .eh_frame.*)
        *(.comment)
        *(.note .note.*)
    }
}
