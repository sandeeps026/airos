; =============================================================================
; AirOS - Stage 2 Bootloader (16-bit Real -> 32-bit Protected -> 64-bit Long)
; =============================================================================
; Loaded at 0x7E00 (LBA 1..8). Performs the classic x86_64 boot sequence:
;
;   16-bit Real Mode:
;     1. Enable the A20 address line (so addresses above 1 MiB don't wrap).
;     2. Query BIOS E820 memory map (int 0x15, EAX=0xE820) into 0x0600.
;     3. Load the kernel binary from LBA 9 into 0x10000 (below 1 MiB bounce buf).
;     4. Populate BootInfo struct at 0x0500 for the C kernel.
;     5. Load a 32-bit flat GDT, set CR0.PE, far-jump to Protected Mode.
;
;   32-bit Protected Mode:
;     6. Copy the kernel from 0x10000 up to its link address 0x100000 (1 MiB).
;     7. Verify CPU supports 64-bit Long Mode (CPUID 0x80000001).
;     8. Build identity-mapped 4-level paging tables (128 MiB via 2 MiB pages):
;          PML4 @ 0x1000 -> PDPT @ 0x2000 -> PD @ 0x3000
;     9. Enable PAE (CR4.PAE), Long Mode (EFER.LME), and Paging (CR0.PG).
;    10. Load a 64-bit GDT and far-jump into Long Mode!
;
;   64-bit Long Mode:
;    11. Set data segments, pass BootInfo* (0x0500) in RDI (SysV AMD64 ABI),
;        and jump straight to kernel entry at 0x100000.
; =============================================================================

[BITS 16]
[ORG 0x7E00]

BOOT_INFO_ADDR      equ 0x0500
E820_BUFFER_ADDR    equ 0x0600
E820_MAX_ENTRIES    equ 64
PML4_ADDR           equ 0x1000
PDPT_ADDR           equ 0x2000
PD_ADDR             equ 0x3000

KERNEL_LOAD_SEG     equ 0x1000      ; Temporary bounce buffer at 0x00010000
KERNEL_LOAD_PHYS    equ 0x00010000
KERNEL_DEST_PHYS    equ 0x00100000  ; Final physical load address (1 MiB)
KERNEL_START_LBA    equ 9           ; Right after MBR (0) + Stage 2 (1..8)
READ_CHUNK_SECTORS  equ 16          ; 8 KiB per BIOS read (safe on all BIOSes)

BOOT_INFO_MAGIC     equ 0x4149524F  ; "AIRO"

; Fixed header right at 0x7E00 so build.py can patch the exact kernel size.
stage2_header:
    jmp stage2_start                ; 2 bytes (short jump)
    nop                             ; 1 byte
    nop                             ; 1 byte
kernel_sectors:
    dd 0                            ; Offset +4: patched by build.py!

stage2_start:
    mov [boot_drive], dl
    xor ax, ax
    mov ds, ax
    mov es, ax

    mov si, msg_stage2
    call print_str16

    ; 1. Enable A20 line
    call enable_a20
    mov si, msg_a20
    call print_str16

    ; 2. Query BIOS E820 memory map
    call detect_e820
    mov si, msg_e820
    call print_str16

    ; 3. Load kernel from disk into bounce buffer at 0x10000
    call load_kernel
    mov si, msg_kern
    call print_str16

    ; 4. Fill BootInfo struct at 0x0500 (matches kernel/include/bootinfo.h)
    ;    +0  u32 magic
    ;    +4  u32 e820_count
    ;    +8  u64 e820_addr
    ;    +16 u32 kernel_sectors
    ;    +20 u32 boot_drive
    mov dword [BOOT_INFO_ADDR + 0],  BOOT_INFO_MAGIC
    mov eax, [e820_count]
    mov dword [BOOT_INFO_ADDR + 4],  eax
    mov dword [BOOT_INFO_ADDR + 8],  E820_BUFFER_ADDR
    mov dword [BOOT_INFO_ADDR + 12], 0
    mov eax, [kernel_sectors]
    mov dword [BOOT_INFO_ADDR + 16], eax
    movzx eax, byte [boot_drive]
    mov dword [BOOT_INFO_ADDR + 20], eax

    ; 5. Switch to 32-bit Protected Mode
    cli
    lgdt [gdt32_desc]
    mov eax, cr0
    or  eax, 1                      ; Set CR0.PE (Protection Enable)
    mov cr0, eax
    jmp CODE32_SEL:pm32_start       ; Far jump flushes pipeline & loads CS

; -----------------------------------------------------------------------------
; 16-bit Helpers
; -----------------------------------------------------------------------------
enable_a20:
    ; Try BIOS int 0x15 AX=0x2401 first
    mov ax, 0x2401
    int 0x15
    ; Also enable via Fast A20 gate (port 0x92) as a reliable fallback
    in  al, 0x92
    test al, 2
    jnz .done
    or  al, 2
    and al, 0xFE                    ; Never accidentally set bit 0 (fast reset!)
    out 0x92, al
.done:
    ret

detect_e820:
    xor ebx, ebx                    ; Continuation value = 0
    xor bp, bp                      ; Entry count = 0
    mov di, E820_BUFFER_ADDR
.loop:
    mov eax, 0xE820
    mov ecx, 24                     ; Request 24-byte ACPI 3.0 entry
    mov edx, 0x534D4150             ; Magic "SMAP"
    mov dword [di + 20], 1          ; Force valid ACPI 3.x attribute
    int 0x15
    jc .done                        ; Carry set = end or unsupported
    cmp eax, 0x534D4150
    jne .done
    cmp cl, 20
    jb .skip                        ; Ignore entries shorter than 20 bytes
    cmp dword [di + 8], 0
    jne .keep
    cmp dword [di + 12], 0
    je .skip                        ; Skip zero-length entries
.keep:
    inc bp
    add di, 24
    cmp bp, E820_MAX_ENTRIES
    jae .done
.skip:
    test ebx, ebx
    jz .done
    jmp .loop
.done:
    mov [e820_count], bp
    ret

load_kernel:
    mov eax, [kernel_sectors]
    test eax, eax
    jz .no_kernel

    mov [sectors_left], eax
    mov dword [cur_lba], KERNEL_START_LBA
    mov word  [cur_seg], KERNEL_LOAD_SEG

.loop:
    mov eax, [sectors_left]
    test eax, eax
    jz .done

    ; Read min(sectors_left, READ_CHUNK_SECTORS)
    cmp eax, READ_CHUNK_SECTORS
    jbe .use_rem
    mov eax, READ_CHUNK_SECTORS
.use_rem:
    mov [dap_count], ax
    mov word [dap_off], 0
    mov bx, [cur_seg]
    mov [dap_seg], bx
    mov ebx, [cur_lba]
    mov [dap_lba_lo], ebx
    mov dword [dap_lba_hi], 0

    mov ah, 0x42
    mov dl, [boot_drive]
    mov si, dap_kern
    int 0x13
    jc .disk_err

    ; Advance LBA, segment, and remaining count
    movzx eax, word [dap_count]
    sub [sectors_left], eax
    add [cur_lba], eax
    shl ax, 5                       ; sectors * 512 / 16 = sectors * 32
    add [cur_seg], ax
    jmp .loop

.done:
    ret

.no_kernel:
    mov si, msg_nokern
    call print_str16
    jmp hang16

.disk_err:
    mov si, msg_kerr
    call print_str16
    jmp hang16

hang16:
    cli
    hlt
    jmp hang16

print_str16:
    pusha
    mov ah, 0x0E
    xor bx, bx
    mov bl, 0x0A                    ; Light green for Stage 2 progress
.loop:
    lodsb
    test al, al
    jz .done
    int 0x10
    jmp .loop
.done:
    popa
    ret

; -----------------------------------------------------------------------------
; 32-bit Protected Mode
; -----------------------------------------------------------------------------
[BITS 32]
pm32_start:
    mov ax, DATA32_SEL
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x00090000             ; Temporary 32-bit stack

    ; 6. Copy kernel from 0x10000 (bounce buffer) to 0x100000 (1 MiB)
    mov eax, [kernel_sectors]
    shl eax, 7                      ; sectors * 512 / 4 = sectors * 128 dwords
    mov ecx, eax
    mov esi, KERNEL_LOAD_PHYS
    mov edi, KERNEL_DEST_PHYS
    cld
    rep movsd

    ; 7. Check for Long Mode support via CPUID
    mov eax, 0x80000000
    cpuid
    cmp eax, 0x80000001
    jb no_long_mode
    mov eax, 0x80000001
    cpuid
    test edx, (1 << 29)             ; EDX bit 29 = LM (Long Mode)
    jz no_long_mode

    ; 8. Build identity-mapped 4-level page tables (first 128 MiB)
    ;    Zero 3 pages (PML4, PDPT, PD = 12 KiB)
    mov edi, PML4_ADDR
    xor eax, eax
    mov ecx, (3 * 4096) / 4
    rep stosd

    ; PML4[0] -> PDPT (Present | Writable)
    mov dword [PML4_ADDR], PDPT_ADDR | 0x03
    ; PDPT[0] -> PD   (Present | Writable)
    mov dword [PDPT_ADDR], PD_ADDR   | 0x03

    ; PD[0..63] -> 2 MiB huge pages covering 0x00000000..0x07FFFFFF (128 MiB)
    mov edi, PD_ADDR
    mov eax, 0x00000083             ; Present (1) | Writable (2) | PageSize 2MiB (0x80)
    mov ecx, 64
.fill_pd:
    mov [edi], eax
    mov dword [edi + 4], 0
    add eax, 0x00200000             ; +2 MiB
    add edi, 8
    loop .fill_pd

    ; 9. Enable PAE, Long Mode (EFER.LME), and Paging (CR0.PG)
    mov eax, PML4_ADDR
    mov cr3, eax

    mov eax, cr4
    or  eax, (1 << 5)               ; CR4.PAE
    mov cr4, eax

    mov ecx, 0xC0000080             ; IA32_EFER MSR
    rdmsr
    or  eax, (1 << 8)               ; EFER.LME (Long Mode Enable)
    wrmsr

    mov eax, cr0
    or  eax, (1 << 31)              ; CR0.PG (Paging Enable)
    mov cr0, eax

    ; 10. Load 64-bit GDT and far-jump into 64-bit Long Mode
    lgdt [gdt64_desc]
    jmp CODE64_SEL:lm64_start

no_long_mode:
    ; Write "ERR: No 64-bit CPU" directly to VGA memory at 0xB8000
    mov edi, 0xB8000
    mov esi, msg_nolm32
    mov ah, 0x4F
.loop:
    lodsb
    test al, al
    jz .halt
    stosw
    jmp .loop
.halt:
    cli
    hlt
    jmp .halt

; -----------------------------------------------------------------------------
; 64-bit Long Mode
; -----------------------------------------------------------------------------
[BITS 64]
lm64_start:
    mov ax, DATA64_SEL
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov rsp, 0x00090000             ; Kernel entry will switch to its own .bss stack

    ; Pass BootInfo* (0x0500) in RDI (first arg in System V AMD64 ABI)
    mov rdi, BOOT_INFO_ADDR
    mov rax, KERNEL_DEST_PHYS
    jmp rax

; -----------------------------------------------------------------------------
; Data & Descriptor Tables
; -----------------------------------------------------------------------------
boot_drive:     db 0
e820_count:     dd 0
sectors_left:   dd 0
cur_lba:        dd 0
cur_seg:        dw 0

msg_stage2:     db "AirOS Stage 2 (16->32->64-bit):", 13, 10, 0
msg_a20:        db "  [OK] A20 gate enabled", 13, 10, 0
msg_e820:       db "  [OK] BIOS E820 memory map saved", 13, 10, 0
msg_kern:       db "  [OK] Kernel loaded; entering Long Mode...", 13, 10, 0
msg_nokern:     db "  [ERR] kernel_sectors == 0", 13, 10, 0
msg_kerr:       db "  [ERR] Kernel disk read failed", 13, 10, 0
msg_nolm32:     db "ERROR: CPU does not support 64-bit Long Mode!", 0

align 4
dap_kern:
    db 0x10
    db 0x00
dap_count:
    dw 0
dap_off:
    dw 0
dap_seg:
    dw 0
dap_lba_lo:
    dd 0
dap_lba_hi:
    dd 0

; 32-bit flat GDT (base=0, limit=4 GiB)
align 8
gdt32_start:
    dq 0x0000000000000000           ; 0x00: Null descriptor
    dq 0x00CF9A000000FFFF           ; 0x08: 32-bit Code (exec/read, ring 0)
    dq 0x00CF92000000FFFF           ; 0x10: 32-bit Data (read/write, ring 0)
gdt32_end:

gdt32_desc:
    dw gdt32_end - gdt32_start - 1
    dd gdt32_start

CODE32_SEL equ 0x08
DATA32_SEL equ 0x10

; 64-bit Long Mode GDT
align 8
gdt64_start:
    dq 0x0000000000000000           ; 0x00: Null descriptor
    dq 0x00AF9A000000FFFF           ; 0x08: 64-bit Code (L=1, exec/read, ring 0)
    dq 0x00CF92000000FFFF           ; 0x10: 64-bit Data (read/write, ring 0)
gdt64_end:

gdt64_desc:
    dw gdt64_end - gdt64_start - 1
    dq gdt64_start

CODE64_SEL equ 0x08
DATA64_SEL equ 0x10

; Pad Stage 2 to exactly 8 sectors (4096 bytes)
times 4096 - ($ - $$) db 0
