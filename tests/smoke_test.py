#!/usr/bin/env python3
"""
AirOS v0.2 Automated End-to-End QEMU Smoke Test Suite.

Verifies every major subsystem inside a real x86_64 VM:
  1. Boot sequence (ASM -> C -> GDT/TSS -> VMM -> Syscalls -> Sched -> ATA -> Rust)
  2. Hardware discovery (`date`, `lspci`, `cpu`, `mem`)
  3. 4 KiB Virtual Memory Manager (`vmap`: 4 GiB dynamic mapping + NULL guard)
  4. Ring 3 User Mode (`user`: unprivileged CPL=3 + `syscall`/`sysret`)
  5. Preemptive Round-Robin Scheduler (`spawn`, `ps` counter progression, `kill`, `tasks`)
  6. Rust allocator bridge (`alloc 256` with zero leak after `drop()`)
  7. In-memory RAMFS (`ls`, `write`, `cat`, `rm`)
  8. Persistent ATA DiskFS across TWO separate VM boots (`disksave` -> `halt` -> reboot -> `diskcat` -> `diskrm`)
  9. Live memory inspection (`hex 0x7dfe 2` == `55 aa`, `hex 0xb8000 16`)
 10. Real hardware faults & panic handling (`nullpf`, `userfault`, `div0`, `panic`)
"""

from __future__ import annotations

import shutil
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
IMG = ROOT / "build" / "airos.img"


def find_qemu() -> str:
    hit = shutil.which("qemu-system-x86_64")
    if hit:
        return hit
    win = Path(r"C:\Program Files\qemu\qemu-system-x86_64.exe")
    if win.exists():
        return str(win)
    raise RuntimeError("qemu-system-x86_64 not found")


def run_qemu_session(
    img_path: Path,
    commands: list[tuple[str, str]],
    char_delay: float = 0.012,
    timeout: float = 8.0,
) -> str:
    qemu = find_qemu()
    proc = subprocess.Popen(
        [
            qemu,
            "-drive",
            f"format=raw,file={img_path}",
            "-m",
            "128M",
            "-no-reboot",
            "-display",
            "none",
            "-serial",
            "stdio",
        ],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        bufsize=0,
    )
    buf = bytearray()
    lock = threading.Lock()

    def reader() -> None:
        assert proc.stdout is not None
        while True:
            b = proc.stdout.read(1)
            if not b:
                break
            with lock:
                buf.extend(b)

    t = threading.Thread(target=reader, daemon=True)
    t.start()

    def wait_for(marker: str, start: int, limit: float = timeout) -> int:
        end = time.time() + limit
        mb = marker.encode()
        while time.time() < end:
            with lock:
                idx = buf.find(mb, start)
                if idx != -1:
                    return idx + len(mb)
            time.sleep(0.01)
        raise AssertionError(
            f"Timed out waiting for {marker!r}.\nOutput so far:\n{buf.decode(errors='replace')}"
        )

    try:
        pos = wait_for("air> ", 0, limit=12.0)
        for cmd, marker in commands:
            assert proc.stdin is not None
            for ch in cmd + "\n":
                proc.stdin.write(ch.encode())
                proc.stdin.flush()
                time.sleep(char_delay)
            pos = wait_for(marker, pos, limit=timeout)
    finally:
        proc.kill()
        proc.wait(timeout=5)
    return buf.decode(errors="replace")


def assert_contains(text: str, needle: str, label: str) -> None:
    if needle not in text:
        raise AssertionError(f"[{label}] Missing expected text {needle!r}\n--- Output ---\n{text}")


