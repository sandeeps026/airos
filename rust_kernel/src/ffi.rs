//! Safe Rust wrappers around the C & Assembly kernel API (`kernel/kmain.c`).

use core::fmt;

/// VGA 4-bit colors (matches `enum VgaColor` in `kernel/include/kernel.h`).
#[repr(u8)]
#[derive(Copy, Clone, Debug)]
pub enum Color {
    Black = 0,
    Blue = 1,
    Green = 2,
    Cyan = 3,
    Red = 4,
    Magenta = 5,
    Brown = 6,
    LightGray = 7,
    DarkGray = 8,
    LightBlue = 9,
    LightGreen = 10,
    LightCyan = 11,
    LightRed = 12,
    Pink = 13,
    Yellow = 14,
    White = 15,
}

impl Color {
    pub fn from_name(name: &str) -> Option<Self> {
        match name {
            "black" => Some(Self::Black),
            "blue" => Some(Self::Blue),
            "green" => Some(Self::Green),
            "cyan" => Some(Self::Cyan),
            "red" => Some(Self::Red),
            "magenta" => Some(Self::Magenta),
            "brown" => Some(Self::Brown),
            "gray" | "lightgray" => Some(Self::LightGray),
            "darkgray" => Some(Self::DarkGray),
            "lightblue" => Some(Self::LightBlue),
            "lightgreen" => Some(Self::LightGreen),
            "lightcyan" => Some(Self::LightCyan),
            "lightred" => Some(Self::LightRed),
            "pink" => Some(Self::Pink),
            "yellow" => Some(Self::Yellow),
            "white" => Some(Self::White),
            _ => None,
        }
    }
}

/// Memory & VMM statistics returned by C (`struct MemStats`).
#[repr(C, packed)]
#[derive(Copy, Clone, Default)]
pub struct MemStats {
    pub phys_total: u64,
    pub phys_used: u64,
    pub phys_free: u64,
    pub frames_total: u64,
    pub frames_used: u64,
    pub heap_total: u64,
    pub heap_used: u64,
    pub heap_free: u64,
    pub heap_allocs: u64,
    pub kernel_start: u64,
    pub kernel_end: u64,
    pub cr3: u64,
    pub vmm_table_pages: u64,
}

/// BIOS E820 entry (`struct E820Entry`).
#[repr(C, packed)]
#[derive(Copy, Clone, Default)]
pub struct E820Entry {
    pub base: u64,
    pub length: u64,
    pub region_type: u32,
    pub acpi_ext: u32,
}

/// CMOS Real-Time Clock struct (`struct RtcTime`).
#[repr(C, packed)]
#[derive(Copy, Clone, Default)]
pub struct RtcTime {
    pub year: u16,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
    pub second: u8,
}

// Raw C symbols exported from `kernel/kmain.c`
extern "C" {
    fn k_write(ptr: *const u8, len: usize);
    fn k_clear();
    fn k_set_color(fg: u8, bg: u8);
    fn k_try_read_key() -> i32;
    fn k_idle_hlt();
    fn k_ticks() -> u64;
    fn k_sleep_ms(ms: u64);
    fn k_mem_stats(out: *mut MemStats);
    fn k_e820_count() -> u32;
    fn k_e820_entry(index: u32, out: *mut E820Entry) -> bool;
    pub fn k_alloc(size: usize, align: usize) -> *mut u8;
    pub fn k_free(ptr: *mut u8);
    fn k_cpuid(leaf: u32, subleaf: u32, out: *mut u32);
    fn k_run_tasks_demo();
    fn k_sched_spawn_counter(name: *const u8, len: usize) -> i32;
    fn k_sched_ps();
    fn k_sched_kill(pid: u32) -> bool;
    fn k_vmm_demo();
    fn k_usermode_demo();
    fn k_usermode_fault();
    fn k_rtc_read(out: *mut RtcTime);
    fn k_pci_list();
    fn k_disk_list();
    fn k_disk_write(name: *const u8, nlen: usize, data: *const u8, dlen: usize) -> bool;
    fn k_disk_cat(name: *const u8, nlen: usize) -> bool;
    fn k_disk_rm(name: *const u8, nlen: usize) -> bool;
    fn k_trigger_null_pf();
    fn k_trigger_div0();
    fn k_reboot() -> !;
    fn k_halt() -> !;
}

