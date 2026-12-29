#!/usr/bin/env python3
"""
Silent Windowless PC <-> Pixoo 16x16 Power Sync Daemon (Windows).

Run with `pythonw.exe` (zero console window).
Hooks native Win32 power & session lifecycle events:
  - Logon / Startup          -> Display ON  (CMD 0x02 0x01 + brightness)
  - Sleep (PBT_APMSUSPEND)   -> Display OFF (CMD 0x02 0x00)
  - Wake  (PBT_APMRESUME*)   -> Display ON  (CMD 0x02 0x01 + brightness)
  - Shutdown / Restart       -> Uses ShutdownBlockReasonCreate so Windows waits
    (WM_QUERYENDSESSION)        (~1s) while BLE sends Display OFF, then releases.

Caches the discovered BLE MAC address in %LOCALAPPDATA%/pixoo16_power_sync.json
so shutdown/sleep/wake commands skip scanning and complete in ~0.8 seconds.
"""
import argparse
import asyncio
import ctypes
from ctypes import wintypes
import json
import logging
import os
from pathlib import Path
import struct
import sys
import threading
import time
from typing import Optional

from bleak import BleakClient, BleakScanner

ISSC_WRITE_UUID = "49535343-8841-43f4-a8d4-ecbe34729bb3"
ISSC_NOTIFY_UUID = "49535343-1e4d-4bd9-ba61-23c647249616"
CMD_LED_UART_TX = 0xE5

LOCAL_APP = Path(os.environ.get("LOCALAPPDATA", Path.home()))
CACHE_FILE = LOCAL_APP / "pixoo16_power_sync.json"
LOG_FILE = LOCAL_APP / "pixoo16_power_sync.log"

logging.basicConfig(
    filename=str(LOG_FILE),
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(message)s",
)
log = logging.getLogger("pixoo_power")

# Win32 constants
WM_QUERYENDSESSION = 0x0011
WM_ENDSESSION = 0x0016
WM_POWERBROADCAST = 0x0218
WM_DESTROY = 0x0002
PBT_APMSUSPEND = 0x0004
PBT_APMRESUMESUSPEND = 0x0007
PBT_APMRESUMEAUTOMATIC = 0x0012
HWND_TOP = 0


def build_ble_frame(cmd: int, payload: bytes) -> bytes:
    inner = bytes([0x00, cmd]) + payload
    header = struct.pack("<H", len(inner) + 2)
    crc = (sum(header) + sum(inner)) & 0xFFFF
    return b"\xfe\xef\xaa\x55" + header + inner + struct.pack("<H", crc)


def build_display_cmd(cmd: int, val: int) -> bytes:
    gd32_pkt = b"\xaa" + struct.pack("<HBB", 1, cmd, val & 0xFF) + b"\xbb"
    return build_ble_frame(CMD_LED_UART_TX, struct.pack("<H", len(gd32_pkt)) + gd32_pkt)


def load_cached_addr() -> Optional[str]:
    try:
        if CACHE_FILE.exists():
            return json.loads(CACHE_FILE.read_text(encoding="utf-8")).get("address")
    except Exception:
        pass
    return None


def save_cached_addr(addr: str) -> None:
    try:
        CACHE_FILE.write_text(json.dumps({"address": addr}), encoding="utf-8")
    except Exception:
        pass


