//! Interactive AirOS shell (`air> `) written in safe `#![no_std]` Rust.

use alloc::string::String;
use alloc::vec;
use alloc::vec::Vec;

use crate::ffi::{self, Color};
use crate::fs::RamFs;
use crate::{print, println};

const MAX_LINE: usize = 128;
const MAX_HISTORY: usize = 16;

pub fn run() -> ! {
    let mut fs = RamFs::new_with_defaults();
    let mut history: Vec<String> = Vec::new();
    let mut fg_color = Color::LightGray;
    let mut bg_color = Color::Black;

    ffi::set_color(Color::Yellow, bg_color);
    println!("Welcome to AirOS! Type 'help' to explore the kernel.");
    ffi::set_color(fg_color, bg_color);

    loop {
        print_prompt(fg_color, bg_color);
        let line = read_line(&history);
        let trimmed = line.trim();
        if trimmed.is_empty() {
            continue;
        }

        if history.last().map(|s| s.as_str()) != Some(trimmed) {
            if history.len() >= MAX_HISTORY {
                history.remove(0);
            }
            history.push(String::from(trimmed));
        }

        execute(trimmed, &mut fs, &mut fg_color, &mut bg_color);
    }
}

fn print_prompt(fg: Color, bg: Color) {
    ffi::set_color(Color::LightGreen, bg);
    print!("air");
    ffi::set_color(Color::LightCyan, bg);
    print!("> ");
    ffi::set_color(fg, bg);
}

fn erase_chars(n: usize) {
    for _ in 0..n {
        print!("\x08");
    }
}

fn read_line(history: &[String]) -> String {
    let mut buf = String::with_capacity(MAX_LINE);
    let mut hist_idx: Option<usize> = None;

    loop {
        let key = ffi::read_key_blocking();
        match key {
            b'\n' | b'\r' => {
                println!();
                return buf;
            }
            0x08 => {
                // Backspace
                if buf.pop().is_some() {
                    print!("\x08");
                }
            }
            ffi::KEY_UP => {
                if history.is_empty() {
                    continue;
                }
                let next_idx = match hist_idx {
                    None => history.len() - 1,
                    Some(0) => 0,
                    Some(i) => i - 1,
                };
                hist_idx = Some(next_idx);
                erase_chars(buf.len());
                buf.clear();
                buf.push_str(&history[next_idx]);
                print!("{}", buf);
            }
            ffi::KEY_DOWN => {
                if let Some(i) = hist_idx {
                    erase_chars(buf.len());
                    buf.clear();
                    if i + 1 < history.len() {
                        hist_idx = Some(i + 1);
                        buf.push_str(&history[i + 1]);
                        print!("{}", buf);
                    } else {
                        hist_idx = None;
                    }
                }
            }
            0x20..=0x7E => {
                if buf.len() < MAX_LINE {
                    let ch = key as char;
                    buf.push(ch);
                    print!("{}", ch);
                }
            }
            _ => {}
        }
    }
}

fn execute(line: &str, fs: &mut RamFs, fg: &mut Color, bg: &mut Color) {
    let (cmd, rest) = match line.find(' ') {
        Some(idx) => (&line[..idx], line[idx + 1..].trim()),
        None => (line, ""),
    };

    match cmd {
        "help" => cmd_help(),
        "about" => cmd_about(),
        "uname" => println!("AirOS 0.1.0 x86_64 (BIOS -> Long Mode, ASM + C + Rust)"),
        "clear" => ffi::clear(),
        "echo" => println!("{}", rest),
        "color" => cmd_color(rest, fg, bg),
        "uptime" => cmd_uptime(),
        "mem" => cmd_mem(),
        "cpu" => cmd_cpu(),
        "tasks" => ffi::run_tasks_demo(),
        "ls" => cmd_ls(fs),
        "cat" => cmd_cat(fs, rest),
        "touch" => cmd_touch(fs, rest),
        "write" => cmd_write(fs, rest),
        "rm" => cmd_rm(fs, rest),
        "hex" => cmd_hex(rest),
        "alloc" => cmd_alloc(rest),
        "panic" => panic!("User-triggered Rust kernel panic test!"),
        "div0" => {
            println!("Triggering CPU #DE Divide-by-Zero exception...");
            ffi::trigger_div0();
        }
        "reboot" => {
            println!("Rebooting...");
            ffi::reboot();
        }
        "halt" => {
            println!("Shutting down AirOS. Goodbye!");
            ffi::halt();
        }
        _ => {
            ffi::set_color(Color::LightRed, *bg);
            print!("Unknown command: '{}' ", cmd);
            ffi::set_color(*fg, *bg);
            println!("(type 'help')");
        }
    }
}

