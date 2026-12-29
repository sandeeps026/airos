/* ============================================================================
 * AirOS - x86_64 Syscall Setup (`syscall`/`sysret`) & Ring 3 Demo Runner
 * ============================================================================
 * Configures MSRs for fast Ring 3 -> Ring 0 system calls:
 *   IA32_EFER  (0xC0000080): bit 0 (SCE = System Call Extensions)
 *   IA32_STAR  (0xC0000081): [47:32] = Kernel CS (0x08), [63:48] = User base (0x10)
 *   IA32_LSTAR (0xC0000082): target RIP (`syscall_entry`)
 *   IA32_FMASK (0xC0000084): RFLAGS mask (0x200 clears IF on entry)
 *
 * User virtual layout (under PDPT[1], completely isolated from kernel PDPT[0]):
 *   0x4000_0000 : User code page  (4 KiB, P | U)
 *   0x4000_1000 : Guard page      (unmapped!)
 *   0x4000_2000 : User stack page (4 KiB, P | W | U, grows down from 0x4000_3000)
 * ========================================================================== */

#include "include/kernel.h"
#include "include/ports.h"

#define MSR_EFER  0xC0000080u
#define MSR_STAR  0xC0000081u
#define MSR_LSTAR 0xC0000082u
#define MSR_FMASK 0xC0000084u

#define USER_CODE_VIRT   0x40000000ULL
#define USER_STACK_VIRT  0x40002000ULL
#define USER_STACK_TOP   0x40003000ULL
#define USER_SPACE_END   0x40004000ULL

extern void     syscall_entry(void);
extern uint64_t enter_ring3(uint64_t user_rip, uint64_t user_rsp, uint64_t k_rsp);
extern uint8_t  user_prog_start[];
extern uint8_t  user_prog_end[];
extern uint8_t  user_fault_start[];
extern uint8_t  user_fault_end[];

static bool     user_mapped = false;
static uint64_t user_code_phys = 0;
static uint64_t user_stack_phys = 0;

void syscall_init(void) {
    uint64_t efer = rdmsr(MSR_EFER);
    wrmsr(MSR_EFER, efer | 1ULL); /* Enable SCE (syscall/sysret) */

    /* STAR[47:32] = 0x08 (kernel CS; SS=0x10), STAR[63:48] = 0x10 (user SS=0x1B, CS=0x23) */
    uint64_t star = (0x0010ULL << 48) | (0x0008ULL << 32);
    wrmsr(MSR_STAR, star);
    wrmsr(MSR_LSTAR, (uint64_t)(uintptr_t)syscall_entry);
    wrmsr(MSR_FMASK, 0x200ULL); /* Clear IF while switching to kernel stack */
}

static bool is_valid_user_buf(uint64_t ptr, uint64_t len) {
    if (len > 4096) return false;
    if (ptr < USER_CODE_VIRT) return false;
    if (ptr + len < ptr) return false;
    if (ptr + len > USER_SPACE_END) return false;
    return true;
}

uint64_t syscall_dispatch(uint64_t num, uint64_t a1, uint64_t a2, uint64_t a3) {
    (void)a3;
    switch (num) {
        case 0: { /* SYS_WRITE(ptr, len) */
            if (!is_valid_user_buf(a1, a2)) {
                return (uint64_t)-1;
            }
            const char *buf = (const char *)(uintptr_t)a1;
            uint8_t saved = vga_get_attr();
            vga_set_color(VGA_LIGHT_CYAN, VGA_BLACK);
            for (uint64_t i = 0; i < a2; i++) {
                vga_putc(buf[i]);
                serial_putc(buf[i]);
            }
            vga_set_attr(saved);
            return a2;
        }
        case 1: { /* SYS_GETPID() */
            return (uint64_t)sched_current_pid();
        }
        case 2: { /* SYS_TICKS() */
            return pit_ticks();
        }
        case 3: { /* SYS_SLEEP_MS(ms) */
            pit_sleep_ms(a1 > 5000 ? 5000 : a1);
            return 0;
        }
        default:
            return (uint64_t)-1;
    }
}

static bool ensure_user_pages(void) {
    if (user_mapped) return true;
    user_code_phys  = pmm_alloc_frame();
    user_stack_phys = pmm_alloc_frame();
    if (!user_code_phys || !user_stack_phys) return false;

    memset((void *)(uintptr_t)user_code_phys, 0, PAGE_SIZE);
    memset((void *)(uintptr_t)user_stack_phys, 0, PAGE_SIZE);

    /* Map user code & user stack under PDPT[1] (U/S=1), leaving guard page unmapped! */
    vmm_map_page(USER_CODE_VIRT,  user_code_phys,  VMM_PRESENT | VMM_USER);
    vmm_map_page(USER_STACK_VIRT, user_stack_phys, VMM_PRESENT | VMM_WRITABLE | VMM_USER);
    user_mapped = true;
    return true;
}

static uint64_t run_user_blob(const uint8_t *start, const uint8_t *end) {
    if (!ensure_user_pages()) {
        kprintf("ERROR: could not allocate user-mode pages.\n");
        return (uint64_t)-1;
    }
    size_t len = (size_t)(end - start);
    if (len > PAGE_SIZE) len = PAGE_SIZE;

    /* Kernel writes directly via physical alias (supervisor-only identity map) */
    memset((void *)(uintptr_t)user_code_phys, 0, PAGE_SIZE);
    memcpy((void *)(uintptr_t)user_code_phys, start, len);

    /* Disable preemption while inside the Ring 3 demo trampoline */
    sched_preempt_disable();
    uint64_t k_rsp = tss_default_rsp0();
    tss_set_rsp0(k_rsp);
    uint64_t exit_code = enter_ring3(USER_CODE_VIRT, USER_STACK_TOP, k_rsp);
    sched_preempt_enable();
    return exit_code;
}

void usermode_run_demo(void) {
    uint8_t saved = vga_get_attr();
    vga_set_color(VGA_WHITE, VGA_BLACK);
    kprintf("Entering Ring 3 (code @ 0x%lx, stack @ 0x%lx, PDPT[1] user-isolated)...\n",
            USER_CODE_VIRT, USER_STACK_TOP);

    uint64_t code = run_user_blob(user_prog_start, user_prog_end);

    vga_set_color(VGA_LIGHT_GREEN, VGA_BLACK);
    kprintf("Back in Ring 0 kernel! Ring 3 process exited with code %lu.\n", code);
    vga_set_attr(saved);
}

void usermode_run_fault_demo(void) {
    kprintf("Entering Ring 3 and attempting illegal read of kernel @ 0x00100000...\n");
    (void)run_user_blob(user_fault_start, user_fault_end);
}
