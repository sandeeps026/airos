; =============================================================================
; AirOS - Cooperative Context Switch (64-bit)
; =============================================================================
; void context_switch(uint64_t *old_rsp, uint64_t new_rsp);
;   RDI = pointer to save current task's RSP
;   RSI = next task's saved RSP
;
; Under System V AMD64 ABI, callee-saved registers are:
;   rbx, rbp, r12, r13, r14, r15 (plus return address already on stack).
; Swapping RSP literally switches which task's call stack is executing!
; =============================================================================

[BITS 64]
section .text
global context_switch

context_switch:
    push rbx
    push rbp
    push r12
    push r13
    push r14
    push r15

    mov [rdi], rsp              ; Save current task's stack pointer
    mov rsp, rsi                ; Switch to next task's stack pointer

    pop r15
    pop r14
    pop r13
    pop r12
    pop rbp
    pop rbx
    ret                         ; Pops next task's return address (entry or resume point)
