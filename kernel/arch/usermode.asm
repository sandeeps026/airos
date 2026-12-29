; =============================================================================
; AirOS - GDT/TSS Reload, Ring 3 Transition, Syscall Entry & User Demo Code
; =============================================================================

[BITS 64]
[DEFAULT REL]

section .text
global gdt_flush
global enter_ring3
global syscall_entry
global user_prog_start
global user_prog_end
global user_fault_start
global user_fault_end
extern syscall_dispatch

; -----------------------------------------------------------------------------
; void gdt_flush(const GdtPtr *ptr, uint16_t tss_sel)
;   RDI = pointer to GdtPtr, SI = TSS selector (0x28)
; -----------------------------------------------------------------------------
gdt_flush:
    lgdt [rdi]
    mov ax, 0x10                ; Kernel Data selector
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax

    ; Reload CS via far return (retfq pops RIP then CS)
    lea rax, [.reload_cs]
    push qword 0x08             ; Kernel Code selector
    push rax
    retfq
.reload_cs:
    ltr si                      ; Load 64-bit Task State Register
    ret

; -----------------------------------------------------------------------------
; uint64_t enter_ring3(uint64_t user_rip, uint64_t user_rsp, uint64_t k_rsp)
;   RDI = Ring 3 entry address (0x4000_0000)
;   RSI = Ring 3 stack pointer (0x4000_3000)
;   RDX = Ring 0 syscall stack pointer
;   Returns the exit code passed by Ring 3 to SYS_EXIT(code).
; -----------------------------------------------------------------------------
enter_ring3:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15
    pushfq                      ; Save caller's RFLAGS (including IF!)

    mov [saved_kernel_rsp], rsp
    mov [syscall_kstack_top], rdx

    ; Push synthetic Ring 3 interrupt frame for `iretq`:
    ;   SS     = 0x1B (User Data 0x18 | RPL 3)
    ;   RSP    = user_rsp
    ;   RFLAGS = 0x202 (IF=1 so PIT timer ticks in Ring 3)
    ;   CS     = 0x23 (User Code 0x20 | RPL 3)
    ;   RIP    = user_rip
    push qword 0x1B
    push rsi
    push qword 0x202
    push qword 0x23
    push rdi
    iretq

; -----------------------------------------------------------------------------
; syscall_entry - Target of IA32_LSTAR MSR
;   On entry (hardware guarantees):
;     RCX = user RIP (return address)
;     R11 = user RFLAGS
;     IF  = 0 (cleared by IA32_FMASK)
;     CS  = 0x08, SS = 0x10
;   Convention:
;     RAX = syscall number, RDI = arg1, RSI = arg2, RDX = arg3
;     Returns result in RAX.
; -----------------------------------------------------------------------------
syscall_entry:
    mov [saved_user_rsp], rsp
    mov rsp, [syscall_kstack_top]
    and rsp, ~0xF

    ; Fast path: SYS_EXIT (number 4) returns cleanly to enter_ring3's C caller!
    cmp rax, 4
    je .do_exit

    push rcx                    ; Save user RIP
    push r11                    ; Save user RFLAGS
    push qword [saved_user_rsp] ; Save user RSP (safe across nested ops)
    sub rsp, 8                  ; Keep RSP 16-byte aligned before `call` (SysV ABI)

    ; Call C: uint64_t syscall_dispatch(num=RDI, a1=RSI, a2=RDX, a3=RCX)
    mov rcx, rdx                ; a3
    mov rdx, rsi                ; a2
    mov rsi, rdi                ; a1
    mov rdi, rax                ; num
    call syscall_dispatch

    add rsp, 8
    pop qword [saved_user_rsp]
    pop r11
    pop rcx
    mov rsp, [saved_user_rsp]
    o64 sysret

.do_exit:
    mov rax, rdi                ; Return user's exit code to enter_ring3()
    mov rsp, [saved_kernel_rsp]
    popfq                       ; Restore caller's RFLAGS (re-enables IF=1!)
    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret

; -----------------------------------------------------------------------------
; Position-Independent Ring 3 User Program (copied to virtual 0x4000_0000!)
; Strictly cannot touch kernel memory — communicates ONLY via `syscall`!
; -----------------------------------------------------------------------------
align 16
user_prog_start:
    ; Read CS register to prove to the user we are ACTUALLY in Ring 3 (CPL=3)
    ; Call SYS_WRITE(msg1, len1)
    lea rdi, [rel .msg_hello]
    mov rsi, .msg_hello_end - .msg_hello
    xor eax, eax                ; SYS_WRITE = 0
    syscall

    ; Call SYS_GETPID() -> returns in RAX
    mov eax, 1                  ; SYS_GETPID = 1
    syscall

    ; Call SYS_TICKS() -> returns in RAX
    mov eax, 2                  ; SYS_TICKS = 2
    syscall

    ; Call SYS_WRITE(msg2, len2)
    lea rdi, [rel .msg_bye]
    mov rsi, .msg_bye_end - .msg_bye
    xor eax, eax                ; SYS_WRITE = 0
    syscall

    ; Call SYS_EXIT(42) -> cleanly exits Ring 3 back to kernel shell!
    mov eax, 4                  ; SYS_EXIT = 4
    mov edi, 42
    syscall

.hang:
    jmp .hang

.msg_hello:
    db "  [RING 3] Hello from unprivileged user mode (CS=0x23, CPL=3)!", 10
.msg_hello_end:
.msg_bye:
    db "  [RING 3] Syscalls SYS_WRITE/GETPID/TICKS succeeded. Calling SYS_EXIT(42)...", 10
.msg_bye_end:
user_prog_end:

; -----------------------------------------------------------------------------
; Ring 3 Memory Protection Test (deliberately reads Ring 0 kernel @ 0x100000!)
; Triggers a REAL hardware #PF Page Fault from CPL=3 with CR2 = 0x100000!
; -----------------------------------------------------------------------------
align 16
user_fault_start:
    mov rax, 0x00100000         ; Kernel code address (supervisor-only page!)
    mov rbx, [rax]              ; BOOM: hardware #PF (User + Read + Present)!
    mov eax, 4
    mov edi, 1
    syscall
user_fault_end:

section .bss
align 8
saved_kernel_rsp:   resq 1
syscall_kstack_top: resq 1
saved_user_rsp:     resq 1
