#!/usr/bin/env python3
"""
Wireless BLE Controller & OTA Foundation for Divoom Pixoo 16x16 (AK1052EN048)

Uses the ISSC/Microchip Transparent UART BLE service:
  Service : 49535343-fe7d-4ae5-8fa9-9fafd205e455
  Notify  : 49535343-1e4d-4bd9-ba61-23c647249616
  Write   : 49535343-8841-43f4-a8d4-ecbe34729bb3

Divoom SPP/BLE Framing:
  0x01 | LEN_LO | LEN_HI | CMD | PAYLOAD... | CHK_LO | CHK_HI | 0x02
  where LEN = len(PAYLOAD) + 3, CHK = sum(LEN_LO .. last PAYLOAD) & 0xFFFF

Requires: pip install bleak
"""

import argparse
import asyncio
import sys
from bleak import BleakClient, BleakScanner

SVC_UART   = "49535343-fe7d-4ae5-8fa9-9fafd205e455"
CHR_NOTIFY = "49535343-1e4d-4bd9-ba61-23c647249616"
CHR_WRITE  = "49535343-8841-43f4-a8d4-ecbe34729bb3"


def build_packet(cmd: int, payload: bytes = b"") -> bytes:
    length = len(payload) + 3
    body = bytes([length & 0xFF, (length >> 8) & 0xFF, cmd & 0xFF]) + payload
    chk = sum(body) & 0xFFFF
    return b"\x01" + body + bytes([chk & 0xFF, (chk >> 8) & 0xFF]) + b"\x02"


async def find_device(target: str | None) -> str:
    if target:
        return target
    print("Scanning for Pixoo BLE device...")
    devs = await BleakScanner.discover(timeout=6.0)
    for d in devs:
        if d.name and "pixoo" in d.name.lower():
            print(f"Found: {d.name} ({d.address})")
            return d.address
    raise RuntimeError("No Pixoo device found during BLE scan. Pass --addr explicitly.")


async def run_cli(args: argparse.Namespace) -> int:
    addr = await find_device(args.addr)
    async with BleakClient(addr, timeout=15.0) as client:
        print(f"Connected to {addr}")

        if args.info:
            for uuid, label in [
                ("00002a00-0000-1000-8000-00805f9b34fb", "Device Name"),
                ("00002a29-0000-1000-8000-00805f9b34fb", "Manufacturer"),
                ("00002a24-0000-1000-8000-00805f9b34fb", "Model"),
                ("00002a26-0000-1000-8000-00805f9b34fb", "FW Revision"),
                ("00002a27-0000-1000-8000-00805f9b34fb", "HW Revision"),
            ]:
                try:
                    val = await client.read_gatt_char(uuid)
                    print(f"  {label:14s}: {val.decode('utf-8', 'ignore')}")
                except Exception:
                    pass

        rx_buf = []

        def on_rx(_, data: bytearray):
            rx_buf.append(bytes(data))
            print(f"  [RX] {data.hex(' ')}")

        if args.brightness is not None or args.raw is not None:
            await client.start_notify(CHR_NOTIFY, on_rx)
            await asyncio.sleep(0.2)

            if args.brightness is not None:
                lvl = max(0, min(100, args.brightness))
                pkt = build_packet(0x74, bytes([lvl]))
                print(f"[TX] SET_BRIGHTNESS {lvl}%: {pkt.hex(' ')}")
                await client.write_gatt_char(CHR_WRITE, pkt, response=False)
                await asyncio.sleep(0.8)

            if args.raw is not None:
                cmd_id = int(args.raw[0], 0)
                pl = bytes.fromhex("".join(args.raw[1:])) if len(args.raw) > 1 else b""
                pkt = build_packet(cmd_id, pl)
                print(f"[TX] CMD 0x{cmd_id:02X}: {pkt.hex(' ')}")
                await client.write_gatt_char(CHR_WRITE, pkt, response=False)
                await asyncio.sleep(1.0)

            await client.stop_notify(CHR_NOTIFY)

    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Divoom Pixoo 16x16 BLE controller")
    ap.add_argument("--addr", help="BLE MAC address (e.g. XX:XX:XX:XX:XX:XX)")
    ap.add_argument("--info", action="store_true", help="Read GATT Device Information")
    ap.add_argument("--brightness", type=int, help="Set brightness 0..100%% (CMD 0x74)")
    ap.add_argument("--raw", nargs="+", help="Send raw command: CMD_HEX [PAYLOAD_HEX]")
    args = ap.parse_args()
    return asyncio.run(run_cli(args))


if __name__ == "__main__":
    sys.exit(main())
