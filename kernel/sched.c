/* ============================================================================
 * AirOS - Preemptive Round-Robin Kernel Scheduler
 * ============================================================================
 * Runs up to 16 kernel tasks, each with its own 16 KiB heap-allocated stack.
 * Driven by the 100 Hz PIT timer (IRQ0): every 5 ticks (50 ms quantum),
 * `sched_on_tick()` wakes sleeping tasks and switches to the next READY task
 * via Assembly `context_switch()`!
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define MAX_TASKS       16
#define TASK_STACK_SIZE 16384
#define QUANTUM_TICKS   5

static TaskControlBlock tasks[MAX_TASKS];
static int              current_idx   = 0;
static uint32_t         next_pid      = 1;
static uint32_t         quantum_left  = QUANTUM_TICKS;
static volatile bool    sched_ready   = false;
static volatile int     preempt_depth = 0;

/* Internal trampoline so brand-new tasks enable interrupts (IF=1) and exit cleanly */
static void task_trampoline(void) {
    cpu_sti();
    TaskControlBlock *self = &tasks[current_idx];
    if (self->entry) {
        self->entry(self->arg);
    }
    sched_exit();
}

static void copy_name(char *dst, const char *src, size_t max_len) {
    size_t i = 0;
    while (i + 1 < max_len && src && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void sched_init(void) {
    memset(tasks, 0, sizeof(tasks));
    /* Task 0 represents the boot/shell kernel thread already executing */
    tasks[0].pid   = 0;
    tasks[0].state = TASK_RUNNING;
    copy_name(tasks[0].name, "shell", sizeof(tasks[0].name));
    current_idx   = 0;
    quantum_left  = QUANTUM_TICKS;
    preempt_depth = 0;
    sched_ready   = true;
}

void sched_preempt_disable(void) {
    uint64_t flags = irq_save();
    preempt_depth++;
    irq_restore(flags);
}

void sched_preempt_enable(void) {
    uint64_t flags = irq_save();
    if (preempt_depth > 0) preempt_depth--;
    irq_restore(flags);
}

uint32_t sched_current_pid(void) {
    return tasks[current_idx].pid;
}

int sched_spawn(const char *name, void (*entry)(void *), void *arg) {
    uint64_t flags = irq_save();

    int slot = -1;
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED || tasks[i].state == TASK_DEAD) {
            if (tasks[i].stack_base) {
                kfree(tasks[i].stack_base);
                tasks[i].stack_base = NULL;
            }
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        irq_restore(flags);
        return -1;
    }

    uint8_t *stack = (uint8_t *)kmalloc(TASK_STACK_SIZE, 16);
    if (!stack) {
        irq_restore(flags);
        return -1;
    }

    TaskControlBlock *t = &tasks[slot];
    memset(t, 0, sizeof(*t));
    t->pid        = next_pid++;
    t->state      = TASK_READY;
    t->stack_base = stack;
    t->entry      = entry;
    t->arg        = arg;
    copy_name(t->name, name ? name : "worker", sizeof(t->name));

    /* Build synthetic context_switch frame matching kernel/arch/context.asm */
    uint64_t *sp = (uint64_t *)(stack + TASK_STACK_SIZE);
    *(--sp) = (uint64_t)(uintptr_t)task_trampoline; /* ret pops RIP */
    *(--sp) = 0; /* rbx */
    *(--sp) = 0; /* rbp */
    *(--sp) = 0; /* r12 */
    *(--sp) = 0; /* r13 */
    *(--sp) = 0; /* r14 */
    *(--sp) = 0; /* r15 */
    t->rsp  = (uint64_t)(uintptr_t)sp;

    irq_restore(flags);
    return (int)t->pid;
}

static int pick_next_ready(void) {
    for (int off = 1; off <= MAX_TASKS; off++) {
        int idx = (current_idx + off) % MAX_TASKS;
        if (tasks[idx].state == TASK_READY) {
            return idx;
        }
    }
    return -1;
}

void sched_yield(void) {
    uint64_t flags = irq_save();
    if (!sched_ready || preempt_depth > 0) {
        irq_restore(flags);
        return;
    }

    int next = pick_next_ready();
    if (next < 0 || next == current_idx) {
        irq_restore(flags);
        return;
    }

    int prev = current_idx;
    if (tasks[prev].state == TASK_RUNNING) {
        tasks[prev].state = TASK_READY;
    }
    tasks[next].state = TASK_RUNNING;
    tasks[next].switches++;
    current_idx  = next;
    quantum_left = QUANTUM_TICKS;

    context_switch(&tasks[prev].rsp, tasks[next].rsp);
    irq_restore(flags);
}

void sched_exit(void) {
    uint64_t flags = irq_save();
    tasks[current_idx].state = TASK_DEAD;
    int next = pick_next_ready();
    if (next < 0) next = 0; /* Fall back to shell */

    int prev = current_idx;
    tasks[next].state = TASK_RUNNING;
    tasks[next].switches++;
    current_idx  = next;
    quantum_left = QUANTUM_TICKS;

    context_switch(&tasks[prev].rsp, tasks[next].rsp);
    /* Never reached */
    while (1) { cpu_cli(); cpu_hlt(); }
    (void)flags;
}

bool sched_kill(uint32_t pid) {
    if (pid == 0) return false; /* Never kill shell */
    uint64_t flags = irq_save();
    for (int i = 1; i < MAX_TASKS; i++) {
        if (tasks[i].pid == pid &&
            (tasks[i].state == TASK_READY || tasks[i].state == TASK_SLEEPING)) {
            tasks[i].state = TASK_DEAD;
            irq_restore(flags);
            return true;
        }
    }
    irq_restore(flags);
    return false;
}

void sched_sleep_ms(uint64_t ms) {
    uint64_t flags = irq_save();
    uint64_t wait_ticks = (ms * PIT_HZ + 999) / 1000;
    if (wait_ticks == 0 && ms > 0) wait_ticks = 1;
    tasks[current_idx].wake_tick = pit_ticks() + wait_ticks;
    tasks[current_idx].state     = TASK_SLEEPING;

    int next = pick_next_ready();
    if (next >= 0 && next != current_idx) {
        int prev = current_idx;
        tasks[next].state = TASK_RUNNING;
        tasks[next].switches++;
        current_idx  = next;
        quantum_left = QUANTUM_TICKS;
        context_switch(&tasks[prev].rsp, tasks[next].rsp);
    } else {
        /* Nothing else ready; revert to running and hlt-wait */
        tasks[current_idx].state = TASK_RUNNING;
        irq_restore(flags);
        pit_sleep_ms(ms);
        return;
    }
    irq_restore(flags);
}

/* Called from IRQ0 AFTER pic_send_eoi(0) so preemption works cleanly! */
void sched_on_tick(void) {
    if (!sched_ready) return;

    uint64_t now = pit_ticks();
    tasks[current_idx].ticks_total++;

    /* Wake any sleeping tasks whose timer expired */
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_SLEEPING && now >= tasks[i].wake_tick) {
            tasks[i].state = TASK_READY;
        }
    }

    if (preempt_depth > 0) return;

    if (quantum_left > 0) quantum_left--;
    if (quantum_left > 0) return;

    quantum_left = QUANTUM_TICKS;
    int next = pick_next_ready();
    if (next < 0 || next == current_idx) return;

    int prev = current_idx;
    if (tasks[prev].state == TASK_RUNNING) {
        tasks[prev].state = TASK_READY;
    }
    tasks[next].state = TASK_RUNNING;
    tasks[next].switches++;
    current_idx = next;

    context_switch(&tasks[prev].rsp, tasks[next].rsp);
}

