# `AK1052EN048` Software Architecture (`PROGV1.0.18`)

Extracted from the verified 4 MB `25Q32ESIG` dump (`Slot A == Slot B`, 0 differing bytes out of 589,824).

- **Build Tag:** `PROGV1.0.18` — `Jun 30 2023 11:43:12` (`Speaker`, `Blue`)
- **CPU / ISA:** **ARM9** (`ARM:LE:32:v5t`)
- **Bootloader RAM Load Address:** `0x00800000` (from `ANYKAT3C` header at `0x000020`, `malloc` arena starts at `0x00804300`)
- **Flash Params (`SPIP` @ `0x000044`):** `GD25Q32B` / JEDEC `0x001640C8`, size `4 MB`, page `256 B`, erase sector `4 KB`, clock `60 MHz`

## Ghidra (`BIOS` Project) Import Settings
The Ghidra MCP server inspects the currently active program only and cannot import new binaries directly. To analyze these clean slices in your `BIOS` project:
1. **`backup/extracted/ak1052_boot_a.bin`** (`32 KB`)
   - Format: `Raw Binary`
   - Language: **`ARM:LE:32:v5t`** (little-endian ARM9)
   - Options → **Base Address: `0x00800000`**
2. **`backup/extracted/ak1052_prog_v1_0_18.bin`** (`576 KB`)
   - Format: `Raw Binary`
   - Language: **`ARM:LE:32:v5t`**
   - Note: Contains embedded `divoom_*` symbols, `DrvLib10E`, `BlueAT2`, `BBLib2`, and OTA update logic (`divoom_update_device_*`).

## Complete Embedded Source Tree (`40` files)
### Core Application (`..\source\divoom_app\`)
- **Protocol & OTA Update:** `divoom_app_protocol.c`, `divoom_update_device.c` (`divoom_update_device_update_firmware`, `divoom_update_device_update_bios`), `divoom_disp_download_file.c`
- **Display & Mode Controller:** `divoom_disp_ctrl.c`, `divoom_screeen_drvier.c`, `divoom_disp_power_on.c`, `divoom_disp_event.c`, `divoom_disp_no_disp.c`, `divoom_disp_time_manage.c`, `divoom_disp_watch.c`, `divoom_disp_alarm.c`, `divoom_disp_count_time_down.c`, `divoom_disp_score.c`, `divoom_disp_game.c`, `divoom_disp_noise.c`, `divoom_disp_voice_ctrl.c`, `divoom_disp_light.c`, `divoom_mul_pic.c`, `divoom_save_led.c`, `divoom_user_define.c`
- **Factory Test & Diagnostics:** `divoom_disp_test.c`, `divoom_product_test.c`
- **Light / Visualizer Effects (14 modules):** `divoom_light_breathing_light.c`, `divoom_light_count_down_gradient.c`, `divoom_light_dj_metronome.c`, `divoom_light_dj_piano.c`, `divoom_light_dj_pipe.c`, `divoom_light_dj_xylophone.c`, `divoom_light_env.c`, `divoom_light_mixer.c`, `divoom_light_music.c`, `divoom_light_neon_move.c`, `divoom_light_plasma.c`, `divoom_light_start_blink.c`, `divoom_light_windmill.c`, `divoom_light_word.c`

### Storage & Logging (`..\source\divoom_log\`)
- `divoom_config.c` (`item 0..6` persistent config manager)
- `divoom_down_file.c` (download bitmap/buffer tracker)
- `divoom_load_gif.c` (GIF loader)
- `divoom_load_movie.c` (animation loader)

## Flashing Chips Directly (Summary)
| Target Chip | Direct UART Flash? | Real Flashing Method |
| :--- | :---: | :--- |
| **`GD32F130F4P6TR`** | Not natively (unless we write a custom UART bootloader) | **ST-Link V2 SWD** (`PA13/PA14`) via `openocd` — already working! |
| **`AK1052EN048` (`25Q32ESIG`)** | No interactive UART bootloader (`RX0/TX0` is debug log only); **Bluetooth SPP OTA** exists (`divoom_update_device_update_firmware` / `update_bios`) | **SPI Flash (`25Q32ESIG`)** via **Tiva C (`EK-TM4C123GXL`)** / CH341A — read already verified bit-for-bit! Write support can be added with A/B slot safety. |
