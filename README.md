# Divoom Pixoo 16x16 Reverse Engineering & Custom Firmware

Complete hardware reverse engineering, verified factory dumps (both MCUs!), protocol documentation, SPI Flash dumping tools, Bluetooth OTA analysis, and a minimal bare-metal C custom firmware for the **Divoom Pixoo 16x16** (Bluetooth version, `REV1-4`).

## Repository Contents

| Path | Description |
| :--- | :--- |
| `backup/` | Verified `GD32F130F4P6TR` dumps (16 KB Flash, 16 B option bytes, 4 KB SRAM, 2 KB bootloader ROM, UID) + `SHA256SUMS.txt`. |
| `backup/extracted/` | Clean, key-free `AK1052EN048` dumps (`ak1052_boot_a.bin`, `ak1052_prog_v1_0_18.bin`) + safe equal-length OTA test patch (`ak1052_prog_patched_v1_0_19.bin`). |
| `docs/HARDWARE.md` | Full dual-MCU breakdown (`GD32F130F4P6TR` vs. `AK1052EN048` vs. `25Q32ESIG`) and verified pinout. |
| `docs/FIRMWARE_RE_REPORT.md` | Complete `GD32F130F4P6TR` reverse engineering report (`SM16380SC` / `SM5166PF`, `TIMER0/TIMER1` 6 MHz GCLK, SRAM & function map). |
| `docs/PROTOCOL.md` | `AK1052EN048` → `GD32F130` UART protocol (`230400` baud, `CMD 0x00..0x06` + custom `0x10`/`0x11`/`0x12` extensions). |
| `docs/AK1052_BOOT_LOG.md` | Redacted `115200` baud cold boot & runtime debug console analysis (`RX0/TX0`). |
| `docs/SPI_FLASH_25Q32_MAP.md` | Full 4 MB `25Q32ESIG` SPI NOR Flash dump (`Slot A == Slot B`, 0/589,824 differing bytes) and Tiva C wiring. |
| `docs/AK1052_BOOTLOADER_RE.md` | Ghidra ARM9 RE of `ak1052_boot_a.bin` (`bootloader_main`, MMU, `SPIP`, official 10-entry partition table). |
| `docs/AK1052_PROG_RE_REPORT.md` | `PROGV1.0.18` ARM9 Thumb entry (`0x0020097C`), embedded source tree (40 files), and module map. |
| `docs/AK1052_BT_OTA.md` | Bluetooth SPP OTA analysis proving **no cryptographic signature check** (plain 32-bit byte sum). |
| `firmware/` | Minimal bare-metal C99 custom firmware for `GD32F130F4P6TR` (~3.2 KB Flash, stock `CMD 0x00` + custom `CMD 0x10`/`0x11`/`0x12`). |
| `tools/tiva_spi_dumper/` | Bare-metal `EK-TM4C123GXL` (Tiva C) `SSI0` 4 MB SPI Flash dumper (`851` B, verified bit-for-bit). |
| `tools/bt_ota/` | `ak1052_ota_prep.py` — computes exact 32-bit OTA byte sum and builds safe equal-length patched firmware images. |
| `openocd.cfg` | OpenOCD config for ST-Link V2 SWD **without hardware NRST** (`reset_config none`, `sysresetreq`). |

> **Privacy Note:** The full 4 MB dump `backup/ak1052_25q32esig_4mb.bin` and raw UART logs (`logs/`) are **intentionally gitignored** because the `PFILE` partition (`0x140000..0x15FFFF`) and boot logs contain device-specific Bluetooth MAC address and pairing LinkKey. The extracted `ak1052_boot_a.bin` and `ak1052_prog_v1_0_18.bin` slices have been verified free of personal pairing data.

## Dual-MCU Architecture

- **`GD32F130F4P6TR` (Cortex-M3 @ 72 MHz, 16 KB Flash, 4 KB SRAM):** Drives the 16×16 RGB LED matrix (`3× SM16380SC` + `2× SM5166PF`) and receives frames over `USART0_RX` (`PA10`, `230400` baud).
- **`ANYKA AK1052EN048` (ARM9 @ 256 MHz, QFN-48):** Runs `PROGV1.0.18` (Bluetooth BR/EDR + BLE, 8 kHz microphone, buzzer, power & function buttons, `D8563F` I2C RTC, battery monitor).
- **`25Q32ESIG` (4 MB SPI NOR Flash):** Stores the `ANYKAT3C` bootloader, dual A/B `PROGV1.0.18` slots, `PFILE` config, and built-in animation/audio assets.

## Quick Start

### Build & Flash Custom `GD32F130` Firmware
```powershell
# Windows (PowerShell — requires xPack arm-none-eabi-gcc + OpenOCD)
.\firmware\build.ps1 -Flash
```
```bash
# Linux / macOS
cd firmware && make && make flash
```

### Restore Stock `GD32F130` Firmware
```bash
openocd -f openocd.cfg -c "program backup/gd32f130_flash_orig.bin 0x08000000 verify reset exit"
```

### Dump `25Q32ESIG` (4 MB) with Tiva C (`EK-TM4C123GXL`)
```powershell
.\tools\tiva_spi_dumper\build_and_dump.ps1 -Flash -Dump -Port COM9
```

### Inspect / Safely Patch `AK1052EN048` OTA Firmware
```bash
python tools/bt_ota/ak1052_ota_prep.py backup/extracted/ak1052_prog_v1_0_18.bin \
    --patch "V1.0.18=V1.0.19" \
    --out backup/extracted/ak1052_prog_patched_v1_0_19.bin \
    --manifest tools/bt_ota/ota_manifest_v1_0_19.json
```

> **Safety Warning:** Keep your SPI Flash backup wires soldered until your first custom Bluetooth OTA round-trip succeeds. The `ANYKAT3C` bootloader has no interactive UART recovery console.

## License

MIT License — see [LICENSE](LICENSE).
