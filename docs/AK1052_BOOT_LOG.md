# `AK1052EN048` Cold Boot & Debug UART Analysis (`115200` 8N1)

Captured from the PCB `RX0/TX0` test pads connected to the **Anyka `AK1052EN048`** Bluetooth/audio SoC at **`115200` baud, 8N1**.

> **Privacy Note:** Raw logs are stored locally under `logs/` (gitignored). Device MAC address and Bluetooth LinkKey have been redacted below.

## 1. Boot & SDK Versions
- **Firmware Version:** `V1.0.18`
- **DrvLib:** `DrvLib10E V1.1.21` (Jun 02 2022 17:21:48)
- **LibKernel:** `V1.1.21` (Mar 31 2022 17:59:27)
- **Rdrive:** `V1.0.01` (May 31 2019 16:47:57)
- **SMCORE:** `V1.1.6`
- **memlib:** `V0.0.7_for 10T` (`malloc` arena: `0x00804300`, size `0x00018D00` = `101.6 KB`)
- **Bluetooth Stack:** `BtModule V1.0.31` (Jan 22 2021), `BALib BlueAT2_V0.0.143`, `BBLib2 V0.4.00--svn1514-t3`
- **Device Name:** `Pixoo-luna` (BR/EDR + BLE enabled; SPP/RFCOMM + GATT Base, ANCS, CTS)

## 2. SPI NOR Flash (`25Q32ESIG`) & Config Map
- **JEDEC ID:** `0x001640C8` (GigaDevice GD25Q32E — **4 MB / `0x400000` bytes**)
- **Page / Erase Sector:** `256` B page (`0x100`), `4096` B sector (`0x1000`)
- **SPI Clock:** `60 MHz` (`0x03938700`)
- **`divoom_config_lock_init` regions:**
  - `item 0`: `224..512`
  - `item 1`: `5120..6400`
  - `item 2`: `6400..13312`
  - `item 3`: `13312..14336`
  - `item 4`: `128..224`
  - `item 5`: `2816..5120`
  - `item 6`: `14336..16384`

## 3. Peripherals Observed in Live Boot Log
| Subsystem | Log Evidence | Details |
| :--- | :--- | :--- |
| **Buttons** | `key_num: 2`, `[KEY:78,0]`, `[key]EVT_USER_KEY` | Two hardware keys mapped to `AK1052EN048` (Power + Function). Short presses cycle `divoom_disp_ctrl_next_mode`. |
| **Buzzer** | `divoom_buzzer_init:!` | Owned and initialized directly by `AK1052EN048`. |
| **Microphone** | `MIC ON`, `ADCS ON`, `adc sr = 0x00001f40` | **8000 Hz** (`0x1F40`) ADC sampling driving `divoom_disp_voice_ctrl_main` (music visualizer mode 4). |
| **Bluetooth** | `SPP init!`, `divoom start ble`, `HCI_Connection_Complete` | Dual-mode BR/EDR (SPP/RFCOMM) + BLE (GATT/ANCS/CTS). Prints pairing events and `BSA` packet counters every ~10 s. |
| **RTC (`D8563F`)** | `RTC_time:0-1:0-24-14`, `[divoom_rtc_test:298] 00H: 0` | Live I2C clock readout every 2 s. |
| **Display Modes** | `divoom_disp_ctrl_set_mode: <old>, <new>` | Mode `0` = Light/Env, `1` = Clock/Info, `2` = Hot/Screensaver (`start_page: 6971`), `4` = Music Visualizer, `13`/`14` = System/Blue. |
| **Power / Clocks** | `V:00000e86`, `F:0f424000`, `M:0000a0c0` | Battery voltage in mV (`3.72 V`), CPU clock (`256 MHz`), free heap (`~41–48 KB`), auto power-off `10800` s (3 h). |

## 4. Redacted Boot Snippet
```text
id:001640c8  T:00400000  P:00000100  E:00001000  C:03938700
DrvLib10E V1.1.21_Jun 02 2022_17:21:48
LibKernel V1.1.21_Mar 31 2022_17:59:27
firmware version: V1.0.18!
SMCORE lib version: V1.1.6!
divoom_buzzer_init:!
Init OK!
br/edr & le: Addr:<REDACTED>, Device Name:Pixoo-luna
BtModule Version V1.0.31_Jan 22 2021_14:33:32
[bt]bt init success! use time:523
[bt]SPP init!  [bt]ATT init!
MIC ON / ADCS ON / adc sr = 0x00001f40
[KEY:78,0] -> divoom_disp_ctrl_next_mode: 0 -> 1 -> 2 -> 4
```
