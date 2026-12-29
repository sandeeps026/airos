; =============================================================================
; AirOS - 64-bit Kernel Entry Point
; =============================================================================
; Placed at exact physical address 0x00100000 via linker.ld (.text.boot).
; Stage 2 jumps here in 64-bit Long Mode with RDI = BootInfo* (0x0500).
;
; Responsibilities:
;   1. Save BootInfo* (RDI).
;   2. Switch RSP to our dedicated 64 KiB kernel stack inside .bss.
;   3. Zero out the .bss section (uninitialized globals in C & Rust).
;   4. Call C's kmain(BootInfo*).
;   5. If kmain ever returns, halt safely forever.
; =============================================================================

[BITS 64]
[DEFAULT REL]

section .text.boot
global _start
extern kmain
extern _bss_start
extern _bss_end

_start:
    cli
    cld
    mov rbx, rdi                ; Preserve BootInfo* across rep stosq

    ; Set up 16-byte-aligned 64 KiB kernel stack
    lea rsp, [stack_top]
    and rsp, ~0xF

    ; Zero .bss (required by C & Rust standards for static zero-init globals)
    lea rdi, [_bss_start]
    lea rcx, [_bss_end]
    sub rcx, rdi
    shr rcx, 3                  ; Bytes -> qwords (linker aligns _bss_start/_bss_end to 16)
    xor rax, rax
    rep stosq

    ; Restore BootInfo* as first argument and call C kmain(BootInfo*)
    mov rdi, rbx
    call kmain

.hang:
    cli
    hlt
    jmp .hang

; Kernel stack lives in .bss (64 KiB)
section .bss
align 16
stack_bottom:
    resb 65536
stack_top:
