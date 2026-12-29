# AirOS Architecture Deep Dive

This guide walks through exactly what happens from power-on to the `air> ` shell prompt, and highlights how **Assembly**, **C**, and **Rust** communicate inside one flat binary.

## 1. Boot Flow (Power-On → `air> `)

```text
  BIOS / VM Firmware
         │  loads LBA 0 (512 B) to 0x7C00, checks magic 0xAA55
         ▼
  [ASM] boot/stage1.asm  (16-bit Real Mode)
         │  loads LBA 1..8 (4 KiB) to 0x7E00 via int 0x13 AH=0x42
         ▼
  [ASM] boot/stage2.asm  (16-bit → 32-bit → 64-bit)
         │  1. Enables A20 line (access memory above 1 MiB)
         │  2. Calls BIOS E820 (saves memory map at 0x0600)
         │  3. Loads kernel from LBA 9 to bounce buffer 0x10000
         │  4. Writes BootInfo struct at 0x0500
         │  5. Loads 32-bit GDT, sets CR0.PE → 32-bit Protected Mode
         │  6. Copies kernel from 0x10000 → 0x100000 (1 MiB)
         │  7. Checks CPUID for 64-bit Long Mode
         │  8. Builds 4-level paging (PML4→PDPT→PD, 64×2 MiB = 128 MiB)
         │  9. Sets CR4.PAE, EFER.LME, CR0.PG, loads 64-bit GDT
         │ 10. Far-jumps to 64-bit Long Mode, sets RDI=0x0500
         ▼
  [ASM] kernel/arch/entry.asm  (_start @ 0x100000)
         │  sets RSP = 64 KiB .bss stack, zeroes .bss, calls kmain(RDI)
         ▼
  [ C ] kernel/kmain.c  (kmain)
         │  initializes COM1 serial, VGA, IDT/PIC, PIT (100 Hz),
         │  PS/2 keyboard, PMM bitmap, 4 MiB kernel heap, then `sti`
         ▼
  [RUST] rust_kernel/src/lib.rs  (rust_kernel_main)
         │  boots RamFs & interactive `air> ` shell (using C's heap!)
         ▼
  Interactive OS Loop (waits with `hlt`, wakes on IRQ0/IRQ1!)
```

## 2. Physical Memory Map

Everything in `0x0000_0000 – 0x07FF_FFFF` (**128 MiB**) is identity-mapped (virtual address = physical address) using 2 MiB huge pages to keep the page tables easy to read:

| Physical Address | Size | Contents |
| --- | --- | --- |
| `0x0000_0000` | 1.25 KiB | BIOS IVT & BDA (untouched) |
| `0x0000_0500` | 24 B | `BootInfo` struct (`magic="AIRO"`, E820 ptr/count, kernel sectors) |
| `0x0000_0600` | up to 1.5 KiB | BIOS E820 memory map entries (24 B each) |
| `0x0000_1000` | 4 KiB | `PML4` (Page Map Level 4) |
| `0x0000_2000` | 4 KiB | `PDPT` (Page Directory Pointer Table) |
| `0x0000_3000` | 4 KiB | `PD` (64 × 2 MiB identity-mapped entries) |
| `0x0000_7C00` | 512 B | Stage 1 MBR bootloader (try `hex 0x7dfe 2` → `55 aa`!) |
| `0x0000_7E00` | 4 KiB | Stage 2 bootloader |
| `0x0001_0000` | temp | Real-mode disk bounce buffer (copied to 1 MiB in PM32) |
| `0x000B_8000` | 4 KiB | VGA 80×25 text buffer (try `hex 0xb8000 32`!) |
| `0x0010_0000` | ~50–100 KiB | AirOS kernel (`.text.boot`, `.text`, `.rodata`, `.data`, `.bss`) |
| `0x0020_0000` | 4 MiB | Kernel heap (free-list allocator shared by C & Rust) |
| `0x0060_0000+` | ~122 MiB | Free 4 KiB physical frames managed by `pmm.c` |

## 3. How Assembly, C, and Rust Call Each Other

All three compilers emit **System V AMD64 ABI** object code:
- Integer/pointer arguments pass in `RDI`, `RSI`, `RDX`, `RCX`, `R8`, `R9`.
- Return values come back in `RAX`.
- `RBX`, `RBP`, `R12–R15` are callee-saved (which is literally all `context_switch` in `kernel/arch/context.asm` needs to save and restore!).
- The **red zone** is disabled (`-mno-red-zone` in Clang, default in `x86_64-unknown-none` Rust) so hardware interrupts never overwrite local variables below `RSP`.
- SSE/MMX are disabled so interrupt stubs don't need to save/restore XMM registers.

Because all three compile to compatible ELF64 object files, `ld.lld` links them together into a single executable using `linker.ld`.

## 4. Interrupts & Hardware I/O

1. **8259 PIC Remapping (`kernel/idt.c`)**: Legacy PC hardware maps IRQ0–7 to vectors 8–15, colliding with CPU exceptions like Double Fault (`#DF`, vector 8). AirOS remaps IRQs to vectors `32–47`.
2. **Interrupt Stubs (`kernel/arch/interrupts.asm`)**: Every vector jumps to a tiny stub that normalizes the error code, saves all 15 GPRs into `struct InterruptFrame`, calls C's `interrupt_dispatch()`, restores registers, and executes `iretq`.
3. **PIT Timer (`kernel/pit.c`)**: Divides 1.193182 MHz down to `100 Hz` (every 10 ms) on IRQ0.
4. **PS/2 Keyboard (`kernel/keyboard.c`)**: Reads Scancode Set 1 from port `0x60` on IRQ1 and pushes ASCII/arrow keys into a ring buffer.
5. **Idle Loop**: The Rust shell calls `k_idle_hlt()` (`hlt`) while waiting for input, so the VM CPU sleeps instead of spinning at 100%.

## 5. Suggested Learning Experiments

1. **Read the MBR live**: Run `hex 0x7c00 512` or `hex 0x7dfe 2` in the shell to see the exact `55 aa` boot signature that started the OS.
2. **Watch memory grow**: Run `mem`, then `write test.txt hello world`, then `mem` again — watch Rust's `RamFs` allocate from C's free-list heap.
3. **Watch a stack switch**: Run `tasks` and compare the `RSP` addresses printed by Task A and Task B — each task has its own private 8 KiB stack!
4. **Break things safely**: Run `div0` to trigger a hardware CPU exception (`#DE`) caught by Assembly and dumped by C. Run `panic` to catch a Rust panic in `#[panic_handler]`.
5. **Extend it**: Try adding a new shell command in `rust_kernel/src/shell.rs`, or add a real RTC clock driver (`0x70`/`0x71`) in C and expose it to Rust via `ffi.rs`!
