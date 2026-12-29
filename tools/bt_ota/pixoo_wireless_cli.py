#!/usr/bin/env python3
"""
Wireless Bluetooth LE Management CLI for Divoom Pixoo 16x16 (AK1052EN048 WOTA v1.0).

Communicates with the patched PROGV1.0.19 wireless handler (CMD 0xE0..0xE4)
over the ISSC/Divoom BLE GATT service without any physical SPI/UART cables.
"""
import argparse
import asyncio
import struct
import sys
from pathlib import Path
from typing import Optional

from bleak import BleakClient, BleakScanner

ISSC_WRITE_UUID = "49535343-8841-43f4-a8d4-ecbe34729bb3"
ISSC_NOTIFY_UUID = "49535343-1e4d-4bd9-ba61-23c647249616"

CMD_FLASH_READ = 0xE0
CMD_FLASH_ERASE = 0xE1
CMD_FLASH_WRITE = 0xE2
CMD_GET_INFO = 0xE3
CMD_REBOOT = 0xE4
CMD_LED_UART_TX = 0xE5
CMD_MEM_READ = 0xE6
CMD_MEM_WRITE = 0xE7
CMD_CALL_ADDR = 0xE8
CMD_COPY_B_TO_A = 0xE9

MAGIC = bytes([0xA5, 0x5A])
SWAP_MAGIC = bytes([0xDE, 0xAD])

STATUS_NAMES = {
    0x00: "OK",
    0xF9: "ERR_BAD_CHECKSUM",
    0xFA: "ERR_BAD_LEN",
    0xFB: "ERR_VERIFY_FAIL",
    0xFC: "ERR_BAD_MAGIC",
    0xFD: "ERR_OUT_OF_BOUNDS",
    0xFE: "ERR_PROTECTED",
}

# PFILE directory index (0x140000..0x14FFFF, 256 pages of 256 B) + data (0x150000..)
# Active index page is the last non-0xFF page in 0x1400..0x14FF.
# Entry format (5 bytes each, starting at offset 1):
#   <file_id:u8, sub_id:u8, pages:u8, start_rel_page:u16_le>
# Active BT config is file_id=0x01, sub_id=0x00 at page (0x1500 + start_rel_page).
PFILE_IDX_PAGE_START = 0x1400
PFILE_IDX_PAGE_END = 0x14FF
PFILE_DATA_PAGE_BASE = 0x1500
BT_REC_MAGIC = b"\x2c\x00\x00\x00"


def build_ble_frame(cmd: int, payload: bytes = b"") -> bytes:
    """
    Build a Divoom BLE frame (verified from AK1052 PROGV1.0.18 0x002122CE & 0x00211F68):
      0xFE 0xEF 0xAA 0x55 <len_lo> <len_hi> 0x00 <cmd> <payload...> <crc_lo> <crc_hi>
    where len = 1 (0x00 BLE prefix) + 1 (cmd) + len(payload) + 2 (crc),
    and crc = (len_lo + len_hi + sum(inner)) & 0xFFFF.
    """
    inner = bytes([0x00, cmd]) + payload
    length = len(inner) + 2
    header = struct.pack("<H", length)
    crc = (sum(header) + sum(inner)) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + header + inner + struct.pack("<H", crc)


