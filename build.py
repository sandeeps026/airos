#!/usr/bin/env python3
"""
AirOS Build & Run Script (Windows / Linux / macOS)

Builds the entire 3-language x86_64 OS:
  1. NASM:  boot/stage1.asm -> build/stage1.bin (512-byte MBR)
  2. NASM:  boot/stage2.asm -> build/stage2.bin (4 KiB, patched w/ kernel size)
  3. NASM:  kernel/arch/*.asm -> build/obj/*.o (ELF64)
  4. Clang: kernel/*.c -> build/obj/*.o (freestanding x86_64-elf, no SSE/red-zone)
  5. Cargo: rust_kernel -> librust_kernel.a (target x86_64-unknown-none)
  6. LLD:   link all objects + librust_kernel.a with linker.ld -> build/kernel.elf
  7. Objcopy: build/kernel.elf -> build/kernel.bin (flat binary)
  8. Pack:  stage1.bin + stage2.bin (patched) + kernel.bin -> build/airos.img

Usage:
  python build.py            # Build build/airos.img
  python build.py --run      # Build and boot in QEMU (GUI + COM1 serial in terminal)
  python build.py --headless # Build and boot in QEMU with serial-only (-nographic)
  python build.py --vdi      # Also export build/airos.vdi (VirtualBox)
  python build.py --vmdk     # Also export build/airos.vmdk (VMware)
  python build.py --clean    # Delete build/ and rust_kernel/target/
"""

from __future__ import annotations

import argparse
import glob
import math
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
BUILD_DIR = ROOT / "build"
OBJ_DIR = BUILD_DIR / "obj"

SECTOR_SIZE = 512
STAGE2_SECTORS = 8
MIN_IMAGE_BYTES = 2 * 1024 * 1024  # 2 MiB image (LBA 2048+ holds persistent DiskFS)


def find_tool(names: list[str], extra_paths: list[str]) -> str | None:
    for name in names:
        hit = shutil.which(name)
        if hit:
            return hit
    for pattern in extra_paths:
        matches = sorted(glob.glob(pattern, recursive=True))
        if matches:
            return matches[-1]
    return None


def get_toolchain() -> dict[str, str]:
    user = os.environ.get("USERPROFILE", "")
    local_app = os.environ.get("LOCALAPPDATA", "")

    nasm = find_tool(
        ["nasm"],
        [
            rf"{local_app}\bin\NASM\nasm.exe",
            r"C:\Program Files\NASM\nasm.exe",
            r"C:\Program Files (x86)\NASM\nasm.exe",
            rf"{local_app}\Programs\NASM\nasm.exe",
            rf"{local_app}\Microsoft\WinGet\Packages\NASM*\**\nasm.exe",
        ],
    )
    clang = find_tool(
        ["clang"],
        [
            r"C:\Program Files\LLVM\bin\clang.exe",
            r"C:\Program Files (x86)\LLVM\bin\clang.exe",
        ],
    )
    lld = find_tool(
        ["ld.lld", "rust-lld"],
        [
            r"C:\Program Files\LLVM\bin\ld.lld.exe",
            rf"{user}\.rustup\toolchains\*\lib\rustlib\*\bin\rust-lld.exe",
        ],
    )
    objcopy = find_tool(
        ["llvm-objcopy", "rust-objcopy", "objcopy"],
        [
            r"C:\Program Files\LLVM\bin\llvm-objcopy.exe",
            rf"{user}\.rustup\toolchains\*\lib\rustlib\*\bin\rust-objcopy.exe",
        ],
    )
    cargo = find_tool(["cargo"], [rf"{user}\.cargo\bin\cargo.exe"])
    qemu = find_tool(
        ["qemu-system-x86_64"],
        [r"C:\Program Files\qemu\qemu-system-x86_64.exe"],
    )
    qemu_img = find_tool(
        ["qemu-img"],
        [r"C:\Program Files\qemu\qemu-img.exe"],
    )

    tools = {
        "nasm": nasm or "",
        "clang": clang or "",
        "lld": lld or "",
        "objcopy": objcopy or "",
        "cargo": cargo or "",
        "qemu": qemu or "",
        "qemu_img": qemu_img or "",
    }
    required = ["nasm", "clang", "lld", "objcopy", "cargo"]
    missing = [k for k in required if not tools[k]]
    if missing:
        print(f"[ERROR] Missing required build tools: {', '.join(missing)}", file=sys.stderr)
        print("        Install NASM, LLVM (clang/lld), and Rust (x86_64-unknown-none).", file=sys.stderr)
        sys.exit(1)
    return tools