/* Silent background worker incremented preemptively (visible live in `ps`!) */
static void bg_worker(void *arg) {
    (void)arg;
    TaskControlBlock *self = &tasks[current_idx];
    while (self->state != TASK_DEAD) {
        self->counter++;
        /* Mix of busy work and sleep so both preemption & wakeups are exercised */
        for (volatile int i = 0; i < 50000; i++) {}
        if ((self->counter % 10) == 0) {
            sched_sleep_ms(50);
        }
    }
}

int sched_spawn_counter(const char *name) {
    return sched_spawn(name && name[0] ? name : "counter", bg_worker, NULL);
}

void sched_print_ps(void) {
    uint64_t flags = irq_save();
    kprintf("PID   STATE     TICKS   SWITCHES  COUNTER   NAME\n");
    kprintf("----------------------------------------------------\n");
    for (int i = 0; i < MAX_TASKS; i++) {
        if (tasks[i].state == TASK_UNUSED) continue;
        const char *st = "UNKNOWN";
        switch (tasks[i].state) {
            case TASK_READY:    st = "READY   "; break;
            case TASK_RUNNING:  st = "RUNNING "; break;
            case TASK_SLEEPING: st = "SLEEPING"; break;
            case TASK_DEAD:     st = "DEAD    "; break;
            default: break;
        }
        kprintf("%3u   %s  %6lu    %6lu    %7lu   %s\n",
                tasks[i].pid, st, tasks[i].ticks_total,
                tasks[i].switches, tasks[i].counter, tasks[i].name);
    }
    irq_restore(flags);
}

/* Short visible demonstration: spawns 2 real workers and waits for both */
static volatile int demo_done = 0;
static void demo_worker(void *arg) {
    uint64_t id = (uint64_t)(uintptr_t)arg;
    for (int step = 1; step <= 3; step++) {
        uint64_t rsp_probe = 0;
        vga_set_color(id == 1 ? VGA_LIGHT_CYAN : VGA_YELLOW, VGA_BLACK);
        kprintf("  [Worker %lu] step %d/3 (PID %u, stack RSP ~ %p)\n",
                id, step, sched_current_pid(), (void *)&rsp_probe);
        sched_yield();
    }
    demo_done++;
}

void tasks_run_demo(void) {
    uint8_t saved = vga_get_attr();
    demo_done = 0;

    int pid_a = sched_spawn("demo-A", demo_worker, (void *)1);
    int pid_b = sched_spawn("demo-B", demo_worker, (void *)2);

    vga_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("Spawned preemptive kernel workers (PID %d & PID %d):\n", pid_a, pid_b);
    while (demo_done < 2) {
        sched_yield();
        cpu_hlt();
    }
    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("Both workers completed cleanly and returned to shell!\n");
    vga_set_attr(saved);
}
