# pixoo16-plus

**Full, unrestricted control over the Divoom Pixoo 16×16 (Bluetooth, `Pixoo LEDBoard REV1-4`, `20220113`).**

The main goal of **pixoo16-plus** is to unlock **complete hardware and software access to the board**—permanently freeing both microcontrollers (`AK1052EN048` and `GD32F130F4P6TR`) so you can inspect memory, read/write the 4 MB SPI Flash, change the Bluetooth name without the factory `"Pixoo"` prefix restriction, tunnel raw UART frames to the LED matrix, and **update firmware on both chips wirelessly over Bluetooth LE** after a single one-time wired setup.

> [!CAUTION]
> **Disclaimer / Brick Risk:** Modifying flash memory, bootloaders, and undocumented firmware can permanently brick your device. **You are solely responsible for any damage, bricking, or data loss.** Always back up your own original `25Q32ESIG` (4 MB) and `GD32F130` (16 KB) dumps before writing anything. Never erase `Boot A` (`0x000000..0x007FFF`).

---

## Hardware & Chip Inventory

| Component | Part Number | Package | Role |
| :--- | :--- | :--- | :--- |
| **Main / Bluetooth SoC** | `ANYKA AK1052EN048` | QFN-48 | ARM9 @ 256 MHz, BR/EDR + BLE Bluetooth, 8 kHz mic, buzzer, power/function buttons, I2C RTC, battery monitor |
| **SPI NOR Flash** | `GigaDevice 25Q32ESIG` | SOIC-8 | 4 MB (`32 Mbit`, JEDEC `0xC84016`). Stores `ANYKAT3C` bootloader, A/B `PROG` slots, `PFILE` config, and media assets |
| **LED Matrix MCU** | `GigaDevice GD32F130F4P6TR` | TSSOP-20 | ARM Cortex-M3 @ 72 MHz, 16 KB Flash, 4 KB SRAM. Drives the 16×16 RGB matrix via `USART0_RX` (`PA10`, `230400` 8N1) |
| **Column Drivers (RGB)** | `3× SM16380SC` | SSOP-24 | 16-ch constant-current LED drivers (48 channels = 16R + 16G + 16B) |
| **Row Drivers (Scan)** | `2× SM5166PF` | SOP-16 | 8-ch row scan drivers (16 rows total, 1/16 multiplexing) |
| **RTC** | `CHMC D8563F` (U12) | SOP-8 | PCF8563-compatible I2C real-time clock |
| **3.3V LDO** | `3201-33` (U4) | SOT-23 | 3.3V logic regulator |
| **5V Boost DC-DC** | `AL394` + `4R7` inductor | SOT-23 | LED matrix power rail |
| **Li-Ion Charger** | `FP810x` | SOP-8 | Charges the 3-pin 18650 Li-ion battery |

---

## One-Time Wiring

You only need wires **once** to install the `GD32F130` 4 KB UART bootloader and the `AK1052` `WOTA v1.3` wireless handler. After that, desolder everything permanently.

### 1. ST-Link V2 → `GD32F130F4P6TR` (SWD, No Hardware NRST)

The `NRST` pad is not required (and missing on some boards). [openocd.cfg](openocd.cfg) uses software reset (`reset_config none`, `cortex_m reset_config sysresetreq`).

| `GD32F130F4P6TR` Pin | Signal | ST-Link V2 |
| :--- | :--- | :--- |
| Pin 19 (`PA13`) | `SWDIO` | `SWDIO` |
| Pin 20 (`PA14`) | `SWCLK` | `SWCLK` |
| `GND` | Ground | `GND` |
| `3.3V` (or battery on) | Power | `3.3V` (TVCC) |

### 2. TI Tiva C (`EK-TM4C123GXL`) → `25Q32ESIG` (SPI NOR Flash)

| `25Q32ESIG` Pin | Signal | Tiva C (`SSI0`) | Notes |
| :--- | :--- | :--- | :--- |
| 1 (`CS#`) | Chip Select | `PA3` | Software-controlled GPIO |
| 2 (`DO`) | MISO | `PA4` (`SSI0Rx`) | Pull-up enabled |
| 3 (`WP#`) | Write Protect | `+3.3V` | Tie directly to 3.3V |
| 4 (`GND`) | Ground | `GND` | Common ground |
| 5 (`DI`) | MOSI | `PA5` (`SSI0Tx`) | Data to Flash |
| 6 (`CLK`) | SCLK | `PA2` (`SSI0Clk`) | 4 MHz SPI clock |
| 7 (`HOLD#`) | Hold | `+3.3V` | Tie directly to 3.3V |
| 8 (`VCC`) | Power | `+3.3V` | **3.3V only** |

> [!IMPORTANT]
> **Power & Bus Safety:**
> - **Disconnect the Pixoo battery** while flashing `25Q32ESIG` with Tiva C.
> - **Disconnect Tiva C `GND` and `3.3V`** before powering the Pixoo on battery; leaving an unpowered Tiva C attached back-powers and loads the SPI bus so the `AK1052` will not boot.

