# Divoom Pixoo 16x16 Custom Firmware (`GD32F130F4P6TR`)

Reverse engineering, original factory firmware dumps, protocol documentation, and a clean **bare-metal C custom firmware** for the **Divoom Pixoo 16x16** (Bluetooth version, `REV1-4`).

## Repository Contents

| Path | Description |
| :--- | :--- |
| `backup/` | Original 16 KB `GD32F130F4P6TR` Flash dump, 16 B option bytes dump, and SHA-256 checksums. |
| `docs/HARDWARE.md` | Full dual-MCU hardware breakdown (`GD32F130F4P6TR` vs. `AK1052EN048`: LED matrix, Bluetooth, microphone, buzzer, power & function buttons, RTC, SPI Flash) and verified pinout. |
| `docs/FIRMWARE_RE_REPORT.md` | Complete reverse engineering report: `SM16380SC` / `SM5166PF` init & timing, `TIMER0`/`TIMER1` sync, SRAM map, and all non-SPL application functions. |
| `docs/PROTOCOL.md` | `AK1052EN048` → `GD32F130` UART protocol (`230400` baud, 8N1, `CMD 0x00..0x06` + custom `0x10`/`0x11` extensions). |
| `firmware/` | Minimal, zero-dependency bare-metal C99 firmware (< 4 KB Flash) with `Makefile` and `build.ps1`. |
| `openocd.cfg` | OpenOCD config for ST-Link V2 SWD **without hardware NRST** (`reset_config none`, `sysresetreq`). |

## Hardware Overview

The Pixoo 16x16 uses **two microcontrollers**:
- **`GD32F130F4P6TR` (ARM Cortex-M3 @ 72 MHz, 16 KB Flash, 4 KB SRAM):** Directly drives the 16×16 RGB LED matrix (`3× SM16380SC` column drivers + `2× SM5166PF` row drivers) and receives frames/commands from the Bluetooth SoC over `USART0_RX` (`PA10`, `230400` baud).
- **`ANYKA AK1052EN048` (QFN-48 + `25Q32ESIG` 4 MB SPI NOR Flash):** Handles **Bluetooth**, **microphone**, **buzzer**, **power button**, **function button**, and the `D8563F` I2C RTC.

See [docs/HARDWARE.md](docs/HARDWARE.md) for the complete pinout and peripheral ownership table.

## Prerequisites

- **ARM GCC Toolchain:** `arm-none-eabi-gcc` (e.g., `winget install Arm.GnuArmEmbeddedToolchain` on Windows, or `sudo apt install gcc-arm-none-eabi` on Linux).
- **OpenOCD:** `openocd` 0.12+ (e.g., `winget install xpack-dev-tools.openocd-xpack`).
- **Programmer:** ST-Link V2 connected to `SWDIO` (`PA13`), `SWCLK` (`PA14`), `GND`, and `3.3 V` (no `NRST` required).

## Building the Firmware

### Windows (PowerShell — no `make` required)
```powershell
cd firmware
.\build.ps1
```

### Linux / macOS / MSYS2
```bash
cd firmware
make
```

The compiled binary is written to `firmware/build/pixoo16_custom.bin`.

## Flashing & Restoring

### Flash Custom Firmware
```powershell
# Windows
.\firmware\build.ps1 -Flash
```
```bash
# Linux / macOS / OpenOCD directly
openocd -f openocd.cfg -c "program firmware/build/pixoo16_custom.bin 0x08000000 verify reset exit"
```

### Restore Original Factory Firmware
```bash
openocd -f openocd.cfg -c "program backup/gd32f130_flash_orig.bin 0x08000000 verify reset exit"
```

## Roadmap

- [x] Back up original 16 KB Flash and option bytes (verified unlocked RDP).
- [x] Reverse engineer complete pinout, `SM16380SC` init sequence, `TIMER0/TIMER1` 6 MHz GCLK sync, and UART protocol.
- [x] Minimal bare-metal C firmware driving 16×16 RGB matrix + rainbow boot demo + UART `CMD 0x10`/`0x11` extensions.
- [ ] Add stock Divoom palette-compressed frame decoder (`CMD 0x00`) to the custom firmware so existing mobile app animations work seamlessly.
- [ ] Dump and analyze `AK1052EN048` / `25Q32ESIG` (4 MB SPI Flash) to map Bluetooth, microphone, buzzer, power button, and function button logic.
- [ ] UART bootloader on `GD32F130F4P6TR` for wireless OTA firmware updates tunneled through the Bluetooth SoC.

## License

MIT License — see [LICENSE](LICENSE).
