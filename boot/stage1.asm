; =============================================================================
; AirOS - Stage 1 Bootloader (MBR Boot Sector, 512 bytes)
; =============================================================================
; When the BIOS powers on (or a VM starts), it checks the first 512-byte
; sector (LBA 0) of the boot disk for the magic signature 0xAA55 at bytes
; 510-511. If found, the BIOS copies that sector to physical address 0x7C00
; and jumps there in 16-bit Real Mode with DL = boot drive number.
;
; Stage 1's only job:
;   1. Set up clean segment registers and a temporary stack below 0x7C00.
;   2. Print a short boot message using BIOS teletype (int 0x10).
;   3. Load Stage 2 (8 sectors = 4 KiB starting at LBA 1) to 0x7E00
;      using BIOS Extended Read (int 0x13, AH = 0x42).
;   4. Jump to Stage 2, passing the boot drive number in DL.
; =============================================================================

[BITS 16]
[ORG 0x7C00]

STAGE2_SEG      equ 0x0000
STAGE2_OFF      equ 0x7E00
STAGE2_SECTORS  equ 8           ; 8 * 512 = 4096 bytes (LBA 1..8)

start:
    cli                         ; Disable interrupts while changing stack/segments
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7C00              ; Stack grows downward safely below bootloader
    sti

    ; Normalize CS:IP to 0x0000:after_norm (some BIOSes jump to 0x07C0:0x0000)
    jmp 0x0000:after_norm

after_norm:
    mov [boot_drive], dl        ; Save BIOS boot drive number

    ; Set 80x25 VGA color text mode (mode 0x03) and clear screen
    mov ax, 0x0003
    int 0x10

    mov si, msg_stage1
    call print_str

    ; Verify BIOS supports Extended Read (int 0x13, AH=0x41)
    mov ah, 0x41
    mov bx, 0x55AA
    mov dl, [boot_drive]
    int 0x13
    jc disk_error
    cmp bx, 0xAA55
    jne disk_error

    ; Read Stage 2 from LBA 1 into 0x0000:0x7E00
    mov ah, 0x42
    mov dl, [boot_drive]
    mov si, dap_stage2
    int 0x13
    jc disk_error

    mov si, msg_ok
    call print_str

    ; Hand off control to Stage 2 with boot drive in DL
    mov dl, [boot_drive]
    jmp STAGE2_SEG:STAGE2_OFF

disk_error:
    mov si, msg_err
    call print_str
.hang:
    cli
    hlt
    jmp .hang

; Print null-terminated ASCII string at DS:SI via BIOS int 0x10
print_str:
    pusha
    mov ah, 0x0E
    mov bh, 0x00
    mov bl, 0x07
.loop:
    lodsb
    test al, al
    jz .done
    int 0x10
    jmp .loop
.done:
    popa
    ret

; Data
boot_drive: db 0
msg_stage1: db "AirOS Stage 1 (MBR 16-bit): loading Stage 2... ", 0
msg_ok:     db "OK", 13, 10, 0
msg_err:    db "DISK ERROR!", 13, 10, 0

; Disk Address Packet (16 bytes) for BIOS int 0x13 AH=0x42
align 4
dap_stage2:
    db 0x10                     ; Packet size (16 bytes)
    db 0x00                     ; Reserved
    dw STAGE2_SECTORS           ; Number of sectors to read
    dw STAGE2_OFF               ; Destination offset
    dw STAGE2_SEG               ; Destination segment
    dq 1                        ; Starting LBA (sector 1, right after MBR)

; Pad boot sector to 510 bytes and append the BIOS boot signature 0xAA55
times 510 - ($ - $$) db 0
dw 0xAA55
