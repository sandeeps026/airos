; =============================================================================
; AirOS - 64-bit Interrupt Service Routine (ISR) & IRQ Stubs
; =============================================================================
; When a CPU exception (0..31) or hardware IRQ (32..47) fires, the CPU pushes
; SS, RSP, RFLAGS, CS, RIP (and optionally an error code for certain faults).
;
; These stubs normalize the stack frame to match `struct InterruptFrame` in
; kernel/include/kernel.h, save every general-purpose register, call the C
; dispatcher (`interrupt_dispatch`), restore all registers, and execute `iretq`.
; =============================================================================

[BITS 64]
[DEFAULT REL]

section .text
extern interrupt_dispatch
global isr_stub_table
global load_idt
global cpu_cli
global cpu_sti
global cpu_hlt
global read_cr2
global read_cpuid

; Exceptions without a hardware error code push a dummy 0 for uniform layout.
%macro ISR_NOERR 1
isr_stub_%1:
    push qword 0                ; Dummy error code
    push qword %1               ; Interrupt vector number
    jmp isr_common
%endmacro

%macro ISR_ERR 1
isr_stub_%1:
    push qword %1               ; CPU already pushed error code
    jmp isr_common
%endmacro

; CPU Exceptions 0..31
ISR_NOERR 0                     ; #DE Divide-by-zero
ISR_NOERR 1                     ; #DB Debug
ISR_NOERR 2                     ; NMI
ISR_NOERR 3                     ; #BP Breakpoint
ISR_NOERR 4                     ; #OF Overflow
ISR_NOERR 5                     ; #BR Bound Range Exceeded
ISR_NOERR 6                     ; #UD Invalid Opcode
ISR_NOERR 7                     ; #NM Device Not Available
ISR_ERR   8                     ; #DF Double Fault
ISR_NOERR 9                     ; Coprocessor Segment Overrun
ISR_ERR   10                    ; #TS Invalid TSS
ISR_ERR   11                    ; #NP Segment Not Present
ISR_ERR   12                    ; #SS Stack-Segment Fault
ISR_ERR   13                    ; #GP General Protection Fault
ISR_ERR   14                    ; #PF Page Fault
ISR_NOERR 15                    ; Reserved
ISR_NOERR 16                    ; #MF x87 FPU Error
ISR_ERR   17                    ; #AC Alignment Check
ISR_NOERR 18                    ; #MC Machine Check
ISR_NOERR 19                    ; #XM SIMD FP Exception
ISR_NOERR 20                    ; #VE Virtualization
ISR_ERR   21                    ; #CP Control Protection
ISR_NOERR 22
ISR_NOERR 23
ISR_NOERR 24
ISR_NOERR 25
ISR_NOERR 26
ISR_NOERR 27
ISR_NOERR 28
ISR_ERR   29
ISR_ERR   30
ISR_NOERR 31

; Hardware IRQs 0..15 (remapped by 8259 PIC to vectors 32..47)
%assign i 32
%rep 16
    ISR_NOERR i
%assign i i+1
%endrep

isr_common:
    ; Save all general-purpose registers (matches struct InterruptFrame)
    push rax
    push rbx
    push rcx
    push rdx
    push rsi
    push rdi
    push rbp
    push r8
    push r9
    push r10
    push r11
    push r12
    push r13
    push r14
    push r15

    ; Pass pointer to InterruptFrame in RDI (SysV AMD64 ABI)
    mov rdi, rsp
    ; Ensure 16-byte stack alignment before calling C
    mov rbp, rsp
    and rsp, ~0xF
    call interrupt_dispatch
    mov rsp, rbp

    ; Restore all general-purpose registers
    pop r15
    pop r14
    pop r13
    pop r12
    pop r11
    pop r10
    pop r9
    pop r8
    pop rbp
    pop rdi
    pop rsi
    pop rdx
    pop rcx
    pop rbx
    pop rax

    add rsp, 16                 ; Pop vector + error_code
    iretq                       ; Return from interrupt (restores RIP, CS, RFLAGS, RSP, SS)

; void load_idt(const struct IdtPtr *ptr)
load_idt:
    lidt [rdi]
    ret

; void cpu_cli(void)
cpu_cli:
    cli
    ret

; void cpu_sti(void)
cpu_sti:
    sti
    ret

; void cpu_hlt(void)
cpu_hlt:
    hlt
    ret

; uint64_t read_cr2(void)  -- faulting virtual address on Page Fault (#PF)
read_cr2:
    mov rax, cr2
    ret

; void read_cpuid(uint32_t leaf, uint32_t subleaf, uint32_t out[4])
;   EDI = leaf, ESI = subleaf, RDX = out[4] pointer
read_cpuid:
    push rbx
    mov r8, rdx                 ; Save output pointer (cpuid clobbers edx!)
    mov eax, edi
    mov ecx, esi
    cpuid
    mov [r8 + 0],  eax
    mov [r8 + 4],  ebx
    mov [r8 + 8],  ecx
    mov [r8 + 12], edx
    pop rbx
    ret

section .rodata
align 8
isr_stub_table:
%assign i 0
%rep 48
    dq isr_stub_%+i
%assign i i+1
%endrep
