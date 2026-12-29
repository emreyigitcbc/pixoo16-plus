#!/usr/bin/env python3
"""
AK1052EN048 Bluetooth OTA Firmware Preparation & Safe Patching Tool

Computes the exact unsigned 32-bit byte sum verified by
divoom_update_device_check_update (0x00235D82) in PROGV1.0.18:
  - No cryptographic signature or encryption is used.
  - Firmware is transferred in 256-byte pages over Bluetooth SPP.
  - Device ACK uses command 0x99: {0x00, 0x01} (OK) / {0x00, 0x02} (checksum fail).

Examples:
  # Inspect stock PROGV1.0.18 metadata & OTA checksum
  python ak1052_ota_prep.py backup/extracted/ak1052_prog_v1_0_18.bin

  # Build a safe equal-length string patch for testing (zero code offset shift!)
  python ak1052_ota_prep.py backup/extracted/ak1052_prog_v1_0_18.bin \
      --patch "V1.0.18=V1.0.19" \
      --out backup/extracted/ak1052_prog_test_v1_0_19.bin
"""

import argparse
import hashlib
import json
import sys
from pathlib import Path

CHUNK_SIZE = 256


def divoom_ota_checksum(data: bytes) -> int:
    """Plain unsigned 32-bit byte sum matching 0x00235D82."""
    return sum(data) & 0xFFFFFFFF


def inspect_image(data: bytes) -> dict:
    # Trim trailing erased 0xFF padding only if requested; keep exact slot length for checksum
    header = data[:16].split(b"\x00", 1)[0].decode("ascii", "ignore")
    num_chunks = (len(data) + CHUNK_SIZE - 1) // CHUNK_SIZE
    return {
        "header": header,
        "size_bytes": len(data),
        "chunks_256b": num_chunks,
        "ota_sum32_hex": f"0x{divoom_ota_checksum(data):08X}",
        "ota_sum32_dec": divoom_ota_checksum(data),
        "sha256": hashlib.sha256(data).hexdigest().upper(),
    }


def apply_equal_patch(data: bytearray, spec: str) -> None:
    if "=" not in spec:
        raise ValueError(f"Invalid --patch syntax '{spec}', expected OLD=NEW")
    old_s, new_s = spec.split("=", 1)
    old_b = old_s.encode("ascii")
    new_b = new_s.encode("ascii")
    if len(old_b) != len(new_b):
        raise ValueError(
            f"Patch length mismatch: '{old_s}' ({len(old_b)} B) != '{new_s}' ({len(new_b)} B). "
            "Equal length is required to keep ARM/Thumb offsets valid."
        )
    count = data.count(old_b)
    if count == 0:
        raise ValueError(f"Pattern not found in image: '{old_s}'")
    pos = 0
    while True:
        idx = data.find(old_b, pos)
        if idx == -1:
            break
        data[idx : idx + len(new_b)] = new_b
        print(f"Patched '{old_s}' -> '{new_s}' at offset 0x{idx:06X}")
        pos = idx + len(new_b)
    print(f"Total occurrences patched: {count}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Inspect or safely patch AK1052EN048 OTA firmware.")
    ap.add_argument("input", type=Path, help="Input firmware binary (e.g. ak1052_prog_v1_0_18.bin)")
    ap.add_argument("--patch", action="append", default=[], help="Equal-length ASCII replacement OLD=NEW")
    ap.add_argument("--out", type=Path, default=None, help="Output patched binary path")
    ap.add_argument("--manifest", type=Path, default=None, help="Optional JSON metadata output path")
    args = ap.parse_args()

    raw = bytearray(args.input.read_bytes())
    print("=== INPUT IMAGE ===")
    print(json.dumps(inspect_image(raw), indent=2))

    if args.patch:
        for spec in args.patch:
            apply_equal_patch(raw, spec)
        info = inspect_image(raw)
        print("\n=== PATCHED IMAGE ===")
        print(json.dumps(info, indent=2))
        if args.out:
            args.out.parent.mkdir(parents=True, exist_ok=True)
            args.out.write_bytes(raw)
            print(f"\nWrote patched firmware -> {args.out}")
        if args.manifest:
            args.manifest.parent.mkdir(parents=True, exist_ok=True)
            args.manifest.write_text(json.dumps(info, indent=2) + "\n", encoding="utf-8")
            print(f"Wrote OTA manifest -> {args.manifest}")
    elif args.manifest:
        args.manifest.write_text(json.dumps(inspect_image(raw), indent=2) + "\n", encoding="utf-8")
        print(f"Wrote OTA manifest -> {args.manifest}")

    return 0


if __name__ == "__main__":
    sys.exit(main())
