# AirOS — Educational 64-bit OS (Assembly + C + Rust)

AirOS is a minimal, readable **64-bit x86_64 operating system** designed to show how real OS layers fit together — from the first BIOS instruction at `0x7C00` all the way to an interactive Rust shell with its own in-memory filesystem.

## Why 3 Languages?

Every language is used where it genuinely shines in real-world OS development:

| Layer | Files | Responsibility |
| --- | --- | --- |
| **Assembly** (NASM) | `boot/stage1.asm`, `boot/stage2.asm`, `kernel/arch/*.asm` | MBR boot sector, 16-bit Real → 32-bit Protected → 64-bit Long Mode switch, A20 gate, BIOS E820 memory detection, 4-level paging, ISR/IRQ stubs (`iretq`), `context_switch()` |
| **C** (Clang, freestanding) | `kernel/*.c`, `kernel/include/*.h` | VGA text driver (`0xB8000`), COM1 serial UART (`0x3F8`), 64-bit IDT & 8259 PIC remapping, PIT timer (`100 Hz`), PS/2 keyboard driver, bitmap PMM, free-list heap (`kmalloc`/`kfree`), cooperative task demo |
| **Rust** (`#![no_std]` + `alloc`) | `rust_kernel/src/*.rs` | Safe FFI bridge, `#[global_allocator]` wired to C's heap, `#[panic_handler]`, in-memory `RamFs`, interactive `air> ` shell |

## Project Layout

```text
airos/
├── boot/
│   ├── stage1.asm          # 512-byte MBR boot sector (loads Stage 2 via LBA)
│   └── stage2.asm          # A20, E820, loads kernel, GDT, paging, enters 64-bit Long Mode
├── kernel/
│   ├── arch/
│   │   ├── entry.asm       # _start @ 0x100000: sets stack, clears .bss, calls kmain
│   │   ├── interrupts.asm  # ISR 0..31 & IRQ 32..47 stubs + CPU helpers (lidt, cpuid, cr2)
│   │   └── context.asm     # Cooperative context_switch(old_rsp, new_rsp)
│   ├── include/            # Shared types, port I/O, BootInfo, kernel headers
│   ├── kmain.c             # Init sequence & C<->Rust FFI exports
│   ├── vga.c               # 80x25 VGA driver + kprintf (writes to VGA & COM1)
│   ├── serial.c            # COM1 16550 UART (115200 8N1)
│   ├── idt.c               # IDT + 8259 PIC remapping + exception register dump
│   ├── pit.c               # 8253/8254 PIT timer (IRQ0 @ 100 Hz)
│   ├── keyboard.c          # PS/2 keyboard Scancode Set 1 + ring buffer (IRQ1)
│   ├── pmm.c               # 4 KiB frame bitmap allocator seeded from BIOS E820
│   ├── heap.c              # First-fit coalescing heap backing C & Rust alloc
│   ├── tasks.c             # Two-task cooperative multitasking demo
│   └── string.c            # Freestanding memcpy/memmove/memset/memcmp/strlen
├── rust_kernel/
│   ├── Cargo.toml          # staticlib, no external crates
│   └── src/
│       ├── lib.rs          # #[global_allocator], #[panic_handler], rust_kernel_main()
│       ├── ffi.rs          # Safe Rust wrappers around C/ASM functions
│       ├── fs.rs           # In-memory RAMFS (Vec/String on kernel heap)
│       └── shell.rs        # Interactive shell with history & inspection commands
├── docs/
│   └── ARCHITECTURE.md     # Deep-dive boot flow, memory map, ABI & learning exercises
├── linker.ld               # Links ASM + C + Rust at physical 0x100000
├── build.py                # Cross-platform builder & QEMU/VM image exporter
└── run.bat                 # One-click Windows build + boot launcher
```

## Quick Start (Build & Run in QEMU)

Prerequisites: **Python 3**, **NASM**, **LLVM (clang + lld)**, **Rust** (with `rustup target add x86_64-unknown-none`), and **QEMU**.

```bash
# Build build/airos.img only
python build.py

# Build and launch QEMU (VGA window + COM1 serial mirrored to terminal)
python build.py --run

# Headless serial-only mode (great for debugging; exit QEMU with Ctrl-A then X)
python build.py --headless
```

On Windows you can also double-click `run.bat`.

## Deploying in Other VMs

### VirtualBox
```bash
python build.py --vdi
```
Create a new VM: **Type: Other**, **Version: Other/Unknown (64-bit)**, **RAM: 128 MB**, **Boot Mode: Legacy BIOS** (default — EFI disabled), and attach `build/airos.vdi` as the hard disk.

### VMware
```bash
python build.py --vmdk
```
Create a new VM (**Other 64-bit**, BIOS firmware, 128 MB RAM) and use `build/airos.vmdk` as an existing IDE/SATA virtual disk.

## Exploring the Kernel (Shell Commands)

Once booted to the `air> ` prompt, try these commands:

- `help` — list all commands
- `about` — summary of Assembly / C / Rust responsibilities
- `mem` — live kernel image bounds, 4 KiB PMM frame stats, heap stats, and BIOS E820 map
- `cpu` — CPUID vendor, brand string, and hardware feature flags
- `tasks` — runs two kernel threads swapping real stacks via `context_switch()` in Assembly
- `hex 0x7c00 32` — inspect Stage 1's MBR machine code live in RAM (try `hex 0x7dfe 2` to see `55 aa`!)
- `hex 0xb8000 32` — inspect the VGA text buffer bytes directly
- `alloc 256` — allocate a Rust `Vec<u8>` on the C heap, inspect its address & delta, and free it
- `ls`, `cat README.txt`, `write note.txt hello`, `rm note.txt` — manipulate files in RAMFS
- `color lightgreen black` — change VGA colors
- `uptime` — check 100 Hz PIT timer ticks
- `div0` — trigger a CPU Divide-by-Zero (`#DE`) exception and see the Assembly ISR → C register dump
- `panic` — trigger Rust's `#[panic_handler]`
- `reboot` / `halt` — reset or power off the VM

Use **Up/Down arrows** for command history and **Backspace** to edit lines. Both the **VM keyboard** and **COM1 serial console** work!

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for a step-by-step walkthrough of how the CPU boots and hands control between Assembly, C, and Rust.