class PowerController:
    def __init__(self, explicit_addr: Optional[str], brightness: int):
        self.explicit_addr = explicit_addr
        self.brightness = max(0, min(100, brightness))
        self._lock = threading.Lock()
        self._last_state: Optional[bool] = None
        self._last_ts: float = 0.0

    async def _discover(self) -> Optional[object]:
        for d in await BleakScanner.discover(timeout=4.0):
            name = (d.name or "").lower()
            if any(k in name for k in ("pixoo", "pixo", "divoom")):
                save_cached_addr(d.address)
                return d
        return None

    async def _send(self, on: bool, fast_timeout: float = 5.0) -> bool:
        addr = self.explicit_addr or load_cached_addr()
        for attempt in range(2):
            try:
                dev = None
                if addr:
                    # Active WinRT advertisement lookup (exits immediately on first adv packet ~0.3s)
                    dev = await BleakScanner.find_device_by_address(addr, timeout=3.0)
                if dev is None and not self.explicit_addr:
                    dev = await self._discover()
                    if dev is not None:
                        addr = dev.address
                if dev is None:
                    log.warning("Attempt %d: Pixoo BLE device not found.", attempt + 1)
                    await asyncio.sleep(0.3)
                    continue

                async with BleakClient(dev, timeout=fast_timeout) as client:
                    try:
                        await client.start_notify(ISSC_NOTIFY_UUID, lambda _s, _d: None)
                    except Exception:
                        pass
                    await client.write_gatt_char(
                        ISSC_WRITE_UUID, build_display_cmd(0x02, 1 if on else 0), response=False
                    )
                    await asyncio.sleep(0.06)
                    if on:
                        await client.write_gatt_char(
                            ISSC_WRITE_UUID, build_display_cmd(0x01, self.brightness), response=False
                        )
                        await asyncio.sleep(0.06)
                    try:
                        await client.stop_notify(ISSC_NOTIFY_UUID)
                    except Exception:
                        pass
                save_cached_addr(dev.address)
                log.info("Display -> %s (%s)", "ON" if on else "OFF", dev.address)
                return True
            except Exception as exc:
                log.warning("Attempt %d failed for %s: %s", attempt + 1, addr, exc)
                await asyncio.sleep(0.3)
        return False

    def set_sync(self, on: bool, timeout: float = 5.0) -> bool:
        with self._lock:
            now = time.monotonic()
            # Deduplicate rapid duplicate Windows events (e.g. RESUMEAUTOMATIC + RESUMESUSPEND)
            if self._last_state == on and (now - self._last_ts) < 3.0:
                return True
            self._last_state = on
            self._last_ts = now
            try:
                return asyncio.run(self._send(on, fast_timeout=timeout))
            except Exception as exc:
                log.error("set_sync(%s) error: %s", on, exc)
                return False

    def set_async(self, on: bool) -> None:
        threading.Thread(target=self.set_sync, args=(on,), daemon=True).start()


# Win32 hidden window boilerplate (strict 64-bit-safe ctypes signatures!)
user32 = ctypes.WinDLL("user32", use_last_error=True)
kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)

LRESULT = ctypes.c_ssize_t
WNDPROC = ctypes.WINFUNCTYPE(
    LRESULT,
    wintypes.HWND,
    wintypes.UINT,
    wintypes.WPARAM,
    wintypes.LPARAM,
)


class WNDCLASSEXW(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.UINT),
        ("style", wintypes.UINT),
        ("lpfnWndProc", WNDPROC),
        ("cbClsExtra", ctypes.c_int),
        ("cbWndExtra", ctypes.c_int),
        ("hInstance", wintypes.HINSTANCE),
        ("hIcon", wintypes.HICON),
        ("hCursor", wintypes.HANDLE),
        ("hbrBackground", wintypes.HBRUSH),
        ("lpszMenuName", wintypes.LPCWSTR),
        ("lpszClassName", wintypes.LPCWSTR),
        ("hIconSm", wintypes.HICON),
    ]


kernel32.GetModuleHandleW.argtypes = [wintypes.LPCWSTR]
kernel32.GetModuleHandleW.restype = wintypes.HMODULE
kernel32.CreateMutexW.argtypes = [ctypes.c_void_p, wintypes.BOOL, wintypes.LPCWSTR]
kernel32.CreateMutexW.restype = wintypes.HANDLE
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.SetProcessShutdownParameters.argtypes = [wintypes.DWORD, wintypes.DWORD]
kernel32.SetProcessShutdownParameters.restype = wintypes.BOOL

user32.DefWindowProcW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.DefWindowProcW.restype = LRESULT
user32.RegisterClassExW.argtypes = [ctypes.POINTER(WNDCLASSEXW)]
user32.RegisterClassExW.restype = wintypes.ATOM
user32.CreateWindowExW.argtypes = [
    wintypes.DWORD, wintypes.LPCWSTR, wintypes.LPCWSTR, wintypes.DWORD,
    ctypes.c_int, ctypes.c_int, ctypes.c_int, ctypes.c_int,
    wintypes.HWND, wintypes.HMENU, wintypes.HINSTANCE, ctypes.c_void_p,
]
user32.CreateWindowExW.restype = wintypes.HWND
user32.GetMessageW.argtypes = [ctypes.POINTER(wintypes.MSG), wintypes.HWND, wintypes.UINT, wintypes.UINT]
user32.GetMessageW.restype = wintypes.BOOL
user32.TranslateMessage.argtypes = [ctypes.POINTER(wintypes.MSG)]
user32.TranslateMessage.restype = wintypes.BOOL
user32.DispatchMessageW.argtypes = [ctypes.POINTER(wintypes.MSG)]
user32.DispatchMessageW.restype = LRESULT
user32.PostQuitMessage.argtypes = [ctypes.c_int]
user32.PostQuitMessage.restype = None
user32.ShutdownBlockReasonCreate.argtypes = [wintypes.HWND, wintypes.LPCWSTR]
user32.ShutdownBlockReasonCreate.restype = wintypes.BOOL
user32.ShutdownBlockReasonDestroy.argtypes = [wintypes.HWND]
user32.ShutdownBlockReasonDestroy.restype = wintypes.BOOL