class PixooWirelessClient:
    def __init__(self, address: str, timeout: float = 5.0):
        self.address = address
        self.timeout = timeout
        self.client: Optional[BleakClient] = None
        self._rx_buf = bytearray()
        self._queue: asyncio.Queue[tuple[int, bytes]] = asyncio.Queue()

    def _on_notify(self, _sender, data: bytearray) -> None:
        self._rx_buf.extend(data)
        self._parse_frames()

    def _parse_frames(self) -> None:
        while True:
            # Support both BLE framing (FE EF AA 55) and SPP framing (01 ... 02)
            idx_ble = self._rx_buf.find(b"\xfe\xef\xaa\x55")
            idx_spp = self._rx_buf.find(b"\x01")
            if idx_ble == -1 and idx_spp == -1:
                if len(self._rx_buf) > 3:
                    del self._rx_buf[:-3]
                return

            if idx_ble != -1 and (idx_spp == -1 or idx_ble <= idx_spp):
                if idx_ble > 0:
                    del self._rx_buf[:idx_ble]
                if len(self._rx_buf) < 8:
                    return
                frame_len = struct.unpack_from("<H", self._rx_buf, 4)[0]
                total_len = 4 + 2 + frame_len
                if frame_len < 3 or frame_len > 2048:
                    del self._rx_buf[:4]
                    continue
                if len(self._rx_buf) < total_len:
                    return
                raw = bytes(self._rx_buf[:total_len])
                del self._rx_buf[:total_len]

                body = raw[4:total_len - 2]
                rx_crc = struct.unpack_from("<H", raw, total_len - 2)[0]
                if rx_crc != (sum(body) & 0xFFFF):
                    continue
                inner = raw[6:total_len - 2]
            else:
                if idx_spp > 0:
                    del self._rx_buf[:idx_spp]
                if len(self._rx_buf) < 6:
                    return
                frame_len = struct.unpack_from("<H", self._rx_buf, 1)[0]
                total_len = 1 + 2 + frame_len + 1
                if frame_len < 3 or frame_len > 2048:
                    del self._rx_buf[0]
                    continue
                if len(self._rx_buf) < total_len:
                    return
                if self._rx_buf[total_len - 1] != 0x02:
                    del self._rx_buf[0]
                    continue
                raw = bytes(self._rx_buf[:total_len])
                del self._rx_buf[:total_len]

                body = raw[1:total_len - 3]
                rx_crc = struct.unpack_from("<H", raw, total_len - 3)[0]
                if rx_crc != (sum(body) & 0xFFFF):
                    continue
                inner = raw[3:total_len - 3]

            # Inner may be [0x04, cmd, 0x55, ...] or [0x00, cmd, 0x55, ...] or [cmd, 0x55, ...]
            if len(inner) >= 2 and inner[0] in (0x00, 0x04) and inner[1] in range(0xE0, 0xF0):
                payload = inner[2:]
                if payload and payload[0] == 0x55:
                    payload = payload[1:]
                self._queue.put_nowait((inner[1], payload))
            elif len(inner) >= 1:
                payload = inner[1:]
                if payload and payload[0] == 0x55:
                    payload = payload[1:]
                self._queue.put_nowait((inner[0], payload))

    async def __aenter__(self):
        self.client = BleakClient(self.address, timeout=15.0)
        await self.client.connect()
        await self.client.start_notify(ISSC_NOTIFY_UUID, self._on_notify)
        return self

    async def __aexit__(self, exc_type, exc, tb):
        if self.client and self.client.is_connected:
            try:
                await self.client.stop_notify(ISSC_NOTIFY_UUID)
            except Exception:
                pass
            await self.client.disconnect()

    async def send_cmd(self, cmd: int, payload: bytes = b"", expect_reply: bool = True) -> tuple[int, bytes]:
        while not self._queue.empty():
            self._queue.get_nowait()
        frame = build_ble_frame(cmd, payload)
        # Chunk writes safely to <= 128 bytes for Windows BLE GATT compatibility
        chunk_size = 128
        for off in range(0, len(frame), chunk_size):
            await self.client.write_gatt_char(
                ISSC_WRITE_UUID, frame[off:off + chunk_size], response=False
            )
            if off + chunk_size < len(frame):
                await asyncio.sleep(0.015)

        if not expect_reply:
            return (cmd, b"")

        deadline = asyncio.get_event_loop().time() + self.timeout
        while True:
            rem = deadline - asyncio.get_event_loop().time()
            if rem <= 0:
                raise TimeoutError(f"Timed out waiting for reply to CMD 0x{cmd:02X}")
            rx_cmd, rx_data = await asyncio.wait_for(self._queue.get(), timeout=rem)
            if rx_cmd == cmd:
                return (rx_cmd, rx_data)

    async def get_info(self) -> dict:
        _, resp = await self.send_cmd(CMD_GET_INFO)
        if len(resp) < 15 or resp[0] != 0:
            raise RuntimeError(f"GET_INFO failed: {resp.hex()}")
        ver_maj, ver_min = resp[1], resp[2]
        magic = resp[3:7].decode("ascii", errors="replace")
        flash_size, slot_a_start, slot_a_end = struct.unpack_from("<IHH", resp, 7)
        return {
            "version": f"{ver_maj}.{ver_min}",
            "magic": magic,
            "flash_size": flash_size,
            "slot_a_protected_sectors": (slot_a_start, slot_a_end),
        }

    async def read_flash(self, addr: int, length: int) -> bytes:
        out = bytearray()
        cur = addr
        end = addr + length
        while cur < end:
            page = cur >> 8
            off = cur & 0xFF
            chunk = min(64, 256 - off, end - cur)
            req = struct.pack("<HBB", page, off, chunk)
            _, resp = await self.send_cmd(CMD_FLASH_READ, req)
            if len(resp) < 4 + chunk or resp[0] != 0:
                st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
                raise RuntimeError(f"FLASH_READ failed at 0x{cur:06X}: {st}")
            out.extend(resp[4:4 + chunk])
            cur += chunk
        return bytes(out)

    async def erase_sector(self, sector: int) -> None:
        req = struct.pack("<H", sector) + MAGIC
        _, resp = await self.send_cmd(CMD_FLASH_ERASE, req)
        if len(resp) < 3 or resp[0] != 0:
            st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
            raise RuntimeError(f"FLASH_ERASE failed at sector 0x{sector:03X}: {st}")

    async def write_page(self, page: int, data: bytes) -> None:
        if len(data) != 256:
            raise ValueError("Page data must be exactly 256 bytes")
        req = struct.pack("<H", page) + MAGIC + data
        _, resp = await self.send_cmd(CMD_FLASH_WRITE, req)
        if len(resp) < 3 or resp[0] != 0:
            st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
            raise RuntimeError(f"FLASH_WRITE failed at page 0x{page:04X}: {st}")

    async def reboot(self) -> None:
        _, resp = await self.send_cmd(CMD_REBOOT, MAGIC)
        if len(resp) < 1 or resp[0] != 0:
            raise RuntimeError(f"REBOOT rejected: {resp.hex()}")

    async def mem_read(self, addr: int, length: int) -> bytes:
        out = bytearray()
        cur = addr
        end = addr + length
        while cur < end:
            chunk = min(64, end - cur)
            req = struct.pack("<IB", cur, chunk)
            _, resp = await self.send_cmd(CMD_MEM_READ, req)
            if len(resp) < 1 + chunk or resp[0] != 0:
                st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
                raise RuntimeError(f"MEM_READ failed at 0x{cur:08X}: {st}")
            out.extend(resp[1:1 + chunk])
            cur += chunk
        return bytes(out)

    async def mem_write(self, addr: int, data: bytes) -> None:
        if not (1 <= len(data) <= 64):
            raise ValueError("mem_write length must be 1..64 bytes")
        req = struct.pack("<I", addr) + MAGIC + bytes([len(data)]) + data
        _, resp = await self.send_cmd(CMD_MEM_WRITE, req)
        if len(resp) < 1 or resp[0] != 0:
            st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
            raise RuntimeError(f"MEM_WRITE failed at 0x{addr:08X}: {st}")

    async def call_addr(self, fn_addr: int, r0: int = 0, r1: int = 0, r2: int = 0, r3: int = 0) -> int:
        req = struct.pack("<IIIII", fn_addr, r0, r1, r2, r3) + MAGIC
        _, resp = await self.send_cmd(CMD_CALL_ADDR, req)
        if len(resp) < 5 or resp[0] != 0:
            st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
            raise RuntimeError(f"CALL_ADDR failed at 0x{fn_addr:08X}: {st}")
        return struct.unpack_from("<I", resp, 1)[0]

    async def copy_b_to_a(self, sector_count: int, expected_sum32: int) -> None:
        req = struct.pack("<HI", sector_count, expected_sum32) + SWAP_MAGIC
        _, resp = await self.send_cmd(CMD_COPY_B_TO_A, req)
        if len(resp) < 1 or resp[0] != 0:
            st = STATUS_NAMES.get(resp[0] if resp else 0xFF, hex(resp[0] if resp else 0xFF))
            raise RuntimeError(f"COPY_B_TO_A failed: {st} ({resp.hex()})")


