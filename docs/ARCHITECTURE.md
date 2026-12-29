# AirOS v0.2 Architecture Deep Dive

This guide walks through how AirOS transitions from raw BIOS boot code to a **4 KiB paged, multi-privilege (Ring 0 / Ring 3), preemptively scheduled, persistent 64-bit OS** split cleanly across **Assembly**, **C**, and **Rust**.

## 1. Boot & Initialization Flow

```text
  BIOS / VM Firmware
         │  loads LBA 0 (512 B) to 0x7C00, checks magic 0xAA55
         ▼
  [ASM] boot/stage1.asm  (16-bit Real Mode)
         │  loads LBA 1..8 (4 KiB) to 0x7E00 via int 0x13 AH=0x42
         ▼
  [ASM] boot/stage2.asm  (16-bit → 32-bit → 64-bit)
         │  A20 gate → BIOS E820 map → load kernel to 0x10000 → PM32 copy to 0x100000
         │  → CPUID Long Mode check → temp 2 MiB identity paging → enter 64-bit Long Mode
         ▼
  [ASM] kernel/arch/entry.asm  (_start @ 0x100000)
         │  64 KiB .bss stack → zero .bss → call kmain(BootInfo*)
         ▼
  [ C ] kernel/kmain.c
         │  1. Copy BootInfo + E820 into .bss (before unmapping page 0!)
         │  2. COM1 serial + VGA 80×25 text mode
         │  3. 64-bit GDT + TSS (Ring 0 + Ring 3 selectors + trap stack)
         │  4. IDT + 8259 PIC remap (IRQs 0..15 → vectors 32..47)
         │  5. PIT (100 Hz), PS/2 KBD (IRQ1), COM1 RX (IRQ4)
         │  6. PMM (E820 bitmap) + 4 MiB IRQ-safe free-list heap
         │  7. 4 KiB VMM (replaces Stage 2 paging, leaves page 0 UNMAPPED!)
         │  8. `syscall`/`sysret` MSRs + Preemptive Scheduler + ATA PIO Disk
         │  9. Enable interrupts (`sti`) → call rust_kernel_main()
         ▼
  [RUST] rust_kernel/src/lib.rs
         │  #[global_allocator] → C kmalloc/kfree | #[panic_handler] | RamFs | `air> ` shell
         ▼
  Interactive OS Loop (sleeps with `hlt`, wakes on IRQ0/IRQ1/IRQ4)
```

## 2. Virtual & Physical Memory Map

| Address Range | Mapping | Privilege | Contents |
| --- | --- | --- | --- |
| `0x0000_0000 – 0x0000_0FFF` | **UNMAPPED** | — | Null-pointer guard page (`nullpf` triggers `#PF`, `CR2 = 0x0`) |
| `0x0000_1000 – 0x0000_7BFF` | 4 KiB identity | Ring 0 | Low memory & bootloader page tables |
| `0x0000_7C00 – 0x0000_7DFF` | 4 KiB identity | Ring 0 | Stage 1 MBR boot sector (`hex 0x7dfe 2` → `55 aa`) |
| `0x000B_8000 – 0x000B_8FFF` | 4 KiB identity | Ring 0 | VGA 80×25 text buffer |
| `0x0010_0000 – _kernel_end` | 4 KiB identity | Ring 0 | AirOS kernel (`.text.boot`, `.text`, `.rodata`, `.data`, `.bss`) |
| `0x0020_0000 – 0x005F_FFFF` | 4 KiB identity | Ring 0 | 4 MiB IRQ-safe kernel heap (shared by C & Rust) |
| `0x0060_0000 – 0x07FF_FFFF` | 4 KiB identity | Ring 0 | PMM free frames & VMM page-table pages (67 frames) |
| `0x4000_0000 – 0x4000_0FFF` | 4 KiB `P\|U` | **Ring 3** | User code page (under `PDPT[1]`, isolated from kernel!) |
| `0x4000_1000 – 0x4000_1FFF` | **UNMAPPED** | — | User stack guard page |
| `0x4000_2000 – 0x4000_2FFF` | 4 KiB `P\|W\|U` | **Ring 3** | User stack page (grows down from `0x4000_3000`) |
| `0x1_0000_0000` (4 GiB) | Dynamic (demo) | Ring 0 | Mapped/verified/unmapped live by `vmap` |