fn cmd_help() {
    println!("AirOS Commands:");
    println!("  help                Show this help message");
    println!("  about               Explain the Assembly / C / Rust architecture");
    println!("  uname               Print kernel version and architecture");
    println!("  clear               Clear the VGA screen");
    println!("  echo <text>         Print text back");
    println!("  color <fg> <bg>     Change text colors (e.g. color yellow black)");
    println!("  uptime              Show PIT timer ticks and uptime");
    println!("  mem                 Show PMM frames, kernel heap, and BIOS E820 map");
    println!("  cpu                 Show CPUID vendor, brand, and key features");
    println!("  tasks               Run cooperative Assembly context_switch() demo");
    println!("  ls                  List files in RAMFS");
    println!("  cat <file>          Print a file from RAMFS");
    println!("  touch <file>        Create an empty file in RAMFS");
    println!("  write <file> <txt>  Create/overwrite a file in RAMFS");
    println!("  rm <file>           Delete a file from RAMFS");
    println!("  hex <addr> [len]    Hexdump raw physical memory (e.g. hex 0x7c00 32)");
    println!("  alloc <bytes>       Test Rust Vec allocation on the C kernel heap");
    println!("  div0                Trigger CPU #DE exception (ASM ISR -> C handler)");
    println!("  panic               Trigger Rust #[panic_handler]");
    println!("  reboot | halt       Reboot or power off the VM");
}

fn cmd_about() {
    println!("How AirOS splits work across 3 languages:");
    println!("  [ASM ] boot/stage1.asm, stage2.asm, kernel/arch/*.asm");
    println!("         16->32->64-bit transition, A20, E820, paging, ISRs, context_switch");
    println!("  [ C  ] kernel/*.c");
    println!("         VGA, COM1 serial, IDT/PIC, PIT timer, PS/2 kbd, PMM, free-list heap");
    println!("  [RUST] rust_kernel/src/*.rs (#![no_std] + alloc)");
    println!("         GlobalAlloc bridge, panic handler, RAMFS, this interactive shell");
}

fn cmd_color(args: &str, fg: &mut Color, bg: &mut Color) {
    let mut parts = args.split_whitespace();
    let Some(fg_name) = parts.next() else {
        println!("Usage: color <fg> [bg]");
        println!("Colors: black blue green cyan red magenta brown gray darkgray");
        println!("        lightblue lightgreen lightcyan lightred pink yellow white");
        return;
    };
    let Some(new_fg) = Color::from_name(fg_name) else {
        println!("Unknown foreground color: {}", fg_name);
        return;
    };
    let new_bg = match parts.next() {
        Some(bg_name) => match Color::from_name(bg_name) {
            Some(c) => c,
            None => {
                println!("Unknown background color: {}", bg_name);
                return;
            }
        },
        None => *bg,
    };
    *fg = new_fg;
    *bg = new_bg;
    ffi::set_color(*fg, *bg);
    println!("Color updated.");
}

fn cmd_uptime() {
    let t = ffi::ticks();
    let secs = t / 100;
    let tenths = (t % 100) / 10;
    println!("Uptime: {}.{}s ({} PIT ticks @ 100 Hz)", secs, tenths, t);
}