async def find_pixoo_address(explicit_addr: Optional[str]) -> str:
    if explicit_addr:
        return explicit_addr
    print("Scanning for Pixoo BLE device...")
    devices = await BleakScanner.discover(timeout=6.0)
    for d in devices:
        name = (d.name or "").strip()
        if any(k in name.lower() for k in ("pixoo", "ecb-pixo", "divoom")):
            print(f"Found: {name} ({d.address})")
            return d.address
    raise RuntimeError("No Pixoo BLE device found. Pass --address XX:XX:XX:XX:XX:XX.")


async def find_latest_bt_record(cli: PixooWirelessClient) -> tuple[int, str, str]:
    """Binary-search PFILE index (0x1400..0x14FF) to locate active file_id=0x01 BT config."""
    lo, hi = PFILE_IDX_PAGE_START, PFILE_IDX_PAGE_END
    last_idx = None
    while lo <= hi:
        mid = (lo + hi) // 2
        b = await cli.read_flash(mid << 8, 1)
        if b[0] != 0xFF:
            last_idx = mid
            lo = mid + 1
        else:
            hi = mid - 1
    if last_idx is None:
        raise RuntimeError("PFILE index (0x140000..0x14FFFF) is empty")

    # Read index page entries (up to 50 entries fit in 256 B; read first 128 B = 25 entries)
    idx_data = await cli.read_flash(last_idx << 8, 128)
    cnt = min(idx_data[0], 25)
    for i in range(cnt):
        fid, sub, _pages, rel_pg = struct.unpack_from("<BBBH", idx_data, 1 + i * 5)
        if fid == 0x01 and sub == 0x00:
            addr = (PFILE_DATA_PAGE_BASE + rel_pg) << 8
            rec = await cli.read_flash(addr, 68)
            if rec[:4] != BT_REC_MAGIC:
                raise RuntimeError(f"Unexpected BT record magic at 0x{addr:06X}: {rec[:4].hex()}")
            br = rec[4:36].split(b"\x00", 1)[0].decode("ascii", errors="replace")
            le = rec[36:68].split(b"\x00", 1)[0].decode("ascii", errors="replace")
            return (addr, br, le)
    raise RuntimeError(f"file_id=0x01 not found in active PFILE index page 0x{last_idx:04X}")