def run_cmd(cmd: list[str], cwd: Path = ROOT, label: str = "") -> None:
    if label:
        print(f"  {label}")
    result = subprocess.run(cmd, cwd=cwd)
    if result.returncode != 0:
        print(f"[ERROR] Command failed ({result.returncode}): {' '.join(cmd)}", file=sys.stderr)
        sys.exit(result.returncode)


def build_os(tools: dict[str, str]) -> Path:
    OBJ_DIR.mkdir(parents=True, exist_ok=True)

    print("[1/6] Assembling BIOS bootloaders (NASM)...")
    stage1_bin = BUILD_DIR / "stage1.bin"
    stage2_bin = BUILD_DIR / "stage2.bin"
    run_cmd([tools["nasm"], "-f", "bin", str(ROOT / "boot/stage1.asm"), "-o", str(stage1_bin)], label="stage1.asm")
    run_cmd([tools["nasm"], "-f", "bin", str(ROOT / "boot/stage2.asm"), "-o", str(stage2_bin)], label="stage2.asm")

    assert stage1_bin.stat().st_size == SECTOR_SIZE, "stage1.bin must be exactly 512 bytes"
    assert stage2_bin.stat().st_size == STAGE2_SECTORS * SECTOR_SIZE, "stage2.bin must be exactly 4096 bytes"

    print("[2/6] Assembling 64-bit kernel stubs (NASM elf64)...")
    asm_objs: list[str] = []
    for asm_file in sorted((ROOT / "kernel/arch").glob("*.asm")):
        out = OBJ_DIR / f"{asm_file.stem}.asm.o"
        run_cmd([tools["nasm"], "-f", "elf64", str(asm_file), "-o", str(out)], label=asm_file.name)
        asm_objs.append(str(out))

    print("[3/6] Compiling C kernel drivers (Clang freestanding x86_64-elf)...")
    cflags = [
        "--target=x86_64-unknown-none-elf",
        "-ffreestanding",
        "-fno-builtin",
        "-fno-stack-protector",
        "-fno-pic",
        "-fno-pie",
        "-mno-red-zone",
        "-mno-mmx",
        "-mno-sse",
        "-mno-sse2",
        "-mcmodel=small",
        "-O2",
        "-Wall",
        "-Wextra",
        "-std=c11",
        f"-I{ROOT / 'kernel'}",
    ]
    c_objs: list[str] = []
    for c_file in sorted((ROOT / "kernel").glob("*.c")):
        out = OBJ_DIR / f"{c_file.stem}.c.o"
        run_cmd([tools["clang"], *cflags, "-c", str(c_file), "-o", str(out)], label=c_file.name)
        c_objs.append(str(out))

    print("[4/6] Compiling Rust kernel subsystem (Cargo x86_64-unknown-none)...")
    rust_dir = ROOT / "rust_kernel"
    run_cmd(
        [
            tools["cargo"],
            "build",
            "--release",
            "--target",
            "x86_64-unknown-none",
        ],
        cwd=rust_dir,
        label="rust_kernel (librust_kernel.a)",
    )
    rust_lib = rust_dir / "target/x86_64-unknown-none/release/librust_kernel.a"
    if not rust_lib.exists():
        print(f"[ERROR] Rust staticlib not found at {rust_lib}", file=sys.stderr)
        sys.exit(1)

    print("[5/6] Linking Assembly + C + Rust into kernel ELF & flat binary...")
    kernel_elf = BUILD_DIR / "kernel.elf"
    kernel_bin = BUILD_DIR / "kernel.bin"

    # rust-lld needs `-flavor gnu` when invoked directly; ld.lld does not.
    lld_name = Path(tools["lld"]).name.lower()
    lld_prefix = [tools["lld"], "-flavor", "gnu"] if "rust-lld" in lld_name else [tools["lld"]]

    # Put entry.asm.o first so _start is pinned cleanly at 0x100000.
    asm_objs.sort(key=lambda p: (0 if "entry.asm.o" in p else 1, p))

    run_cmd(
        [
            *lld_prefix,
            "-T",
            str(ROOT / "linker.ld"),
            "-nostdlib",
            "--gc-sections",
            "-o",
            str(kernel_elf),
            *asm_objs,
            *c_objs,
            str(rust_lib),
        ],
        label="ld.lld -> kernel.elf",
    )
    run_cmd(
        [tools["objcopy"], "-O", "binary", str(kernel_elf), str(kernel_bin)],
        label="objcopy -> kernel.bin",
    )

    kernel_bytes = bytearray(kernel_bin.read_bytes())
    kernel_sectors = math.ceil(len(kernel_bytes) / SECTOR_SIZE)
    max_bounce_sectors = (0x80000 - 0x10000) // SECTOR_SIZE  # 448 KiB safe real-mode buffer
    if kernel_sectors > max_bounce_sectors:
        print(f"[ERROR] Kernel ({kernel_sectors} sectors) exceeds Stage 2 bounce buffer ({max_bounce_sectors} sectors).", file=sys.stderr)
        sys.exit(1)
    # Pad kernel to sector boundary
    kernel_bytes.extend(b"\x00" * (kernel_sectors * SECTOR_SIZE - len(kernel_bytes)))

    print(f"[6/6] Packing bootable disk image (kernel = {len(kernel_bin.read_bytes())} bytes / {kernel_sectors} sectors)...")
    stage1 = stage1_bin.read_bytes()
    stage2 = bytearray(stage2_bin.read_bytes())
    # Patch `kernel_sectors` at offset +4 in stage2 header (matches boot/stage2.asm)
    struct.pack_into("<I", stage2, 4, kernel_sectors)

    image = bytearray()
    image.extend(stage1)
    image.extend(stage2)
    image.extend(kernel_bytes)
    if len(image) < MIN_IMAGE_BYTES:
        image.extend(b"\x00" * (MIN_IMAGE_BYTES - len(image)))

    img_path = BUILD_DIR / "airos.img"
    img_path.write_bytes(image)
    print(f"\n[OK] Built {img_path} ({len(image) // 1024} KiB)")
    return img_path


