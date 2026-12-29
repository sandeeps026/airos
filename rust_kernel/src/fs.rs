//! Tiny in-memory RAM filesystem (RAMFS) written in safe Rust using `alloc`.
//!
//! Because `#[global_allocator]` routes directly to C's `kmalloc`/`kfree`,
//! every `Vec` and `String` stored here lives on the bare-metal kernel heap!

use alloc::string::String;
use alloc::vec::Vec;

pub struct FileEntry {
    pub name: String,
    pub content: String,
}

pub struct RamFs {
    files: Vec<FileEntry>,
}

impl RamFs {
    pub fn new_with_defaults() -> Self {
        let mut fs = Self { files: Vec::new() };
        fs.write(
            "README.txt",
            "Welcome to AirOS!\n\
             This is a 64-bit x86_64 teaching OS written in:\n\
             - Assembly (boot/ + kernel/arch/): bootloader, paging, ISRs, context switch\n\
             - C (kernel/): VGA, serial, IDT/PIC, PIT timer, keyboard, PMM, heap\n\
             - Rust (rust_kernel/): safe allocator bridge, RAMFS, interactive shell\n\
             \n\
             Try: mem, cpu, tasks, hex 0x7c00 32, alloc 128, write note.txt hi!",
        );
        fs.write(
            "memory.txt",
            "Physical Memory Map (identity-mapped 0..128 MiB via 2 MiB huge pages):\n\
             0x0000_0500 : BootInfo struct (passed from Stage 2 ASM -> C kmain)\n\
             0x0000_0600 : BIOS E820 memory map entries\n\
             0x0000_1000 : PML4 page table\n\
             0x0000_2000 : PDPT page table\n\
             0x0000_3000 : PD page table (64 x 2 MiB entries)\n\
             0x0000_7C00 : Stage 1 MBR boot sector (512 bytes, magic 0xAA55)\n\
             0x0000_7E00 : Stage 2 bootloader (4 KiB)\n\
             0x000B_8000 : VGA 80x25 text buffer\n\
             0x0010_0000 : Kernel binary (_start -> C -> Rust)\n\
             0x0020_0000 : Kernel heap (4 MiB, shared by C & Rust!)",
        );
        fs.write(
            "hello.txt",
            "Hello from a Rust String stored on a bare-metal C kernel heap!",
        );
        fs
    }

    pub fn list(&self) -> &[FileEntry] {
        &self.files
    }

    pub fn read(&self, name: &str) -> Option<&str> {
        self.files
            .iter()
            .find(|f| f.name == name)
            .map(|f| f.content.as_str())
    }

    pub fn touch(&mut self, name: &str) -> bool {
        if self.files.iter().any(|f| f.name == name) {
            return false;
        }
        self.files.push(FileEntry {
            name: String::from(name),
            content: String::new(),
        });
        true
    }

    pub fn write(&mut self, name: &str, data: &str) {
        if let Some(f) = self.files.iter_mut().find(|f| f.name == name) {
            f.content.clear();
            f.content.push_str(data);
        } else {
            self.files.push(FileEntry {
                name: String::from(name),
                content: String::from(data),
            });
        }
    }

    pub fn remove(&mut self, name: &str) -> bool {
        if let Some(pos) = self.files.iter().position(|f| f.name == name) {
            self.files.remove(pos);
            true
        } else {
            false
        }
    }
}