async def cmd_set_name(cli: PixooWirelessClient, new_name: str, do_reboot: bool) -> None:
    raw_name = new_name.encode("ascii")
    if not (1 <= len(raw_name) <= 31):
        raise ValueError("Bluetooth name must be 1..31 ASCII characters")
    padded = raw_name + b"\x00" * (32 - len(raw_name))

    print("Locating newest PFILE BT config record...")
    rec_addr, cur_br, cur_le = await find_latest_bt_record(cli)
    sec = rec_addr >> 12
    sec_off = rec_addr & 0xFFF
    print(f"  Active record @ 0x{rec_addr:06X} (sector 0x{sec:03X}): BR='{cur_br}' BLE='{cur_le}' -> '{new_name}'")

    print(f"Reading PFILE sector 0x{sec:03X} (0x{sec << 12:06X}, 4096 B)...")
    sector_data = bytearray(await cli.read_flash(sec << 12, 4096))
    if sector_data[sec_off:sec_off + 4] != BT_REC_MAGIC:
        raise RuntimeError(f"Record header mismatch at 0x{rec_addr:06X}")

    sector_data[sec_off + 4:sec_off + 36] = padded
    sector_data[sec_off + 36:sec_off + 68] = padded

    print(f"Erasing sector 0x{sec:03X}...")
    await cli.erase_sector(sec)
    buf = bytes(sector_data)
    for p in range(16):
        page_idx = (sec << 4) + p
        await cli.write_page(page_idx, buf[p * 256:(p + 1) * 256])
    print(f"  Wrote & verified 16/16 pages for sector 0x{sec:03X}.")

    if do_reboot:
        print("Sending wireless REBOOT (CMD 0xE4)...")
        await cli.reboot()
        print("Done! Power the device back on if it entered standby; it will advertise the new name.")


