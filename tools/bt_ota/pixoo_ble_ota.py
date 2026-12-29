#!/usr/bin/env python3
"""
Wireless BLE OTA Uploader Skeleton & Dry-Run Validator for Divoom Pixoo 16x16 (AK1052EN048)

Uses the verified OTA constants from PROGV1.0.18 (docs/AK1052_BT_OTA.md):
  - BLE UART Service : 49535343-fe7d-4ae5-8fa9-9fafd205e455
  - BLE Notify (RX)  : 49535343-1e4d-4bd9-ba61-23c647249616
  - BLE Write  (TX)  : 49535343-8841-43f4-a8d4-ecbe34729bb3
  - Chunk Size       : 256 bytes (split into 20-byte BLE writes for MTU=23)
  - Verification     : Plain unsigned 32-bit byte sum (NO signature/encryption)
  - OTA Opcodes      : 0x97 (version), 0x98 (init/erase ACK), 0x99 (verify ACK)

Always run with --dry-run first before sending live packets.
"""

import argparse
import asyncio
import hashlib
import struct
import sys
from pathlib import Path

from bleak import BleakClient

CHR_NOTIFY = "49535343-1e4d-4bd9-ba61-23c647249616"
CHR_WRITE  = "49535343-8841-43f4-a8d4-ecbe34729bb3"
CHUNK_SIZE = 256
BLE_MTU_PAYLOAD = 20


def divoom_sum32(data: bytes) -> int:
    return sum(data) & 0xFFFFFFFF


def build_packet(cmd: int, payload: bytes = b"") -> bytes:
    length = len(payload) + 3
    body = bytes([length & 0xFF, (length >> 8) & 0xFF, cmd & 0xFF]) + payload
    chk = sum(body) & 0xFFFF
    return b"\x01" + body + bytes([chk & 0xFF, (chk >> 8) & 0xFF]) + b"\x02"


async def send_chunked(client: BleakClient, pkt: bytes) -> None:
    for i in range(0, len(pkt), BLE_MTU_PAYLOAD):
        await client.write_gatt_char(CHR_WRITE, pkt[i : i + BLE_MTU_PAYLOAD], response=False)
        await asyncio.sleep(0.015)


async def run_ota(args: argparse.Namespace) -> int:
    data = args.firmware.read_bytes()
    total = len(data)
    sum32 = divoom_sum32(data)
    chunks = (total + CHUNK_SIZE - 1) // CHUNK_SIZE
    sha256 = hashlib.sha256(data).hexdigest().upper()

    print(f"Firmware : {args.firmware}")
    print(f"Size     : {total:,} bytes ({chunks} x {CHUNK_SIZE} B chunks)")
    print(f"Sum32    : 0x{sum32:08X} ({sum32})")
    print(f"SHA-256  : {sha256}")

    # Build OTA init payload matching SPP_APP_UPDATE_FILE_INFO: ver, size, sum, flag
    init_pl = struct.pack("<HIIB", args.version, total, sum32, args.flag)
    init_pkt = build_packet(0x98, init_pl)
    print(f"Init pkt : {init_pkt.hex(' ')}")

    if args.dry_run:
        print("\n[DRY-RUN] Validation complete. No BLE packets transmitted.")
        return 0

    if not args.addr:
        print("Error: --addr is required for live BLE transfer.", file=sys.stderr)
        return 1

    async with BleakClient(args.addr, timeout=15.0) as client:
        print(f"Connected to {args.addr} (MTU={client.mtu_size})")

        def on_rx(_, rx: bytearray):
            print(f"  [RX] {rx.hex(' ')}")

        await client.start_notify(CHR_NOTIFY, on_rx)
        await asyncio.sleep(0.2)

        # Send OTA init and wait for erase/ACK
        print("[TX] Sending OTA INIT (0x98)...")
        await send_chunked(client, init_pkt)
        await asyncio.sleep(2.0)

        for idx in range(chunks):
            chunk = data[idx * CHUNK_SIZE : (idx + 1) * CHUNK_SIZE]
            pkt = build_packet(0x99, struct.pack("<H", idx) + chunk)
            await send_chunked(client, pkt)
            if ((idx + 1) % 64) == 0 or (idx + 1) == chunks:
                print(f"  Sent chunk {idx + 1}/{chunks}")

        await asyncio.sleep(3.0)
        await client.stop_notify(CHR_NOTIFY)

    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Pixoo 16x16 BLE OTA uploader")
    ap.add_argument("firmware", type=Path, help="Firmware binary to validate/upload")
    ap.add_argument("--addr", help="BLE MAC address (e.g. 11:75:58:BC:02:8D)")
    ap.add_argument("--version", type=int, default=19, help="Numeric FW version (default: 19)")
    ap.add_argument("--flag", type=int, default=0, help="Target flag (0=PROG, 1=BIOS1)")
    ap.add_argument("--dry-run", action="store_true", help="Validate & print init packet only")
    args = ap.parse_args()
    return asyncio.run(run_ota(args))


if __name__ == "__main__":
    sys.exit(main())
