# `AK1052EN048` Wireless Control & Custom SPI Patch Blueprint

Extracted from `backup/extracted/ak1052_prog_v1_0_18.bin` (`Image Base = 0x00200000`).

## 1. Stock `SPP_*` Commands (`divoom_app_protocol.c`)
All `20` named SPP command strings found in `PROGV1.0.18`:
- `0x00210908` `SPP_OKCommandACK`
- `0x002134A4` `SPP_SEND_NEWEST_PIC_SELECT_ITEM`
- `0x002134F8` `SPP_DIVOOM_TEST_BLUE_SIGNAL`
- `0x00213A50` `SPP_APP_UPDATE_FILE_INFO` (OTA metadata: `ver, size, sum, flag`)
- `0x00213A90` `SPP_GET_VOLTAGE`
- `0x00213ABC` `SPP_SET_SYSTEM_TIME`
- `0x00213EFA` `SPP_LIGHT_ADJUST_LEVEL`
- `0x00213F1C` `SPP_SET_AUTO_OFF`
- `0x00213F3C` `SPP_SET_SCENE`
- `0x00213F4E` `SPP_GET_ALARM_TIME_EXT2`
- `0x00213F70` `SPP_DRAWING_MUL_PLAY_GIF_PIC`
- `0x002143C2` `SPP_GET_DIALY_TIME_EXT2`
- `0x00214410` `SPP_GET_TOOL_INFO`
- `0x0021482F` `SPP_GET_DEVICE_INFO`
- `0x0021485F` `SPP_SET_DEVICE_SERIAL_ID`
- `0x0021487C` `SPP_SET_GAME`

> **Finding:** Stock `PROGV1.0.18` has **NO built-in Bluetooth rename command** (`SET_DEVICE_NAME` / `rename` does not exist). The Bluetooth name `"Pixoo-luna"` is read exclusively from the `PFILE` partition (`0x152904/24`, `0x159204/24`, `0x159A04/24`).

## 2. Verified Hook Space & API Table for Permanent Wireless Freedom
- **Free `0xFF` code cave inside `PROGV1.0.18`:** **`2,816` bytes (`0x0028F500..0x0028FFFF`)** — plenty of room for a position-independent Thumb handler.
- **Verified callable ROM/FW functions (Thumb mode):**
  | Address | Signature / Behavior |
  | :--- | :--- |
  | `0x00267350` | `spi_flash_read_page(uint32_t page, uint8_t *buf, uint32_t count)` |
  | `0x00267324` | `spi_flash_write_page(uint32_t page, uint8_t *buf, uint32_t count)` |
  | `0x00267380` | `spi_flash_erase_sector(uint32_t sector_4k_idx)` |
  | `0x00267394` | `spi_flash_erase_block64k(uint32_t block_64k_idx)` |
  | `0x00266F04` | `watchdog_kick(void)` |
  | `0x00211164` | `bt_send_data(ctx, uint8_t cmd, uint8_t *payload, uint32_t len)` (status `0x55`) |
  | `0x00211186` | `bt_send_ack(ctx, uint8_t cmd, uint8_t *payload, uint32_t len)` (status `0xAA`) |
  | `0x0020AE2A` | `debug_printf(const char *fmt, ...)` (`115200` baud on `TX0`) |

## 3. Recommended Safe Wireless Command Design (`CMD 0xE0..0xE4`)
Install a single branch hook in `divoom_app_protocol_handle` (`0x00212F84` region) into our handler at `0x0028F500`:
- **`0xE0` `FLASH_READ(addr, len)`** — read any region of `25Q32ESIG` wirelessly
- **`0xE1` `FLASH_ERASE_4K(addr)`** — refuses `0x000000..0x007FFF` (`Boot A`)
- **`0xE2` `FLASH_WRITE_PAGE(addr, data[256])`** — refuses `Boot A`, writes + read-back verifies
- **`0xE3` `SET_BT_NAME(name[1..31])`** — updates the 3 mirrored name records in `PFILE` (`0x152904/24`, `0x159204/24`, `0x159A04/24`)
- **`0xE4` `REBOOT()`** — restarts the SoC so new firmware / BT name takes effect immediately
