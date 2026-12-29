#!/usr/bin/env python3
"""
Optional PC Power Sync for Divoom Pixoo 16x16 (pixoo16-plus / WOTA v1.2+).

Turns the 16x16 LED matrix ON (CMD 0x02 0x01) when your PC boots/wakes and
OFF (CMD 0x02 0x00) when your PC shuts down/sleeps—while keeping AK1052 BLE
alive so the next PC boot can wake the display automatically without touching
the physical power button.

Note: For best results, disable the stock auto-power-off timer once:
  python tools/bt_ota/pixoo_wireless_cli.py call 0x002211AD 0
"""
import argparse
import asyncio
import struct
import sys
from typing import Optional

from bleak import BleakClient, BleakScanner

ISSC_WRITE_UUID = "49535343-8841-43f4-a8d4-ecbe34729bb3"
ISSC_NOTIFY_UUID = "49535343-1e4d-4bd9-ba61-23c647249616"
CMD_LED_UART_TX = 0xE5


def build_ble_frame(cmd: int, payload: bytes) -> bytes:
    inner = bytes([0x00, cmd]) + payload
    header = struct.pack("<H", len(inner) + 2)
    crc = (sum(header) + sum(inner)) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + header + inner + struct.pack("<H", crc)


def build_display_cmd(cmd: int, val: int) -> bytes:
    gd32_pkt = b"\xaa" + struct.pack("<HBB", 1, cmd, val & 0xFF) + b"\xbb"
    return build_ble_frame(CMD_LED_UART_TX, struct.pack("<H", len(gd32_pkt)) + gd32_pkt)


async def find_pixoo(explicit: Optional[str]) -> str:
    if explicit:
        return explicit
    for d in await BleakScanner.discover(timeout=6.0):
        name = (d.name or "").lower()
        if any(k in name for k in ("pixoo", "pixo", "divoom")):
            return d.address
    raise RuntimeError("No Pixoo BLE device found. Pass --address XX:XX:XX:XX:XX:XX.")


async def set_display(address: Optional[str], on: bool, brightness: Optional[int] = None) -> None:
    addr = await find_pixoo(address)
    async with BleakClient(addr, timeout=12.0) as client:
        await client.start_notify(ISSC_NOTIFY_UUID, lambda _s, _d: None)
        try:
            await client.write_gatt_char(
                ISSC_WRITE_UUID, build_display_cmd(0x02, 1 if on else 0), response=False
            )
            await asyncio.sleep(0.08)
            if on and brightness is not None:
                await client.write_gatt_char(
                    ISSC_WRITE_UUID, build_display_cmd(0x01, max(0, min(100, brightness))), response=False
                )
                await asyncio.sleep(0.08)
        finally:
            try:
                await client.stop_notify(ISSC_NOTIFY_UUID)
            except Exception:
                pass
    print(f"Pixoo ({addr}) display -> {'ON' if on else 'OFF'}")


def main() -> int:
    ap = argparse.ArgumentParser(description="Optional PC <-> Pixoo 16x16 display power sync")
    ap.add_argument("action", choices=["on", "off"], help="Turn Pixoo display ON or OFF")
    ap.add_argument("-a", "--address", help="BLE MAC address (auto-discovers if omitted)")
    ap.add_argument("--brightness", type=int, default=None, help="Optional brightness (0..100) on ON")
    args = ap.parse_args()
    asyncio.run(set_display(args.address, args.action == "on", args.brightness))
    return 0


if __name__ == "__main__":
    sys.exit(main())
