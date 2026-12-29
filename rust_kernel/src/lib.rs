//! AirOS - Rust Kernel Subsystem (`#![no_std]` + `alloc`)
//!
//! Demonstrates how Rust integrates cleanly with C and Assembly inside a real
//! bare-metal OS kernel:
//!   - `#[global_allocator]` routes `Vec`/`String`/`Box` to C's `kmalloc`/`kfree`.
//!   - `#[panic_handler]` safely reports panics over VGA + COM1 serial and halts.
//!   - `fs` provides an in-memory RAM filesystem (`RamFs`).
//!   - `shell` runs the interactive `air> ` command shell.

#![no_std]

extern crate alloc;

pub mod ffi;
pub mod fs;
pub mod shell;

use core::alloc::{GlobalAlloc, Layout};
use core::panic::PanicInfo;

/// Global allocator backed by the C kernel heap (`kernel/heap.c`).
struct KernelAllocator;

unsafe impl GlobalAlloc for KernelAllocator {
    unsafe fn alloc(&self, layout: Layout) -> *mut u8 {
        ffi::k_alloc(layout.size(), layout.align())
    }

    unsafe fn dealloc(&self, ptr: *mut u8, _layout: Layout) {
        ffi::k_free(ptr);
    }
}

#[global_allocator]
static ALLOCATOR: KernelAllocator = KernelAllocator;

/// Required panic handler for `#![no_std]` binaries.
#[panic_handler]
fn panic(info: &PanicInfo) -> ! {
    ffi::set_color(ffi::Color::White, ffi::Color::Red);
    println!("\n====================================================================");
    println!("  RUST KERNEL PANIC!");
    println!("====================================================================");
    ffi::set_color(ffi::Color::Yellow, ffi::Color::Black);
    if let Some(loc) = info.location() {
        println!("  Location: {}:{}:{}", loc.file(), loc.line(), loc.column());
    }
    println!("  Message : {}", info.message());
    println!("\n  System halted. Reset the VM to reboot.");
    ffi::halt();
}

/// Entry point called by C `kmain()` after hardware initialization.
#[no_mangle]
pub extern "C" fn rust_kernel_main() -> ! {
    shell::run();
}