# Keep WNDPROC alive at module scope so GC can never collect it
_ACTIVE_WNDPROC = None


def run_daemon(address: Optional[str], brightness: int) -> int:
    global _ACTIVE_WNDPROC

    # Ensure single instance via named mutex
    mutex = kernel32.CreateMutexW(None, False, "Local\\Pixoo16PowerSyncDaemonMutex")
    if ctypes.get_last_error() == 183:  # ERROR_ALREADY_EXISTS
        log.info("Daemon already running; exiting duplicate.")
        return 0

    ctrl = PowerController(address, brightness)
    log.info("Daemon started (brightness=%d, explicit_addr=%s)", brightness, address)

    # Turn display ON right after startup/logon (non-blocking)
    ctrl.set_async(True)

    @WNDPROC
    def wnd_proc(hwnd, msg, wparam, lparam):
        if msg == WM_QUERYENDSESSION:
            log.info("WM_QUERYENDSESSION received -> turning Pixoo display OFF...")
            user32.ShutdownBlockReasonCreate(hwnd, "Turning off Pixoo 16x16 display...")
            try:
                ctrl.set_sync(False, timeout=4.0)
            finally:
                user32.ShutdownBlockReasonDestroy(hwnd)
            return 1  # Allow Windows shutdown to proceed
        if msg == WM_ENDSESSION:
            if wparam:
                log.info("WM_ENDSESSION(True) received -> ensuring Pixoo display OFF")
                ctrl.set_sync(False, timeout=3.0)
            return 0
        if msg == WM_POWERBROADCAST:
            if wparam == PBT_APMSUSPEND:
                log.info("PBT_APMSUSPEND (Sleep) -> display OFF")
                ctrl.set_sync(False, timeout=4.0)
                return 1
            if wparam in (PBT_APMRESUMEAUTOMATIC, PBT_APMRESUMESUSPEND):
                log.info("PBT_APMRESUME (Wake) -> display ON")
                ctrl.set_async(True)
                return 1
        if msg == WM_DESTROY:
            user32.PostQuitMessage(0)
            return 0
        return user32.DefWindowProcW(hwnd, msg, wparam, lparam)

    _ACTIVE_WNDPROC = wnd_proc

    hinst = kernel32.GetModuleHandleW(None)
    cls_name = "Pixoo16PowerSyncHiddenWindow"
    wc = WNDCLASSEXW()
    wc.cbSize = ctypes.sizeof(WNDCLASSEXW)
    wc.lpfnWndProc = _ACTIVE_WNDPROC
    wc.hInstance = hinst
    wc.lpszClassName = cls_name
    atom = user32.RegisterClassExW(ctypes.byref(wc))
    if not atom:
        log.error("RegisterClassExW failed: err=%d", ctypes.get_last_error())
        return 1

    # Top-level hidden window (NOT HWND_MESSAGE, because WM_QUERYENDSESSION requires top-level!)
    hwnd = user32.CreateWindowExW(
        0, cls_name, "Pixoo16PowerSync", 0, 0, 0, 0, 0, None, None, hinst, None
    )
    if not hwnd:
        log.error("CreateWindowExW failed: err=%d", ctypes.get_last_error())
        return 1

    log.info("Hidden Win32 window created: hwnd=0x%X", hwnd)

    # Give our daemon high shutdown priority so BLE is still active when WM_QUERYENDSESSION fires
    kernel32.SetProcessShutdownParameters(0x3FF, 0)

    msg = wintypes.MSG()
    while user32.GetMessageW(ctypes.byref(msg), None, 0, 0) > 0:
        user32.TranslateMessage(ctypes.byref(msg))
        user32.DispatchMessageW(ctypes.byref(msg))

    kernel32.CloseHandle(mutex)
    return 0


def main() -> int:
    ap = argparse.ArgumentParser(description="Silent Win32 Pixoo 16x16 Power Sync Daemon")
    ap.add_argument("-a", "--address", default=None, help="Optional BLE MAC address")
    ap.add_argument("--brightness", type=int, default=80, help="Brightness on wake/boot (0..100)")
    args = ap.parse_args()
    return run_daemon(args.address, args.brightness)


if __name__ == "__main__":
    raise SystemExit(main())
