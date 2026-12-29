//! Interactive AirOS v0.2 shell (`air> `) written in safe `#![no_std]` Rust.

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
    println!("Welcome to AirOS v0.2! Type 'help' to explore the kernel.");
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
        "uname" => println!("AirOS 0.2.0 x86_64 (4K VMM, Ring 3 Syscalls, Preemptive, ATA DiskFS)"),
        "date" => cmd_date(),
        "lspci" => ffi::pci_list(),
        "clear" => ffi::clear(),
        "echo" => println!("{}", rest),
        "color" => cmd_color(rest, fg, bg),
        "uptime" => cmd_uptime(),
        "sleep" => cmd_sleep(rest),
        "mem" => cmd_mem(),
        "vmap" => ffi::vmm_demo(),
        "cpu" => cmd_cpu(),
        "user" => ffi::usermode_demo(),
        "userfault" => ffi::usermode_fault(),
        "ps" => ffi::sched_ps(),
        "spawn" => cmd_spawn(rest),
        "kill" => cmd_kill(rest),
        "tasks" => ffi::run_tasks_demo(),
        "ls" => cmd_ls(fs),
        "cat" => cmd_cat(fs, rest),
        "touch" => cmd_touch(fs, rest),
        "write" => cmd_write(fs, rest),
        "rm" => cmd_rm(fs, rest),
        "diskls" => ffi::disk_list(),
        "disksave" => cmd_disksave(rest),
        "diskcat" => cmd_diskcat(rest),
        "diskrm" => cmd_diskrm(rest),
        "hex" => cmd_hex(rest),
        "alloc" => cmd_alloc(rest),
        "nullpf" => {
            println!("Dereferencing NULL (0x0) — unmapped guard page -> #PF!");
            ffi::trigger_null_pf();
        }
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
    println!("AirOS v0.2 Commands:");
    println!("  System:    help, about, uname, date, lspci, cpu, uptime, sleep <ms>");
    println!("  Display:   clear, echo <txt>, color <fg> [bg]");
    println!("  Memory:    mem, vmap (4K paging demo), alloc <bytes>, hex <addr> [len]");
    println!("  Ring 3:    user (syscalls from CPL=3), userfault (Ring 3 -> #PF test)");
    println!("  Tasks:     ps, spawn [name], kill <pid>, tasks (worker demo)");
    println!("  RAMFS:     ls, cat <f>, touch <f>, write <f> <txt>, rm <f>");
    println!("  DiskFS:    diskls, disksave <f> <txt>, diskcat <f>, diskrm <f>");
    println!("  Faults:    nullpf (NULL deref #PF), div0 (#DE), panic (Rust panic)");
    println!("  Power:     reboot, halt");
}

fn cmd_about() {
    println!("AirOS v0.2 — 3-Language x86_64 Teaching OS:");
    println!("  [ASM ] boot/stage1.asm, stage2.asm, kernel/arch/*.asm");
    println!("         16->32->64-bit boot, GDT/TSS reload, ISRs, context_switch, Ring 3");
    println!("  [ C  ] kernel/*.c");
    println!("         VGA, COM1(IRQ4), IDT/PIC, PIT, PS/2, PMM, 4K VMM, IRQ-safe heap,");
    println!("         preemptive round-robin scheduler, syscalls, RTC, PCI, ATA DiskFS");
    println!("  [RUST] rust_kernel/src/*.rs (#![no_std] + alloc)");
    println!("         GlobalAlloc bridge, panic handler, RAMFS, interactive shell");
}

fn cmd_date() {
    let t = ffi::rtc_read();
    let year = t.year;
    let month = t.month;
    let day = t.day;
    let hour = t.hour;
    let minute = t.minute;
    let second = t.second;
    println!("{:04}-{:02}-{:02} {:02}:{:02}:{:02} UTC (CMOS RTC)",
             year, month, day, hour, minute, second);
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

fn cmd_sleep(args: &str) {
    let ms = parse_num(args).unwrap_or(200).min(5000);
    ffi::sleep_ms(ms);
    println!("Slept {} ms.", ms);
}

fn cmd_spawn(args: &str) {
    let name = if args.is_empty() { "worker" } else { args };
    let pid = ffi::spawn_counter(name);
    if pid >= 0 {
        println!("Spawned background task '{}' with PID {}. Run 'ps' to watch it!", name, pid);
    } else {
        println!("Failed to spawn task (task table full or out of heap).");
    }
}

fn cmd_kill(args: &str) {
    let Some(pid) = parse_num(args) else {
        println!("Usage: kill <pid>");
        return;
    };
    if ffi::sched_kill(pid as u32) {
        println!("Marked PID {} DEAD.", pid);
    } else {
        println!("Cannot kill PID {} (not found or is shell).", pid);
    }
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
    let cr3 = m.cr3;
    let pt_pages = m.vmm_table_pages;

    println!("Kernel image : 0x{:08x} - 0x{:08x} ({} KiB)",
             k_start, k_end, (k_end - k_start) / 1024);
    println!("VMM (4 KiB)  : CR3 = 0x{:08x} ({} page-table frames, page 0 unmapped)",
             cr3, pt_pages);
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

fn cmd_disksave(args: &str) {
    let (name, data) = match args.find(' ') {
        Some(idx) => (&args[..idx], &args[idx + 1..]),
        None => {
            println!("Usage: disksave <file> <text>");
            return;
        }
    };
    if ffi::disk_write(name, data) {
        println!("Saved {} bytes to disk file '{}' (survives reboot!).", data.len(), name);
    } else {
        println!("Failed to save '{}' to disk.", name);
    }
}

fn cmd_diskcat(name: &str) {
    if name.is_empty() {
        println!("Usage: diskcat <file>");
        return;
    }
    if !ffi::disk_cat(name) {
        println!("Disk file not found: {}", name);
    }
}

fn cmd_diskrm(name: &str) {
    if name.is_empty() {
        println!("Usage: diskrm <file>");
        return;
    }
    if ffi::disk_rm(name) {
        println!("Removed disk file '{}'.", name);
    } else {
        println!("Disk file not found: {}", name);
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
