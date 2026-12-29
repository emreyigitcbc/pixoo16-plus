# AGENTS.md — pixoo16-plus Quick Reference

Concise technical brief for AI agents working on this Divoom Pixoo 16×16 (`Pixoo LEDBoard REV1-4`) repository.

## Project Goal
Provide **full, unrestricted, permanent wireless control** over both MCUs in the Pixoo 16×16 (`AK1052EN048` + `GD32F130F4P6TR`) after a single one-time wired install.

## Architecture & Memory Map
- **`AK1052EN048` (ARM926EJ-S @ 256 MHz, QFN-48) + `25Q32ESIG` (4 MB SPI NOR Flash, JEDEC `0xC84016`):**
  - Runs from **RAM (`0x00200000`)**, NOT XIP from SPI Flash.
  - `Boot A` (`0x000000..0x007FFF`, sectors `0..7`): `ANYKAT3C` bootloader. **NEVER erase or overwrite.**
  - `Slot A` (`0x020000..0x0AEFFF`, sectors `32..174`): Active `PROGV1.0.19` + **`WOTA v1.3`** (`0x0028E000` / SPI `0x0AE000`, `1,418` B, zero heap).
  - `Slot B` (`0x0B0000..0x13EFFF`, sectors `176..318`): Backup/staging `PROG1` slot.
  - `PFILE` (`0x140000..0x15FFFF`): Wear-leveled KV store. Directory index at `0x1400..0x14FF` (last non-`0xFF` page, 5 B entries `<fid:u8, sub:u8, pages:u8, rel_pg:u16_le>`). Active BT config is `fid=0x01, sub=0x00` at `(0x1500 + rel_pg) << 8` (magic `2C 00 00 00`, 32 B BR/EDR name at `+4`, 32 B BLE name at `+36`).
  - Official 10-entry partition table lives at `0x00006000` in `Boot A`.
- **`GD32F130F4P6TR` (Cortex-M3 @ 72 MHz, 16 KB Flash, 4 KB SRAM, TSSOP-20):**
  - `0x08000000..0x08000FFF` (pages `0..3`): **4 KB one-way UART bootloader** (`2,224` B used, `USART0_RX` `PA10`, `230400` 8N1, IEEE CRC32 verified). **NEVER erase pages `0..3`.**
  - `0x08001000..0x08003FFF` (pages `4..15`): **12 KB custom app** (`SCB->VTOR = 0x08001000`, `_estack = 0x20000FE0`, SRAM magic `0x20000FF8 = 0xB00710AD`).
  - Matrix pins: `PA0/1/2` SM5166PF row C/A/B, `PF1` EN0 active-L, `PF0` EN1 active-H, `PA4/3/6` SM16380SC R/G/B, `PA7` DCLK, `PB1` LE, `PA5` AF2 `TIMER1_CH0` 6 MHz GCLK, `PA10` `USART0_RX` @ `230400` baud.

## Verified `PROGV1.0.18` Thumb Addresses (Base `0x00200000`)
| Address | Signature / Purpose |
| :--- | :--- |
| `0x00201B66` | `Btdev_Init` `"Pixoo"` prefix check — patched `27 D0` (`beq`) → `27 E0` (`b`) to allow any BT name |
| `0x002090A2` | `set_flash_write_mode(uint8_t mode)` — writes `0x008033B8` (`7`=locked/reboot, `8`=unlocked) |
| `0x0020BBA4` | `soc_reboot(void)` (drops power latch on battery) |
| `0x00211164` | `divoom_send_packet(void *handle, uint8_t cmd, const uint8_t *data, uint32_t len)` (static fast path `< 0x96` B) |
| `0x002148D0` | `divoom_app_protocol_handle` default case — 8-byte hook calling `0x0028E000(r5, r4)` |
| `0x00224756` | `led_uart_send(const uint8_t *buf, uint32_t len)` — sync TX to `GD32F130 PA10` @ `230400` |
| `0x00267324` | `spi_flash_write_page(page, buf_4b_aligned, count)` |
| `0x00267350` | `spi_flash_read_page(page, buf_4b_aligned, count)` |
| `0x00267380` | `spi_flash_erase_sector(sector_4k)` |

## Wireless Protocol (`WOTA v1.3`)
- BLE GATT service: `49535343-fe7d-4ae5-8fa9-9fafd205e455` (write `49535343-8841-43f4-a8d4-ecbe34729bb3`, notify `49535343-1e4d-4bd9-ba61-23c647249616`).
- Frame: `FE EF AA 55 <len_u16_le> 00 <cmd> <payload...> <sum16_le>`.
- Commands: `0xE0` `FLASH_READ`, `0xE1` `FLASH_ERASE_4K`, `0xE2` `FLASH_WRITE`, `0xE3` `GET_INFO`, `0xE4` `REBOOT`, `0xE5` `LED_UART_TX`, `0xE6` `MEM_READ`, `0xE7` `MEM_WRITE`, `0xE8` `CALL_ADDR`, `0xE9` `COPY_B_TO_A`.
- Destructive ops require `0xA5 0x5A` (`0xDE 0xAD` for `0xE9`).

## Key Rules & Gotchas
1. **Privacy:** Never commit raw `backup/ak1052_25q32esig_4mb.bin`, `logs/`, personal BT MACs, LinkKeys, or device names. Use `backup/ak1052_25q32esig_4mb_sanitized.bin` and `backup/extracted/*`.
2. **Flash alignment:** `spi_flash_read/write` require **4-byte aligned** buffers.
3. **Write guard:** Always wrap `spi_flash_erase/write` with `0x002090A2(8)` / `0x002090A2(7)` or `0x0020A790` immediately reboots.
4. **Hardware safety:** Never touch `Boot A` (`0..7`). Disconnect Tiva C `GND`/`3.3V` before booting Pixoo on battery; disconnect battery before SPI writes.
5. **Toolchain:** Use `arm-none-eabi-gcc` (xPack) and `openocd` with `openocd.cfg` (no NRST).
6. **Common commands:**
   - `python tools/ak1052_wireless_patch/build_and_patch.py`
   - `python tools/bt_ota/pixoo_wireless_cli.py info | get-name | set-name NAME | read ADDR LEN | mem-read ADDR LEN | call FN [r0..r3]`
   - `python tools/bt_ota/pixoo_gd32_wireless_flash.py firmware/build/pixoo16_custom.bin`
   - `.\firmware\build.ps1`