/// Special key codes produced by `kernel/keyboard.c`.
pub const KEY_UP: u8 = 0x80;
pub const KEY_DOWN: u8 = 0x81;
pub const KEY_LEFT: u8 = 0x82;
pub const KEY_RIGHT: u8 = 0x83;

pub struct ConsoleWriter;

impl fmt::Write for ConsoleWriter {
    fn write_str(&mut self, s: &str) -> fmt::Result {
        write_bytes(s.as_bytes());
        Ok(())
    }
}

pub fn write_bytes(bytes: &[u8]) {
    unsafe { k_write(bytes.as_ptr(), bytes.len()) };
}

pub fn print_args(args: fmt::Arguments) {
    use fmt::Write;
    let _ = ConsoleWriter.write_fmt(args);
}

#[macro_export]
macro_rules! print {
    ($($arg:tt)*) => ($crate::ffi::print_args(format_args!($($arg)*)));
}

#[macro_export]
macro_rules! println {
    () => ($crate::print!("\n"));
    ($($arg:tt)*) => ($crate::print!("{}\n", format_args!($($arg)*)));
}

pub fn clear() {
    unsafe { k_clear() };
}

pub fn set_color(fg: Color, bg: Color) {
    unsafe { k_set_color(fg as u8, bg as u8) };
}

pub fn read_key_blocking() -> u8 {
    loop {
        let k = unsafe { k_try_read_key() };
        if k >= 0 {
            return k as u8;
        }
        unsafe { k_idle_hlt() };
    }
}

pub fn ticks() -> u64 {
    unsafe { k_ticks() }
}

pub fn sleep_ms(ms: u64) {
    unsafe { k_sleep_ms(ms) };
}

pub fn mem_stats() -> MemStats {
    let mut s = MemStats::default();
    unsafe { k_mem_stats(&mut s) };
    s
}

pub fn e820_count() -> u32 {
    unsafe { k_e820_count() }
}

pub fn e820_entry(index: u32) -> Option<E820Entry> {
    let mut entry = E820Entry::default();
    let ok = unsafe { k_e820_entry(index, &mut entry) };
    if ok { Some(entry) } else { None }
}

pub fn cpuid(leaf: u32, subleaf: u32) -> [u32; 4] {
    let mut out = [0u32; 4];
    unsafe { k_cpuid(leaf, subleaf, out.as_mut_ptr()) };
    out
}

pub fn run_tasks_demo() {
    unsafe { k_run_tasks_demo() };
}

pub fn spawn_counter(name: &str) -> i32 {
    unsafe { k_sched_spawn_counter(name.as_ptr(), name.len()) }
}

pub fn sched_ps() {
    unsafe { k_sched_ps() };
}

pub fn sched_kill(pid: u32) -> bool {
    unsafe { k_sched_kill(pid) }
}

pub fn vmm_demo() {
    unsafe { k_vmm_demo() };
}

pub fn usermode_demo() {
    unsafe { k_usermode_demo() };
}

pub fn usermode_fault() {
    unsafe { k_usermode_fault() };
}

pub fn rtc_read() -> RtcTime {
    let mut t = RtcTime::default();
    unsafe { k_rtc_read(&mut t) };
    t
}

pub fn pci_list() {
    unsafe { k_pci_list() };
}

pub fn disk_list() {
    unsafe { k_disk_list() };
}

pub fn disk_write(name: &str, data: &str) -> bool {
    unsafe { k_disk_write(name.as_ptr(), name.len(), data.as_ptr(), data.len()) }
}

pub fn disk_cat(name: &str) -> bool {
    unsafe { k_disk_cat(name.as_ptr(), name.len()) }
}

pub fn disk_rm(name: &str) -> bool {
    unsafe { k_disk_rm(name.as_ptr(), name.len()) }
}

pub fn trigger_null_pf() {
    unsafe { k_trigger_null_pf() };
}

pub fn trigger_div0() {
    unsafe { k_trigger_div0() };
}

pub fn reboot() -> ! {
    unsafe { k_reboot() }
}

pub fn halt() -> ! {
    unsafe { k_halt() }
}