Because `PDPT[0]` (`0–1 GiB`) has `U/S = 0` and `PDPT[1]` (`1–2 GiB`) has `U/S = 1`, Ring 3 code physically cannot touch kernel memory, VGA, or page tables. Running `userfault` proves the CPU hardware enforces this boundary (`#PF: Protection violation | Read | User mode (Ring 3)`).

## 3. GDT, TSS & `syscall`/`sysret`

Selector order in `kernel/gdt.c` matches the hardware `SYSRET` contract (`IA32_STAR`):

| Selector | Descriptor | Notes |
| --- | --- | --- |
| `0x00` | Null | Required by x86 |
| `0x08` | Kernel Code (Ring 0, L=1) | `STAR[47:32] = 0x08` → `CS = 0x08`, `SS = 0x10` |
| `0x10` | Kernel Data (Ring 0) | Kernel stack & data |
| `0x18` | User Data (Ring 3, DPL=3) | `STAR[63:48] = 0x10` → `SS = 0x1B` (`0x18 \| 3`) |
| `0x20` | User Code (Ring 3, L=1) | `CS = 0x23` (`0x20 \| 3`) |
| `0x28` | 64-bit TSS (16 bytes) | `rsp0` provides the Ring 0 trap stack for interrupts from Ring 3 |

Syscalls implemented in `kernel/syscall.c` (`RAX` = number, `RDI`/`RSI`/`RDX` = args):
- `0`: `SYS_WRITE(ptr, len)` — validates user pointer bounds before printing
- `1`: `SYS_GETPID()` — returns current task PID
- `2`: `SYS_TICKS()` — returns PIT uptime ticks
- `3`: `SYS_SLEEP_MS(ms)` — sleeps via kernel timer
- `4`: `SYS_EXIT(code)` — cleanly returns from Ring 3 back to the kernel shell

## 4. Preemptive Round-Robin Scheduler

- Up to **16 Task Control Blocks** (`kernel/sched.c`), each with its own **16 KiB** heap-allocated stack.
- **IRQ0 (PIT @ 100 Hz)** calls `pic_send_eoi(0)` **before** calling `sched_on_tick()` so timer interrupts stay alive across context switches.
- Every **5 ticks (50 ms quantum)**, the scheduler wakes expired `SLEEPING` tasks and switches to the next `READY` task via `context_switch()`.
- `kmalloc`/`kfree` and `pmm_alloc_frame`/`pmm_free_frame` use `irq_save()`/`irq_restore()`, and ATA/Ring 3 paths use `sched_preempt_disable()`/`sched_preempt_enable()`.

## 5. Persistent DiskFS Layout (ATA PIO LBA28)

Inside the 2 MiB `build/airos.img`:

| LBA Range | Size | Contents |
| --- | --- | --- |
| `0` | 512 B | Stage 1 MBR bootloader |
| `1..8` | 4 KiB | Stage 2 bootloader |
| `9..~250` | ~66 KiB | Kernel binary |
| `2048` | 512 B | DiskFS Superblock (`magic = "AFDS"`, version `1`) |
| `2049` | 512 B | 16 file directory entries (`name[24]`, `size`, `used`) |
| `2056..2183` | 64 KiB | 16 file data slots (8 sectors = 4 KiB each) |

Every write ends with ATA `CACHE FLUSH` (`0xE7`) so files saved via `disksave` survive VM power-offs and reboots (verified automatically by `tests/smoke_test.py`!).

## 6. Suggested Experiments

1. **Watch preemptive scheduling live**: run `spawn a`, `spawn b`, `ps`, `sleep 500`, `ps` — watch `TICKS`, `SWITCHES`, and `COUNTER` advance on both tasks while the shell stays responsive.
2. **Test real virtual memory**: run `vmap` to watch a brand new 4 GiB virtual address map to a real physical frame below 128 MiB.
3. **Test hardware privilege isolation**: run `user` (succeeds via `syscall`), then `userfault` (CPU `#PF` stops Ring 3 from reading `0x00100000`).
4. **Prove disk persistence**: run `disksave hello.txt saved!`, `halt`, boot QEMU again, and run `diskcat hello.txt`.
5. **Inspect your virtual hardware**: run `lspci` and `date`.