---

## How to Install & Update Firmware

### Phase 1: One-Time Wired Setup

1. **Back up your original `25Q32ESIG` (4 MB):**
   ```powershell
   .\tools\tiva_spi_dumper\build_and_dump.ps1 -Flash -Dump -Port COM9
   ```
2. **Build & flash the `GD32F130` 4 KB one-way UART bootloader (`0x08000000`) + relocated custom app (`0x08001000`):**
   ```powershell
   # Requires xPack arm-none-eabi-gcc and OpenOCD in PATH
   .\firmware\build.ps1
   # Build bootloader and merge into 16 KB image (see firmware/bootloader/main.c), then:
   openocd -f openocd.cfg -c "program firmware/build/pixoo16_bl_plus_app.bin 0x08000000 verify reset exit"
   ```
3. **Build & flash `AK1052` `WOTA v1.3` (`backup/extracted/ak1052_prog_v1_0_18_wireless.bin`) to `Slot A` (`0x020000`):**
   ```powershell
   python tools/ak1052_wireless_patch/build_and_patch.py
   ```
   Flash the three modified 4 KB sectors (`0x020000` version tag, `0x021000` BT name prefix unlock at `0x00201B66`, `0x034000` hook at `0x002148D0`, and `0x0AE000` `WOTA v1.3` handler at `0x0028E000`) via Tiva C, verifying 4096/4096 bytes on each sector. Leave `Slot B` (`0x0B0000`) intact as a fallback.

4. **Disconnect all programmers and power on Pixoo.**

---

### Phase 2: Permanent Wireless Updates (Zero Cables)

#### A. Manage `AK1052EN048` & 4 MB SPI Flash (`WOTA v1.3`, `CMD 0xE0..0xE9`)

Using [tools/bt_ota/pixoo_wireless_cli.py](tools/bt_ota/pixoo_wireless_cli.py) (uses BLE `FE EF AA 55` framing on ISSC service `49535343-fe7d-4ae5-8fa9-9fafd205e455`):

```bash
# Query WOTA version, flash size, and protected Slot A sectors
python tools/bt_ota/pixoo_wireless_cli.py info

# Read active Bluetooth name from PFILE directory index (0x140000..0x14FFFF)
python tools/bt_ota/pixoo_wireless_cli.py get-name

# Change Bluetooth name wirelessly (works with ANY name — "Pixoo" prefix lock removed!)
python tools/bt_ota/pixoo_wireless_cli.py set-name "MY-PIXOO"

# Read arbitrary SPI Flash region
python tools/bt_ota/pixoo_wireless_cli.py read 0x152904 64

# Live RAM / MMIO inspection (WOTA v1.3)
python tools/bt_ota/pixoo_wireless_cli.py mem-read 0x00200000 32

# Call any Thumb/ARM function with (r0..r3) and print return value r0 (WOTA v1.3)
python tools/bt_ota/pixoo_wireless_cli.py call 0x0020BBA5
```

| Opcode | Command | Description | Guardrail |
| :--- | :--- | :--- | :--- |
| `0xE0` | `FLASH_READ` | Read up to 64 B from any 256 B page | Read-only |
| `0xE1` | `FLASH_ERASE_4K` | Erase a 4 KB sector | `0xA5 0x5A` + `Boot A` & `Slot A` locked |
| `0xE2` | `FLASH_WRITE` | Write 256 B page + on-chip read-back verify | `0xA5 0x5A` + `Boot A` & `Slot A` locked |
| `0xE3` | `GET_INFO` | Returns `v1.3`, `"WOTA"`, `4 MB`, protected sectors | Read-only |
| `0xE4` | `REBOOT` | Software reset / standby (`0x0020BBA4`) | `0xA5 0x5A` |
| `0xE5` | `LED_UART_TX` | Raw BLE → `GD32F130 PA10` (`230400` 8N1) TX tunnel | Max `280` B/pkt |
| `0xE6` | `MEM_READ` | Read live RAM / MMIO / Flash | Read-only, max `64` B |
| `0xE7` | `MEM_WRITE` | Write live RAM / MMIO | `0xA5 0x5A`, max `64` B |
| `0xE8` | `CALL_ADDR` | Invoke any Thumb/ARM function, returns `uint32_t r0` | `0xA5 0x5A` |
| `0xE9` | `COPY_B_TO_A` | Safe on-chip `Slot B → Slot A` self-updater | `0xDE 0xAD` + `"PROG"` header + `sum32` check |

#### B. Update `GD32F130F4P6TR` Wirelessly over Bluetooth (~13 seconds)

Because the `AK1052 → GD32F130` link is a single one-way UART (`PA10`, `230400` baud), [firmware/bootloader/main.c](firmware/bootloader/main.c) implements a brick-resistant **one-way UART bootloader** in pages `0..3` (`0x08000000..0x08000FFF`):

```bash
python tools/bt_ota/pixoo_gd32_wireless_flash.py firmware/build/pixoo16_custom.bin
```