def convert_image(tools: dict[str, str], img_path: Path, fmt: str) -> None:
    if not tools["qemu_img"]:
        print(f"[ERROR] qemu-img not found; cannot export .{fmt}", file=sys.stderr)
        sys.exit(1)
    out = BUILD_DIR / f"airos.{fmt}"
    if out.exists():
        out.unlink()
    run_cmd([tools["qemu_img"], "convert", "-f", "raw", "-O", fmt, str(img_path), str(out)], label=f"qemu-img -> {out.name}")
    print(f"[OK] Exported {out}")


def run_qemu(tools: dict[str, str], img_path: Path, headless: bool) -> None:
    if not tools["qemu"]:
        print("[ERROR] qemu-system-x86_64 not found!", file=sys.stderr)
        sys.exit(1)
    cmd = [
        tools["qemu"],
        "-drive",
        f"format=raw,file={img_path}",
        "-m",
        "128M",
        "-no-reboot",
    ]
    if headless:
        cmd.extend(["-nographic", "-serial", "mon:stdio"])
    else:
        cmd.extend(["-serial", "stdio"])
    print(f"\n[RUN] {' '.join(cmd)}\n")
    subprocess.run(cmd)


def main() -> None:
    parser = argparse.ArgumentParser(description="Build and run AirOS (ASM + C + Rust x86_64 OS)")
    parser.add_argument("--run", action="store_true", help="Boot in QEMU (VGA window + serial stdio)")
    parser.add_argument("--headless", action="store_true", help="Boot in QEMU with -nographic (serial only)")
    parser.add_argument("--vdi", action="store_true", help="Export build/airos.vdi for VirtualBox")
    parser.add_argument("--vmdk", action="store_true", help="Export build/airos.vmdk for VMware")
    parser.add_argument("--clean", action="store_true", help="Remove build artifacts")
    args = parser.parse_args()

    if args.clean:
        for p in [BUILD_DIR, ROOT / "rust_kernel/target"]:
            if p.exists():
                shutil.rmtree(p)
                print(f"Removed {p}")
        return

    tools = get_toolchain()
    img_path = build_os(tools)

    if args.vdi:
        convert_image(tools, img_path, "vdi")
    if args.vmdk:
        convert_image(tools, img_path, "vmdk")
    if args.run or args.headless:
        run_qemu(tools, img_path, args.headless)


if __name__ == "__main__":
    main()