fn cmd_mem() {
    let m = ffi::mem_stats();
    let k_start = m.kernel_start;
    let k_end = m.kernel_end;
    let p_used = m.phys_used;
    let p_total = m.phys_total;
    let p_free = m.phys_free;
    let f_used = m.frames_used;
    let f_total = m.frames_total;
    let h_used = m.heap_used;
    let h_total = m.heap_total;
    let h_free = m.heap_free;
    let h_allocs = m.heap_allocs;

    println!("Kernel image : 0x{:08x} - 0x{:08x} ({} KiB)",
             k_start, k_end, (k_end - k_start) / 1024);
    println!("PMM (4 KiB)  : {} / {} frames used ({} MiB free / {} MiB managed)",
             f_used, f_total, p_free / (1024 * 1024), p_total / (1024 * 1024));
    println!("PMM used     : {} KiB", p_used / 1024);
    println!("Kernel heap  : {} / {} bytes used ({} KiB free, {} live allocs)",
             h_used, h_total, h_free / 1024, h_allocs);

    let count = ffi::e820_count();
    println!("BIOS E820 map ({} entries):", count);
    for i in 0..count {
        if let Some(e) = ffi::e820_entry(i) {
            let base = e.base;
            let len = e.length;
            let rtype = e.region_type;
            let label = match rtype {
                1 => "Usable RAM",
                2 => "Reserved",
                3 => "ACPI Reclaim",
                4 => "ACPI NVS",
                5 => "Bad Memory",
                _ => "Other",
            };
            println!("  [{:2}] 0x{:012x} len 0x{:010x} ({:4} MiB)  {}",
                     i, base, len, len / (1024 * 1024), label);
        }
    }
}

fn cmd_cpu() {
    let [_, ebx, ecx, edx] = ffi::cpuid(0, 0);
    let mut vendor = [0u8; 12];
    vendor[0..4].copy_from_slice(&ebx.to_le_bytes());
    vendor[4..8].copy_from_slice(&edx.to_le_bytes());
    vendor[8..12].copy_from_slice(&ecx.to_le_bytes());
    let vendor_str = core::str::from_utf8(&vendor).unwrap_or("unknown");

    let [_, _, feat_ecx, feat_edx] = ffi::cpuid(1, 0);
    let [max_ext, _, _, _] = ffi::cpuid(0x8000_0000, 0);

    let mut brand = [0u8; 48];
    let brand_str = if max_ext >= 0x8000_0004 {
        for i in 0..3u32 {
            let regs = ffi::cpuid(0x8000_0002 + i, 0);
            let off = (i as usize) * 16;
            brand[off..off + 4].copy_from_slice(&regs[0].to_le_bytes());
            brand[off + 4..off + 8].copy_from_slice(&regs[1].to_le_bytes());
            brand[off + 8..off + 12].copy_from_slice(&regs[2].to_le_bytes());
            brand[off + 12..off + 16].copy_from_slice(&regs[3].to_le_bytes());
        }
        core::str::from_utf8(&brand).unwrap_or("").trim_matches(|c| c == '\0' || c == ' ')
    } else {
        "(no brand string)"
    };

    let lm = if max_ext >= 0x8000_0001 {
        (ffi::cpuid(0x8000_0001, 0)[3] & (1 << 29)) != 0
    } else {
        false
    };

    println!("Vendor  : {}", vendor_str);
    println!("Brand   : {}", brand_str);
    print!("Features:");
    if lm { print!(" LM(64-bit)"); }
    if (feat_edx & (1 << 0)) != 0 { print!(" FPU"); }
    if (feat_edx & (1 << 6)) != 0 { print!(" PAE"); }
    if (feat_edx & (1 << 9)) != 0 { print!(" APIC"); }
    if (feat_edx & (1 << 25)) != 0 { print!(" SSE"); }
    if (feat_edx & (1 << 26)) != 0 { print!(" SSE2"); }
    if (feat_ecx & (1 << 0)) != 0 { print!(" SSE3"); }
    if (feat_ecx & (1 << 25)) != 0 { print!(" AES"); }
    if (feat_ecx & (1 << 31)) != 0 { print!(" Hypervisor"); }
    println!();
}

