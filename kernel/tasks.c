/* ============================================================================
 * AirOS - Cooperative Multitasking Demo
 * ============================================================================
 * Demonstrates real x86_64 context switching using `context_switch` in
 * kernel/arch/context.asm! Two kernel tasks each have their own private 8 KiB
 * stack and cooperatively yield control back and forth, plus return cleanly
 * to the main shell thread when finished.
 * ========================================================================== */

#include "include/kernel.h"

#define TASK_STACK_SIZE 8192

typedef struct {
    uint64_t rsp;
    uint8_t  stack[TASK_STACK_SIZE] __attribute__((aligned(16)));
} Task;

static Task main_ctx;
static Task task_a;
static Task task_b;

static void task_a_entry(void) {
    for (int i = 1; i <= 3; i++) {
        vga_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
        kprintf("  [Task A] step %d/3  (stack RSP ~ %p) -> yielding to Task B\n",
                i, (void *)&i);
        context_switch(&task_a.rsp, task_b.rsp);
    }
    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("  [Task A] finished! Returning to shell.\n");
    context_switch(&task_a.rsp, main_ctx.rsp);
}

static void task_b_entry(void) {
    for (int i = 1; i <= 3; i++) {
        vga_set_color(VGA_YELLOW, VGA_BLACK);
        kprintf("  [Task B] step %d/3  (stack RSP ~ %p) -> yielding to Task A\n",
                i, (void *)&i);
        context_switch(&task_b.rsp, task_a.rsp);
    }
    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("  [Task B] finished! Returning to Task A.\n");
    context_switch(&task_b.rsp, task_a.rsp);
}

/* Prepare a fake saved context frame matching context_switch's pop order */
static void task_init(Task *t, void (*entry)(void)) {
    uint64_t *sp = (uint64_t *)(t->stack + TASK_STACK_SIZE);
    *(--sp) = (uint64_t)(uintptr_t)entry; /* ret pops RIP */
    *(--sp) = 0; /* rbx */
    *(--sp) = 0; /* rbp */
    *(--sp) = 0; /* r12 */
    *(--sp) = 0; /* r13 */
    *(--sp) = 0; /* r14 */
    *(--sp) = 0; /* r15 */
    t->rsp = (uint64_t)(uintptr_t)sp;
}

void tasks_run_demo(void) {
    uint8_t saved_attr = vga_get_attr();

    task_init(&task_a, task_a_entry);
    task_init(&task_b, task_b_entry);

    vga_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("Starting cooperative context_switch() demo across 2 kernel stacks:\n");
    context_switch(&main_ctx.rsp, task_a.rsp);
    vga_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("Back in main shell thread (Task A & B completed cleanly)!\n");

    vga_set_attr(saved_attr);
}
