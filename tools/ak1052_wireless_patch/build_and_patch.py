#!/usr/bin/env python3
"""
Compile wireless_handler.c for AK1052EN048 (ARM926EJ-S Thumb-1) and patch
ak1052_prog_v1_0_18.bin into a verified wireless-enabled firmware image.
"""
import glob
import hashlib
import os
import struct
import subprocess
import sys
from pathlib import Path
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB

REPO = Path(__file__).resolve().parents[2]
PATCH_DIR = Path(__file__).resolve().parent
ORIG_PROG = REPO / "backup" / "extracted" / "ak1052_prog_v1_0_18.bin"
OUT_PROG = REPO / "backup" / "extracted" / "ak1052_prog_v1_0_18_wireless.bin"

BASE_VA = 0x00200000
HOOK_VA = 0x002148D0
CAVE_VA = 0x0028E000
CAVE_MAX = 4096

# Expected original 8 bytes at 0x002148D0:
#   adr r1, #0x40; adr r0, #0x5c; bl 0x20ae2a
ORIG_HOOK_BYTES = bytes.fromhex("10a117a0f6f7a9fa")


def find_arm_gcc() -> Path:
    candidates = glob.glob(
        r"C:\Users\*\AppData\Local\xpack-arm-none-eabi-gcc\*\bin\arm-none-eabi-gcc.exe"
    )
    if candidates:
        return Path(sorted(candidates)[-1])
    return Path("arm-none-eabi-gcc")


def encode_thumb_bl(src_va: int, dst_va: int) -> bytes:
    """Encode 32-bit Thumb-1 BL instruction (ARMv5T)."""
    diff = dst_va - (src_va + 4)
    if diff & 1:
        raise ValueError("Target must be halfword aligned")
    if not (-0x400000 <= diff <= 0x3FFFFE):
        raise ValueError(f"BL offset out of range: {hex(diff)}")
    imm22 = (diff >> 1) & 0x3FFFFF
    imm11_h = (imm22 >> 11) & 0x7FF
    imm11_l = imm22 & 0x7FF
    hw1 = 0xF000 | imm11_h
    hw2 = 0xF800 | imm11_l
    return struct.pack("<HH", hw1, hw2)


def main() -> int:
    gcc = find_arm_gcc()
    objcopy = gcc.with_name(gcc.name.replace("gcc", "objcopy"))
    size_tool = gcc.with_name(gcc.name.replace("gcc", "size"))

    elf_path = PATCH_DIR / "wireless_handler.elf"
    bin_path = PATCH_DIR / "wireless_handler.bin"

    cmd = [
        str(gcc),
        "-mcpu=arm926ej-s",
        "-mthumb",
        "-Os",
        "-std=c99",
        "-Wall",
        "-Wextra",
        "-Werror",
        "-ffreestanding",
        "-nostdlib",
        "-fno-builtin",
        "-fno-jump-tables",
        "-T", str(PATCH_DIR / "wireless_handler.ld"),
        str(PATCH_DIR / "wireless_handler.c"),
        "-o", str(elf_path),
    ]
    print("[1/4] Compiling wireless_handler.c ...")
    subprocess.run(cmd, check=True)
    subprocess.run([str(size_tool), str(elf_path)], check=True)
    subprocess.run([str(objcopy), "-O", "binary", str(elf_path), str(bin_path)], check=True)

    payload = bin_path.read_bytes()
    print(f"[2/4] Payload binary size: {len(payload)} bytes (limit: {CAVE_MAX} bytes)")
    if len(payload) == 0 or len(payload) > CAVE_MAX:
        raise RuntimeError(f"Invalid payload size: {len(payload)}")

    prog = bytearray(ORIG_PROG.read_bytes())
    hook_off = HOOK_VA - BASE_VA
    cave_off = CAVE_VA - BASE_VA

    # Safety check 1: verify original hook bytes match expected disassembly
    actual_hook = bytes(prog[hook_off:hook_off + 8])
    if actual_hook != ORIG_HOOK_BYTES:
        print(f"  Note: actual bytes at 0x{HOOK_VA:08X} = {actual_hook.hex()}")
        md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
        insns = list(md.disasm(actual_hook, HOOK_VA))
        assert len(insns) == 3 and insns[2].mnemonic == "bl", f"Unexpected hook site: {insns}"

    # Safety check 2: verify target code cave is 100% 0xFF
    if any(b != 0xFF for b in prog[cave_off:cave_off + CAVE_MAX]):
        raise RuntimeError("Target code cave 0x0028E000..0x0028EFFF is NOT empty 0xFF!")

    # Build 8-byte hook:
    #   0x002148D0: adds r0, r5, #0   (0x1C28)
    #   0x002148D2: adds r1, r4, #0   (0x1C21)
    #   0x002148D4: bl   0x0028E000   (4 bytes)
    hook_patch = struct.pack("<HH", 0x1C28, 0x1C21) + encode_thumb_bl(HOOK_VA + 4, CAVE_VA)
    assert len(hook_patch) == 8

    prog[hook_off:hook_off + 8] = hook_patch
    prog[cave_off:cave_off + len(payload)] = payload

    # Patch 3: Remove Btdev_Init "must start with 'Pixoo'" BT name prefix lock at 0x00201B66
    #   Original: 0x00201B66: beq #0x201bb8 (0xD027 -> bytes 27 d0)
    #   Patched:  0x00201B66: b   #0x201bb8 (0xE027 -> bytes 27 e0)
    name_lock_off = 0x00201B66 - BASE_VA
    orig_lock = bytes(prog[name_lock_off:name_lock_off + 2])
    if orig_lock != b"\x27\xd0":
        raise RuntimeError(f"Unexpected instruction at 0x00201B66: {orig_lock.hex()}")
    prog[name_lock_off:name_lock_off + 2] = b"\x27\xe0"
    print("  Unlocked custom BT names at 0x00201B66: beq #0x201bb8 -> b #0x201bb8")

    # Bump version string "V1.0.18" -> "V1.0.19" (numeric, verified to boot cleanly)
    ver_idx = prog.find(b"V1.0.18")
    if ver_idx != -1:
        prog[ver_idx:ver_idx + 7] = b"V1.0.19"
        print(f"  Tagged version string at 0x{BASE_VA + ver_idx:08X}: V1.0.18 -> V1.0.19")

    OUT_PROG.write_bytes(prog)
    sha = hashlib.sha256(prog).hexdigest().upper()
    print(f"[3/4] Wrote {OUT_PROG.name} ({len(prog)} bytes), SHA256={sha}")

    print("[4/4] Disassembly verification:")
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    print("  --- Hook site (0x002148D0..0x002148DC) ---")
    for ins in md.disasm(bytes(prog[hook_off:hook_off + 12]), HOOK_VA):
        print(f"    0x{ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}")
    print("  --- Handler entry (first 20 insns at 0x0028E000) ---")
    for i, ins in enumerate(md.disasm(payload[:60], CAVE_VA)):
        print(f"    0x{ins.address:08X}: {ins.mnemonic:8s} {ins.op_str}")
        if i >= 19:
            break
    return 0


if __name__ == "__main__":
    sys.exit(main())