async def async_main(args) -> int:
    addr = await find_pixoo_address(args.address)
    async with PixooWirelessClient(addr) as cli:
        if args.cmd == "info":
            info = await cli.get_info()
            print(f"WOTA Info: {info}")
        elif args.cmd == "read":
            start = int(args.addr, 0)
            length = int(args.length, 0)
            data = await cli.read_flash(start, length)
            if args.output:
                Path(args.output).write_bytes(data)
                print(f"Saved {len(data)} bytes from 0x{start:06X} to {args.output}")
            else:
                for off in range(0, len(data), 16):
                    chunk = data[off:off + 16]
                    hex_str = " ".join(f"{b:02X}" for b in chunk)
                    asc_str = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
                    print(f"0x{start + off:06X}: {hex_str:<47}  {asc_str}")
        elif args.cmd == "get-name":
            rec_addr, br, le = await find_latest_bt_record(cli)
            print(f"Active BT Record @ 0x{rec_addr:06X}: BR/EDR='{br}', BLE='{le}'")
        elif args.cmd == "set-name":
            await cmd_set_name(cli, args.name, not args.no_reboot)
        elif args.cmd == "reboot":
            await cli.reboot()
            print("Reboot command acknowledged.")
        elif args.cmd == "mem-read":
            start = int(args.addr, 0)
            length = int(args.length, 0)
            data = await cli.mem_read(start, length)
            for off in range(0, len(data), 16):
                chunk = data[off:off + 16]
                hex_str = " ".join(f"{b:02X}" for b in chunk)
                asc_str = "".join(chr(b) if 32 <= b < 127 else "." for b in chunk)
                print(f"0x{start + off:08X}: {hex_str:<47}  {asc_str}")
        elif args.cmd == "call":
            fn = int(args.fn_addr, 0)
            r0 = int(args.r0, 0)
            r1 = int(args.r1, 0)
            r2 = int(args.r2, 0)
            r3 = int(args.r3, 0)
            ret = await cli.call_addr(fn, r0, r1, r2, r3)
            print(f"CALL 0x{fn:08X} -> r0 = 0x{ret:08X} ({ret})")
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Pixoo 16x16 Wireless Bluetooth Management CLI")
    ap.add_argument("--address", "-a", help="BLE MAC address (auto-discovers if omitted)")
    sub = ap.add_subparsers(dest="cmd", required=True)

    sub.add_parser("info", help="Query WOTA handler version and protection bounds")

    p_read = sub.add_parser("read", help="Read arbitrary SPI Flash bytes wirelessly")
    p_read.add_argument("addr", help="Start address (hex or dec, e.g. 0x152904)")
    p_read.add_argument("length", help="Byte count (e.g. 64)")
    p_read.add_argument("-o", "--output", help="Optional file to save binary output")

    sub.add_parser("get-name", help="Read current Bluetooth BR/EDR and BLE names")

    p_name = sub.add_parser("set-name", help="Change Bluetooth name wirelessly in PFILE")
    p_name.add_argument("name", help="New ASCII Bluetooth name (1..31 chars)")
    p_name.add_argument("--no-reboot", action="store_true", help="Do not reboot after updating")

    sub.add_parser("reboot", help="Reboot AK1052EN048 wirelessly")

    p_mr = sub.add_parser("mem-read", help="Read live RAM/MMIO/Flash memory (WOTA v1.3)")
    p_mr.add_argument("addr", help="Address (hex, e.g. 0x00200000)")
    p_mr.add_argument("length", help="Byte count")

    p_call = sub.add_parser("call", help="Invoke Thumb/ARM function wirelessly (WOTA v1.3)")
    p_call.add_argument("fn_addr", help="Function address (set bit 0 for Thumb)")
    p_call.add_argument("r0", nargs="?", default="0")
    p_call.add_argument("r1", nargs="?", default="0")
    p_call.add_argument("r2", nargs="?", default="0")
    p_call.add_argument("r3", nargs="?", default="0")

    args = ap.parse_args()
    return asyncio.run(async_main(args))


if __name__ == "__main__":
    sys.exit(main())