1. Sends `CMD 0xFE [A5 5A DE AD]` over `WOTA` `CMD 0xE5` to reset the running app into the bootloader (SRAM magic `0x20000FF8 = 0xB00710AD`).
2. Erases required 1 KB pages (`4..N`; bootloader pages `0..3` are unconditionally locked).
3. Streams 128 B chunks over BLE → UART.
4. Sends `FINISH_BOOT` with IEEE **CRC32**. The bootloader only jumps to `0x08001000` if CRC32 and the vector table are valid; otherwise it stays in recovery mode.

---

## Repository Structure

| Path | Description |
| :--- | :--- |
| `AGENTS.md` | Concise technical brief and safety rules for AI agents. |
| `backup/` | Verified `GD32F130F4P6TR` dumps + **sanitized** 4 MB `ak1052_25q32esig_4mb_sanitized.bin` (`PFILE` erased to `0xFF`) + `SHA256SUMS.txt`. |
| `backup/extracted/` | Clean `AK1052EN048` slices: `ak1052_boot_a.bin`, `ak1052_prog_v1_0_18.bin`, `ak1052_prog_patched_v1_0_19.bin`, and `ak1052_prog_v1_0_18_wireless.bin` (`WOTA v1.3`). |
| `firmware/` | Bare-metal C99 `GD32F130` custom firmware (`0x08001000`, ~3.3 KB) with stock `CMD 0x00` + custom `CMD 0x10`/`0x11`/`0x12` + `CMD 0xFE` BL entry. |
| `firmware/bootloader/` | 4 KB (`2,224` B used) one-way UART bootloader (`0x08000000`, IEEE CRC32 verified). |
| `tools/ak1052_wireless_patch/` | `WOTA v1.3` Thumb-1 C handler (`1,418` B, zero heap/leaks), linker script, and Capstone-verified patcher. |
| `tools/bt_ota/` | `pixoo_wireless_cli.py`, `pixoo_gd32_wireless_flash.py`, `ak1052_ota_prep.py`, and BLE helpers. |
| `tools/pc_power_sync/` | *(Optional)* Sync Pixoo display ON/OFF with Windows logon/shutdown over BLE (`CMD 0x02`). |
| `tools/pixel_studio/` | *(Optional)* Zero-dependency local web-based 16×16 RGB888 pixel art editor (`CMD 0x10`, brightness, power). |
| `tools/tiva_spi_dumper/` | Bare-metal `EK-TM4C123GXL` `SSI0` 4 MB SPI Flash reader/writer with hard `Boot A` & `PFILE` protection. |
| `docs/` | Reverse engineering reports (`HARDWARE.md`, `FIRMWARE_RE_REPORT.md`, `PROTOCOL.md`, `SPI_FLASH_25Q32_MAP.md`, `AK1052_*.md`). |
| `openocd.cfg` | ST-Link V2 SWD config without hardware `NRST`. |

> **Privacy Note:** The raw `backup/ak1052_25q32esig_4mb.bin` and `logs/` are gitignored. The published `backup/ak1052_25q32esig_4mb_sanitized.bin` has the entire `PFILE` partition (`0x140000..0x15FFFF`) wiped to `0xFF`, removing all Bluetooth MAC addresses, pairing LinkKeys, and device names. All docs and tools have been scrubbed of personal identifiers.

---

## Optional Add-Ons

### 1. Web-Based 16×16 Pixel Studio (`tools/pixel_studio/`)

A zero-dependency browser pixel art editor (pure Python `http.server` + `bleak` + single-file HTML/CSS/JS) that pushes live 24-bit RGB888 frames (`CMD 0x10`), brightness (`CMD 0x01`), and display power (`CMD 0x02`) straight to `GD32F130F4P6TR` over BLE:

```bash
python tools/pixel_studio/server.py
# Opens http://127.0.0.1:8080/
```

### 2. PC ↔ Pixoo Auto Display Power Sync (`tools/pc_power_sync/`)

*(Optional — not everyone wants their Pixoo tied to their PC.)* Blanks the 16×16 LED matrix (`CMD 0x02 0x00`) when Windows shuts down and wakes it (`CMD 0x02 0x01`) on logon—while keeping `AK1052` BLE alive so you never need to press the physical power button.

1. Disable the stock auto-power-off timer once:
   ```bash
   python tools/bt_ota/pixoo_wireless_cli.py call 0x002211AD 0
   ```
2. Install the Windows Task Scheduler hooks:
   ```powershell
   .\tools\pc_power_sync\install_power_sync.ps1 -Brightness 80
   # To remove later:
   .\tools\pc_power_sync\install_power_sync.ps1 -Uninstall
   ```

---

## Notes for AI Agents

See **[AGENTS.md](AGENTS.md)** for a compact, machine-friendly summary of the architecture, memory maps, verified ROM/firmware function addresses, wireless protocol framing, and critical safety rules.

## License

MIT License — see [LICENSE](LICENSE).
