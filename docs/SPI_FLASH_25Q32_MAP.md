# `25Q32ESIG` (4 MB SPI NOR Flash) Dump & Partition Map

Dumped in-circuit from the GigaDevice `GD25Q32E` (JEDEC `0xC84016`, `4,194,304` bytes) using a **TI Tiva C LaunchPad (`EK-TM4C123GXL`)** bare-metal `SSI0` dumper (`tools/tiva_spi_dumper/`) at `4 MHz` SPI / `460800` baud UART.

- **Full Image Size:** `4,194,304` bytes (`0x00400000`)
- **Full Image SHA-256:** `F84ACE48C71F60A61584A5B81477F73AA2DE6BC7556D00980DEAD62EA628B01E`
- **Read Integrity Proof:** Dual A/B firmware slots (`Slot A` vs. `Slot B`, `589,824` bytes each) match **bit-for-bit (`0` differing bytes)**!

> **Privacy Note:** `backup/ak1052_25q32esig_4mb.bin` is intentionally gitignored because the config partition (`0x140000..0x15FFFF`) stores device-specific Bluetooth MAC address and pairing LinkKey.

## Verified Partition Layout

| Offset Range | Size | Usage | SHA-256 / Contents |
| :--- | :---: | :---: | :--- |
| `0x000000..0x007FFF` | `32 KB` | Boot A | `ANYKAT3C` ARM9 bootloader + `SPIP` / `GD25Q32B` flash param block (`46bf80ee...`) |
| `0x008000..0x00FFFF` | `32 KB` | Boot B | Backup bootloader mirror (`a389d43a...`, 715 B diff vs Boot A) |
| `0x010000..0x01FFFF` | `64 KB` | Empty | Erased (`0xFF`) |
| `0x020000..0x0AFFFF` | `576 KB` | **Firmware Slot A** | `PROGV1.0.18` ARM9 image (`DrvLib10E`, `BlueAT2`, `BBLib2`, 227 `divoom_*` strings)<br>`SHA-256: 3338a16b264ce1191f19aa852b547648044103b64c91fac6eb22e15c56edc856` |
| `0x0B0000..0x13FFFF` | `576 KB` | **Firmware Slot B** | Exact A/B mirror of Slot A (**0 / 589,824 differing bytes**)<br>`SHA-256: 3338a16b264ce1191f19aa852b547648044103b64c91fac6eb22e15c56edc856` |
| `0x140000..0x15FFFF` | `128 KB` | Config / Pairing | `Pixoo-luna` BT name, device config, pairing LinkKeys (**sensitive**) |
| `0x160000..0x18FFFF` | `192 KB` | Empty | Erased (`0xFF`) |
| `0x190000..0x2AFFFF` | `1,152 KB` | Assets | Built-in pixel animations, audio/buzzer assets, screensaver data |
| `0x2B0000..0x3FFFFF` | `1,344 KB` | Free | Erased (`0xFF`) |

## Notable Firmware Findings (`PROGV1.0.18`)
- **CPU:** ARM9 (load/vector entry starts with `23 00 00 EA` — ARM branch instruction at `0x000000`).
- **Signatures:** `ANYKAT3C` (`0x000020`), `SPIP` (`0x000044`, `0x008044`), `GD25Q32B` (`0x000064`), `DrvLib10E` (`0x09C860`), `BlueAT2` (`0x09C928`), `BBLib2` (`0x05A01C`).
- **`divoom_*` Subsystems (`227` unique symbols):**
  - `divoom_alarm_*`: Alarms, daily schedules, power-off wakeups, alarm GIFs
  - `divoom_ancs_*`: Apple Notification Center Service (BLE)
  - `divoom_app_protocol_*`: Mobile app Bluetooth protocol & OTA update handlers
  - `divoom_buzzer_init`: Buzzer driver
  - `divoom_config_*`: Persistent Flash config manager (`item 0..6`)
  - `divoom_disp_*`: Display mode controller, voice/music visualizer, countdown, hot/screensaver modes

## Reproducing the Dump with `EK-TM4C123GXL`
Wiring (`3.3 V` only — **disconnect Pixoo battery and USB first!**):
- `25Q32 Pin 1 (CS#)` → `PA3`
- `25Q32 Pin 2 (DO)` → `PA4` (`SSI0Rx`)
- `25Q32 Pin 3 (WP#)` → `+3.3 V`
- `25Q32 Pin 4 (GND)` → `GND`
- `25Q32 Pin 5 (DI)` → `PA5` (`SSI0Tx`)
- `25Q32 Pin 6 (CLK)` → `PA2` (`SSI0Clk`)
- `25Q32 Pin 7 (HOLD#)` → `+3.3 V`
- `25Q32 Pin 8 (VCC)` → `+3.3 V`

```powershell
.\tools\tiva_spi_dumper\build_and_dump.ps1 -Flash -Dump -Port COM9
```