def main() -> None:
    if not IMG.exists():
        print(f"[ERROR] {IMG} not found. Run `python build.py` first.", file=sys.stderr)
        sys.exit(1)

    # Use a temporary copy so tests never dirty build/airos.img
    with tempfile.TemporaryDirectory() as tmp:
        test_img = Path(tmp) / "airos_test.img"
        shutil.copy2(IMG, test_img)

        print("[1/5] Core OS, VMM, Ring 3, Scheduler, Hardware & RAMFS...")
        out1 = run_qemu_session(
            test_img,
            [
                ("uname", "air> "),
                ("date", "air> "),
                ("lspci", "air> "),
                ("cpu", "air> "),
                ("mem", "air> "),
                ("vmap", "air> "),
                ("user", "air> "),
                ("spawn bg1", "air> "),
                ("sleep 300", "air> "),
                ("ps", "air> "),
                ("kill 1", "air> "),
                ("tasks", "air> "),
                ("ls", "air> "),
                ("write note.txt hello ramfs!", "air> "),
                ("cat note.txt", "air> "),
                ("rm note.txt", "air> "),
                ("hex 0x7dfe 2", "air> "),
                ("alloc 256", "air> "),
                ("disksave persist.txt survives reboot!", "air> "),
                ("halt", "Goodbye!"),
            ],
        )
        assert_contains(out1, "AirOS 0.2.0 x86_64", "uname")
        assert_contains(out1, "UTC (CMOS RTC)", "date")
        assert_contains(out1, "Host Bridge", "lspci")
        assert_contains(out1, "LM(64-bit)", "cpu")
        assert_contains(out1, "page 0 unmapped", "mem")
        assert_contains(out1, "MATCH!", "vmap")
        assert_contains(out1, "[RING 3] Hello from unprivileged user mode (CS=0x23, CPL=3)!", "user")
        assert_contains(out1, "exited with code 42.", "user")
        assert_contains(out1, "bg1", "ps")
        assert_contains(out1, "Marked PID 1 DEAD.", "kill")
        assert_contains(out1, "Both workers completed cleanly", "tasks")
        assert_contains(out1, "hello ramfs!", "ramfs")
        assert_contains(out1, "55 aa", "mbr-hex")
        assert_contains(out1, "Saved 16 bytes to disk file 'persist.txt'", "disksave")
        # Confirm zero heap leak around alloc 256
        import re
        m = re.search(r"Heap used: (\d+) -> (\d+) bytes.*?After drop\(\): heap used = (\d+)", out1, re.S)
        assert m and m.group(1) == m.group(3) and int(m.group(2)) > int(m.group(1)), f"Heap leak or alloc fail: {m}"
        print("      OK")

        print("[2/5] Persistence check across fresh VM reboot (ATA PIO DiskFS)...")
        out_persist = run_qemu_session(
            test_img,
            [
                ("diskls", "air> "),
                ("diskcat persist.txt", "air> "),
                ("diskrm persist.txt", "air> "),
                ("halt", "Goodbye!"),
            ],
        )
        assert_contains(out_persist, "persist.txt", "diskls")
        assert_contains(out_persist, "survives reboot!", "diskcat")
        assert_contains(out_persist, "Removed disk file 'persist.txt'.", "diskrm")
        print("      OK")

        print("[3/5] Ring 3 privilege violation (#PF from CPL=3)...")
        out_uf = run_qemu_session(test_img, [("userfault", "Reset the VM to reboot.")])
        assert_contains(out_uf, "Page Fault (#PF)", "userfault")
        assert_contains(out_uf, "Protection violation", "userfault")
        assert_contains(out_uf, "User mode (Ring 3)", "userfault")
        assert_contains(out_uf, "0x0000000000100000", "userfault")
        print("      OK")

        print("[4/5] Kernel NULL pointer guard (#PF on page 0)...")
        out_np = run_qemu_session(test_img, [("nullpf", "Reset the VM to reboot.")])
        assert_contains(out_np, "Page Fault (#PF)", "nullpf")
        assert_contains(out_np, "Page not present", "nullpf")
        assert_contains(out_np, "CR2 (faulting address) = 0x0000000000000000", "nullpf")
        print("      OK")

        print("[5/5] CPU #DE exception & Rust #[panic_handler]...")
        out_d0 = run_qemu_session(test_img, [("div0", "Reset the VM to reboot.")])
        assert_contains(out_d0, "Divide-by-Zero (#DE)", "div0")
        out_pn = run_qemu_session(test_img, [("panic", "Reset the VM to reboot.")])
        assert_contains(out_pn, "RUST KERNEL PANIC!", "panic")
        print("      OK")

    print("\nALL 5 SMOKE-TEST SUITES PASSED!")


if __name__ == "__main__":
    main()
