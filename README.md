# AirOS — Educational 64-bit OS (Assembly + C + Rust)

[![Build & Boot Test](https://github.com/sandeeps026/airos/actions/workflows/ci.yml/badge.svg)](https://github.com/sandeeps026/airos/actions/workflows/ci.yml)
![Architecture](https://img.shields.io/badge/arch-x86__64-blue)
![Languages](https://img.shields.io/badge/lang-Assembly%20%7C%20C%20%7C%20Rust-orange)
![License](https://img.shields.io/badge/license-MIT-green)

AirOS v0.2 is a clean, readable **64-bit x86_64 operating system** built to make every core OS concept tangible — from the first BIOS instruction at `0x7C00` to **4 KiB paging, Ring 3 user mode with `syscall`/`sysret`, preemptive multitasking, PCI/RTC hardware discovery, and persistent ATA disk storage**.

## Why 3 Languages?

Every language is used where it genuinely shines in real-world OS development:

| Layer | Files | Responsibility |
| --- | --- | --- |
| **Assembly** (NASM) | `boot/stage1.asm`, `boot/stage2.asm`, `kernel/arch/*.asm` | MBR boot sector, 16-bit Real → 32-bit Protected → 64-bit Long Mode, A20 gate, BIOS E820, GDT/TSS reload, ISR/IRQ stubs (`iretq`), `context_switch()`, Ring 3 trampoline & `syscall`/`sysret` entry |
| **C** (Clang, freestanding) | `kernel/*.c`, `kernel/include/*.h` | VGA text driver (`0xB8000`), COM1 UART (IRQ4), 64-bit IDT & 8259 PIC, PIT timer (`100 Hz`), PS/2 keyboard, bitmap PMM, **4 KiB VMM (NULL guard + user isolation)**, IRQ-safe heap, **preemptive round-robin scheduler**, syscall dispatcher, **CMOS RTC**, **PCI scanner**, **ATA PIO DiskFS** |
| **Rust** (`#![no_std]` + `alloc`) | `rust_kernel/src/*.rs` | Safe FFI bridge, `#[global_allocator]` wired to C's IRQ-safe heap, `#[panic_handler]`, in-memory `RamFs`, interactive `air> ` shell |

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
│   │   ├── context.asm     # context_switch(old_rsp, new_rsp)
│   │   └── usermode.asm    # gdt_flush, enter_ring3, syscall_entry, Ring 3 demo blobs
│   ├── include/            # Shared types, port I/O + IRQ locks, BootInfo, kernel headers
│   ├── kmain.c             # Boot init sequence & C<->Rust FFI exports
│   ├── gdt.c               # 64-bit GDT + TSS (Ring 0 & Ring 3 segments, SYSRET order)
│   ├── vmm.c               # 4-level 4 KiB paging (NULL guard + dynamic 4 GiB mapping)
│   ├── pmm.c               # IRQ-safe 4 KiB frame bitmap allocator (from BIOS E820)
│   ├── heap.c              # IRQ-safe first-fit coalescing heap backing C & Rust alloc
│   ├── syscall.c           # IA32_EFER/STAR/LSTAR/FMASK setup & Ring 3 syscall handler
│   ├── sched.c             # Preemptive round-robin scheduler (50 ms quantum, sleep/kill)
│   ├── idt.c               # IDT + 8259 PIC + decoded #PF / CPU exception register dump
│   ├── pit.c               # 8253/8254 PIT timer (IRQ0 @ 100 Hz)
│   ├── keyboard.c          # PS/2 keyboard Scancode Set 1 + ring buffer (IRQ1)
│   ├── serial.c            # COM1 16550 UART (115200 8N1, IRQ4 RX ring buffer)
│   ├── rtc.c               # CMOS Real-Time Clock driver (0x70/0x71)
│   ├── pci.c               # PCI configuration space bus scanner (0xCF8/0xCFC)
│   ├── ata.c               # ATA PIO LBA28 disk driver + persistent DiskFS (LBA 2048+)
│   ├── vga.c               # 80x25 VGA driver + kprintf (VGA & COM1)
│   └── string.c            # Freestanding memcpy/memmove/memset/memcmp/strlen
├── rust_kernel/
│   ├── Cargo.toml          # staticlib, zero external crates
│   └── src/                # lib.rs, ffi.rs, fs.rs, shell.rs
├── tests/
│   └── smoke_test.py       # 5-suite automated QEMU test (incl. reboot persistence & Ring 3 #PF!)
├── .github/workflows/
│   └── ci.yml              # Builds & smoke-tests AirOS in QEMU on every push/PR
├── docs/ARCHITECTURE.md    # Deep-dive diagrams, memory map, ABI & Ring 3 walkthrough
├── linker.ld               # Links ASM + C + Rust at physical 0x100000
├── build.py                # Cross-platform builder & QEMU/VDI/VMDK exporter
└── run.bat                 # One-click Windows build + boot launcher
```

## Quick Start (Build, Run & Test)

Prerequisites: **Python 3**, **NASM**, **LLVM (clang + lld)**, **Rust** (`rustup target add x86_64-unknown-none`), and **QEMU**.

```bash
# Build build/airos.img (2 MiB bootable disk image)
python build.py

# Build and boot in QEMU (VGA window + COM1 serial mirrored to terminal)
python build.py --run

# Headless serial-only mode (exit QEMU with Ctrl-A then X)
python build.py --headless

# Run the automated 5-suite QEMU verification suite
python tests/smoke_test.py
```

On Windows, double-clicking `run.bat` builds and boots AirOS in QEMU.

## Deploying in Other VMs

```bash
python build.py --vdi   # VirtualBox (Other 64-bit, Legacy BIOS, 128 MB RAM)
python build.py --vmdk  # VMware (Other 64-bit, BIOS firmware, 128 MB RAM)
```

## Shell Commands (`air> `)

| Category | Commands |
| --- | --- |
| **System** | `help`, `about`, `uname`, `date` (CMOS RTC), `lspci`, `cpu`, `uptime`, `sleep <ms>` |
| **Display** | `clear`, `echo <txt>`, `color <fg> [bg]` |
| **Memory & VMM** | `mem`, `vmap` (maps 4 GiB virt → phys 4 KiB frame live), `alloc <bytes>`, `hex <addr> [len]` |
| **Ring 3 User Mode** | `user` (runs CPL=3 code using `syscall`/`sysret`), `userfault` (illegal kernel read → `#PF`) |
| **Preemptive Tasks** | `spawn [name]`, `ps`, `kill <pid>`, `tasks` |
| **In-Memory RAMFS** | `ls`, `cat <f>`, `touch <f>`, `write <f> <txt>`, `rm <f>` |
| **Persistent DiskFS** | `diskls`, `disksave <f> <txt>`, `diskcat <f>`, `diskrm <f>` *(survives VM reboot!)* |
| **Faults & Panic** | `nullpf` (NULL deref `#PF`), `div0` (`#DE`), `panic` (Rust `#[panic_handler]`) |
| **Power** | `reboot`, `halt` |

Use **Up/Down arrows** for command history and **Backspace** to edit lines. Both the **VM keyboard** and **COM1 serial console** work!

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the full boot flow, virtual memory layout, Ring 3 syscall ABI, and learning experiments.