fn cmd_ls(fs: &RamFs) {
    let files = fs.list();
    if files.is_empty() {
        println!("(empty)");
        return;
    }
    for f in files {
        println!("  {:6} B  {}", f.content.len(), f.name);
    }
}

fn cmd_cat(fs: &RamFs, name: &str) {
    if name.is_empty() {
        println!("Usage: cat <file>");
        return;
    }
    match fs.read(name) {
        Some(content) => println!("{}", content),
        None => println!("File not found: {}", name),
    }
}

fn cmd_touch(fs: &mut RamFs, name: &str) {
    if name.is_empty() {
        println!("Usage: touch <file>");
        return;
    }
    if fs.touch(name) {
        println!("Created '{}'.", name);
    } else {
        println!("'{}' already exists.", name);
    }
}

fn cmd_write(fs: &mut RamFs, args: &str) {
    let (name, data) = match args.find(' ') {
        Some(idx) => (&args[..idx], &args[idx + 1..]),
        None => {
            println!("Usage: write <file> <text>");
            return;
        }
    };
    fs.write(name, data);
    println!("Wrote {} bytes to '{}'.", data.len(), name);
}

fn cmd_rm(fs: &mut RamFs, name: &str) {
    if name.is_empty() {
        println!("Usage: rm <file>");
        return;
    }
    if fs.remove(name) {
        println!("Removed '{}'.", name);
    } else {
        println!("File not found: {}", name);
    }
}

fn parse_num(s: &str) -> Option<u64> {
    let s = s.trim();
    if let Some(hex) = s.strip_prefix("0x").or_else(|| s.strip_prefix("0X")) {
        u64::from_str_radix(hex, 16).ok()
    } else {
        s.parse::<u64>().ok()
    }
}

fn cmd_hex(args: &str) {
    let mut parts = args.split_whitespace();
    let Some(addr_str) = parts.next() else {
        println!("Usage: hex <addr> [bytes]  (e.g. hex 0x7c00 32)");
        return;
    };
    let Some(addr) = parse_num(addr_str) else {
        println!("Invalid address: {}", addr_str);
        return;
    };
    let len = parts
        .next()
        .and_then(parse_num)
        .unwrap_or(64)
        .min(256) as usize;

    // Only allow inspecting our identity-mapped 128 MiB region
    const MAX_MAPPED: u64 = 128 * 1024 * 1024;
    if addr.saturating_add(len as u64) > MAX_MAPPED {
        println!("Address out of identity-mapped 128 MiB range.");
        return;
    }

    let ptr = addr as *const u8;
    for off in (0..len).step_by(16) {
        print!("0x{:08x}: ", addr + off as u64);
        let row = (len - off).min(16);
        for i in 0..16 {
            if i < row {
                let b = unsafe { core::ptr::read_volatile(ptr.add(off + i)) };
                print!("{:02x} ", b);
            } else {
                print!("   ");
            }
        }
        print!(" |");
        for i in 0..row {
            let b = unsafe { core::ptr::read_volatile(ptr.add(off + i)) };
            let ch = if (0x20..=0x7E).contains(&b) { b as char } else { '.' };
            print!("{}", ch);
        }
        println!("|");
    }
}

fn cmd_alloc(args: &str) {
    let size = parse_num(args).unwrap_or(64).clamp(1, 65536) as usize;
    let before = ffi::mem_stats().heap_used;
    let mut v: Vec<u8> = vec![0xA5; size];
    let after = ffi::mem_stats().heap_used;
    let ptr = v.as_ptr() as usize;
    v[0] = 0x5A;
    println!("Allocated Vec<u8> ({} B) at heap addr 0x{:08x}", size, ptr);
    println!("Heap used: {} -> {} bytes (delta +{} B)", before, after, after.saturating_sub(before));
    drop(v);
    let freed = ffi::mem_stats().heap_used;
    println!("After drop(): heap used = {} bytes", freed);
}
