#!/usr/bin/env python3
"""
Pixoo 16x16 Pixel Studio - Local Web Server + BLE Bridge (WOTA v1.2+ CMD 0xE5).

Serves a sleek browser-based 16x16 pixel art editor at http://localhost:8080
and pushes raw 24-bit RGB888 frames (CMD 0x10), brightness (CMD 0x01), and
display power (CMD 0x02) straight to GD32F130F4P6TR over Bluetooth LE.

Usage:
  python tools/pixel_studio/server.py
  python tools/pixel_studio/server.py --port 8080 --address XX:XX:XX:XX:XX:XX
"""
import argparse
import asyncio
import json
import struct
import threading
import webbrowser
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Optional

from bleak import BleakClient, BleakScanner

ISSC_WRITE_UUID = "49535343-8841-43f4-a8d4-ecbe34729bb3"
ISSC_NOTIFY_UUID = "49535343-1e4d-4bd9-ba61-23c647249616"
CMD_LED_UART_TX = 0xE5

WEB_DIR = Path(__file__).resolve().parent
BLE_LOCK = threading.Lock()
CLI_ADDRESS: Optional[str] = None


def build_ble_frame(cmd: int, payload: bytes) -> bytes:
    inner = bytes([0x00, cmd]) + payload
    header = struct.pack("<H", len(inner) + 2)
    crc = (sum(header) + sum(inner)) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + header + inner + struct.pack("<H", crc)


def wrap_uart_tx(raw: bytes) -> bytes:
    return build_ble_frame(CMD_LED_UART_TX, struct.pack("<H", len(raw)) + raw)


async def find_pixoo(explicit: Optional[str]) -> str:
    if explicit:
        return explicit
    for d in await BleakScanner.discover(timeout=5.0):
        name = (d.name or "").lower()
        if any(k in name for k in ("pixoo", "pixo", "divoom")):
            return d.address
    raise RuntimeError("No Pixoo BLE device found.")


async def send_gd32_stream(raw_uart: bytes, address: Optional[str], chunk_size: int = 200) -> str:
    addr = await find_pixoo(address)
    async with BleakClient(addr, timeout=12.0) as client:
        await client.start_notify(ISSC_NOTIFY_UUID, lambda _s, _d: None)
        try:
            for off in range(0, len(raw_uart), chunk_size):
                chunk = raw_uart[off:off + chunk_size]
                frame = wrap_uart_tx(chunk)
                # Write in <= 128 B BLE chunks for Windows GATT stability
                for b_off in range(0, len(frame), 128):
                    await client.write_gatt_char(
                        ISSC_WRITE_UUID, frame[b_off:b_off + 128], response=False
                    )
                    if b_off + 128 < len(frame):
                        await asyncio.sleep(0.012)
                await asyncio.sleep(0.03)
        finally:
            try:
                await client.stop_notify(ISSC_NOTIFY_UUID)
            except Exception:
                pass
    return addr


class StudioHandler(BaseHTTPRequestHandler):
    def log_message(self, fmt, *args):
        print(f"[HTTP] {fmt % args}")

    def _send_json(self, code: int, obj: dict):
        body = json.dumps(obj).encode("utf-8")
        self.send_response(code)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            html = (WEB_DIR / "index.html").read_bytes()
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(html)))
            self.end_headers()
            self.wfile.write(html)
            return
        self.send_error(404)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        try:
            payload = json.loads(self.rfile.read(length).decode("utf-8")) if length else {}
        except Exception as exc:
            self._send_json(400, {"ok": False, "error": f"Bad JSON: {exc}"})
            return

        with BLE_LOCK:
            try:
                if self.path == "/api/frame":
                    pixels = payload.get("pixels", [])
                    if len(pixels) != 256:
                        raise ValueError("pixels must have 256 [r,g,b] entries")
                    rgb = bytearray()
                    for r, g, b in pixels:
                        rgb.extend((int(r) & 0xFF, int(g) & 0xFF, int(b) & 0xFF))
                    pkt = b"\xaa" + struct.pack("<HB", 768, 0x10) + bytes(rgb) + b"\xbb"
                    addr = asyncio.run(send_gd32_stream(pkt, payload.get("address") or CLI_ADDRESS))
                    self._send_json(200, {"ok": True, "address": addr})
                elif self.path == "/api/brightness":
                    val = max(0, min(100, int(payload.get("value", 80))))
                    pkt = b"\xaa" + struct.pack("<HBB", 1, 0x01, val) + b"\xbb"
                    addr = asyncio.run(send_gd32_stream(pkt, payload.get("address") or CLI_ADDRESS))
                    self._send_json(200, {"ok": True, "address": addr, "value": val})
                elif self.path == "/api/power":
                    on = 1 if payload.get("on", True) else 0
                    pkt = b"\xaa" + struct.pack("<HBB", 1, 0x02, on) + b"\xbb"
                    addr = asyncio.run(send_gd32_stream(pkt, payload.get("address") or CLI_ADDRESS))
                    self._send_json(200, {"ok": True, "address": addr, "on": bool(on)})
                else:
                    self._send_json(404, {"ok": False, "error": "Unknown endpoint"})
            except Exception as exc:
                self._send_json(500, {"ok": False, "error": str(exc)})


def main() -> int:
    global CLI_ADDRESS
    ap = argparse.ArgumentParser(description="Pixoo 16x16 Web Pixel Studio")
    ap.add_argument("--port", type=int, default=8080)
    ap.add_argument("-a", "--address", default=None, help="Optional BLE MAC address")
    ap.add_argument("--no-browser", action="store_true")
    args = ap.parse_args()
    CLI_ADDRESS = args.address

    srv = ThreadingHTTPServer(("127.0.0.1", args.port), StudioHandler)
    url = f"http://127.0.0.1:{args.port}/"
    print(f"Pixoo 16x16 Pixel Studio running at {url}")
    if not args.no_browser:
        webbrowser.open(url)
    try:
        srv.serve_forever()
    except KeyboardInterrupt:
        print("\nStopping server...")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
