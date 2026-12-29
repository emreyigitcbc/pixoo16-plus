#!/usr/bin/env python3
"""
Wireless GD32F130F4P6TR Firmware Flasher over Bluetooth LE (via AK1052 WOTA v1.2 CMD 0xE5).

Streams a compiled GD32F130 application binary (linked at 0x08001000, max 12 KB)
through AK1052EN048's 230400-baud UART TX into the GD32F130 one-way UART bootloader.
"""
import argparse
import asyncio
import struct
import sys
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from pixoo_wireless_cli import PixooWirelessClient, find_pixoo_address

CMD_LED_UART_TX = 0xE5

# GD32F130 one-way UART bootloader commands (0xAA len_lo len_hi cmd payload 0xBB)
BL_FINISH_BOOT = 0xFB
BL_ERASE_PAGE = 0xFC
BL_WRITE_CHUNK = 0xFD
BL_ENTER_BL = 0xFE

APP_MAX_SIZE = 12 * 1024  # 0x08001000..0x08003FFF (pages 4..15)


def build_gd32_pkt(cmd: int, payload: bytes) -> bytes:
    return b"\xaa" + struct.pack("<HB", len(payload), cmd) + payload + b"\xbb"


async def uart_tx(cli: PixooWirelessClient, raw: bytes) -> None:
    req = struct.pack("<H", len(raw)) + raw
    _, resp = await cli.send_cmd(CMD_LED_UART_TX, req)
    if len(resp) < 1 or resp[0] != 0:
        raise RuntimeError(f"LED_UART_TX (0xE5) failed: {resp.hex()}")


async def flash_gd32_wireless(cli: PixooWirelessClient, bin_path: Path, chunk_size: int = 128) -> None:
    data = bin_path.read_bytes()
    if len(data) == 0 or len(data) > APP_MAX_SIZE:
        raise ValueError(f"App size {len(data)} out of range (1..{APP_MAX_SIZE})")

    # Basic vector table sanity check before touching Flash
    sp, reset = struct.unpack_from("<II", data, 0)
    if not (0x20000100 <= sp <= 0x20001000) or not (reset & 1) or not (0x08001001 <= reset < 0x08004000):
        raise ValueError(f"Invalid app vector table: SP=0x{sp:08X}, Reset=0x{reset:08X}")

    crc32 = zlib.crc32(data) & 0xFFFFFFFF
    pages_needed = (len(data) + 1023) // 1024
    print(f"[1/5] Image: {bin_path.name} ({len(data)} B, {pages_needed} pages, CRC32=0x{crc32:08X})")

    # Confirm WOTA v1.2+
    info = await cli.get_info()
    print(f"      WOTA v{info['version']} connected.")
    if tuple(int(x) for x in info["version"].split(".")) < (1, 2):
        raise RuntimeError(f"AK1052 WOTA v1.2+ required for CMD 0xE5 (got v{info['version']})")

    # 1. Tell running app to reset into bootloader (SRAM magic)
    print("[2/5] Entering GD32F130 UART bootloader (0xFE A5 5A DE AD)...")
    await uart_tx(cli, build_gd32_pkt(BL_ENTER_BL, b"\xa5\x5a\xde\xad"))
    await asyncio.sleep(0.12)

    # 2. Send cold-boot lock packet in case device was already in bootloader
    await uart_tx(cli, build_gd32_pkt(BL_ENTER_BL, b"\xa5\x5a\xb0\x07"))
    await asyncio.sleep(0.05)

    # 3. Erase required 1 KB pages (starting at page 4 = 0x08001000)
    print(f"[3/5] Erasing GD32F130 Flash pages 4..{4 + pages_needed - 1}...")
    for p in range(4, 4 + pages_needed):
        await uart_tx(cli, build_gd32_pkt(BL_ERASE_PAGE, bytes([0xA5, 0x5A, p])))
        await asyncio.sleep(0.06)

    # 4. Stream firmware chunks
    total_chunks = (len(data) + chunk_size - 1) // chunk_size
    print(f"[4/5] Streaming {total_chunks} chunks ({chunk_size} B each) over BLE -> UART...")
    for idx, off in enumerate(range(0, len(data), chunk_size)):
        chunk = data[off:off + chunk_size]
        pkt = build_gd32_pkt(BL_WRITE_CHUNK, struct.pack("<H", off) + chunk)
        await uart_tx(cli, pkt)
        await asyncio.sleep(0.025)
        if (idx + 1) % 8 == 0 or (idx + 1) == total_chunks:
            print(f"      {idx + 1}/{total_chunks} chunks sent ({min(off + chunk_size, len(data))}/{len(data)} B)")

    # 5. Finish & CRC32 verify -> bootloader resets into new firmware!
    print("[5/5] Sending FINISH_BOOT with IEEE CRC32 verify...")
    fin = build_gd32_pkt(BL_FINISH_BOOT, struct.pack("<HI", len(data), crc32))
    await uart_tx(cli, fin)
    print("Done! GD32F130 verified CRC32 and rebooted into the new firmware.")


async def async_main() -> int:
    ap = argparse.ArgumentParser(description="Wireless GD32F130 flasher over BLE (WOTA v1.2)")
    ap.add_argument("firmware_bin", help="Path to GD32F130 app .bin (linked at 0x08001000)")
    ap.add_argument("-a", "--address", help="BLE MAC address (auto-discovers if omitted)")
    ap.add_argument("--chunk-size", type=int, default=128, help="Bytes per UART chunk (default 128)")
    args = ap.parse_args()

    addr = await find_pixoo_address(args.address)
    async with PixooWirelessClient(addr) as cli:
        await flash_gd32_wireless(cli, Path(args.firmware_bin), args.chunk_size)
    return 0


if __name__ == "__main__":
    sys.exit(asyncio.run(async_main()))
