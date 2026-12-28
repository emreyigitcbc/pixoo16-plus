# Hardware Architecture — Divoom Pixoo 16x16 (REV1-4)

- **PCB Marking:** `Pixoo LEDBoard`, `REV1-4`, Date: `20220113`
- **Target MCU (LED Matrix Controller):** GigaDevice `GD32F130F4P6TR`
  - Package: TSSOP-20
  - Core: ARM Cortex-M3 r2p1 @ **72 MHz** (internal IRC8M/2 × 18 PLL, no external crystal)
  - Memory: **16 KB Flash**, **4 KB SRAM**
- **Main / Bluetooth SoC:** Anyka `AK1052EN048` (QFN-48, 2.4 GHz PCB antenna, 24 MHz crystal)
  - External Storage: GigaDevice `25Q32ESIG` (32 Mbit / 4 MB SPI NOR Flash)
  - Debug Pads: `RX0` / `TX0` test pads on PCB

## Dual-MCU Subsystem Split

The Pixoo 16x16 uses a **two-chip architecture**. Understanding which chip owns each peripheral is essential before writing custom firmware:

| Peripheral / Feature | Owner Chip | Notes |
| :--- | :--- | :--- |
| 16×16 RGB LED Matrix (48 ch) | **GD32F130F4P6TR** | 3× `SM16380SC` (SSOP-24, 16-ch constant-current PWM column drivers) |
| 1/16 Row Scanning | **GD32F130F4P6TR** | 2× `SM5166PF` (SOP-16, 8-ch row drivers; EN0 active LOW, EN1 active HIGH) |
| UART Link (SoC → Display) | **AK1052EN048 → GD32F130** | `PA10` (`USART0_RX`, 230400 baud, 8N1, DMA Ch2) |
| Factory Test Button Input | **GD32F130F4P6TR** | `PA9` (`GPIOA_ISTAT` bit 9, polled by `TIMER13` ISR in stock FW) |
| **Bluetooth (Classic / BLE)** | **AK1052EN048** | Handles wireless pairing, app comms, and streams frames over UART to GD32 |
| **Microphone** | **AK1052EN048** | Used for music visualization / audio-reactive modes; processed on AK1052 |
| **Buzzer** | **AK1052EN048** | Audible feedback / alarms; not wired to GD32F130 |
| **Power Button** | **AK1052EN048** | Power control / standby logic; sends sleep command (`CMD 0x05`) to GD32 |
| **Function Button** | **AK1052EN048** | Mode / brightness / profile switching; sends updated frames/commands over UART |
| **I2C RTC** | **AK1052EN048** | `CHMC D8563F` (U12, PCF8563-compatible real-time clock) |
| **3.3 V / 5 V Power & Charging** | Discrete PMIC | `3201-33` (U4, 3.3 V LDO), `AL394` + `4R7` inductor (5 V DC-DC), `FP810x` Li-ion charger, 3-pin 18650 cell |

> **Implication for Custom Firmware:** Replacing the `GD32F130F4P6TR` firmware gives you complete low-level control over the LED matrix, gamma curves, refresh rate, and SM16380SC registers while keeping the `AK1052EN048` responsible for Bluetooth, microphone, buzzer, power button, and function button. Future work can also reverse-engineer the `AK1052EN048` / `25Q32ESIG` SPI Flash image to customize those peripherals or tunnel OTA updates to the GD32 over UART.

## GD32F130F4P6TR Pinout (Verified from Stock Firmware)

| GD32 Pin | Port/Bit | Direction / AF | Reset Init | Function |
| :--- | :--- | :--- | :---: | :--- |
| `PA0` | `GPIOA[0]` | Out PP 50 MHz | `0` | `SM5166PF` Row Address **C** (bit 2) |
| `PA1` | `GPIOA[1]` | Out PP 50 MHz | `0` | `SM5166PF` Row Address **A** (bit 0) |
| `PA2` | `GPIOA[2]` | Out PP 50 MHz | `0` | `SM5166PF` Row Address **B** (bit 1) |
| `PA3` | `GPIOA[3]` | Out PP 50 MHz | `0` | `SM16380SC` **SDI_G** (Green data) |
| `PA4` | `GPIOA[4]` | Out PP 50 MHz | `0` | `SM16380SC` **SDI_R** (Red data) |
| `PA5` | `GPIOA[5]` | **AF2** (`TIMER1_CH0`) | `0` | `SM16380SC` **GCLK** (6 MHz PWM grayscale clock) |
| `PA6` | `GPIOA[6]` | Out PP 50 MHz | `0` | `SM16380SC` **SDI_B** (Blue data) |
| `PA7` | `GPIOA[7]` | Out PP 50 MHz | `0` | `SM16380SC` **DCLK** (shared data clock) |
| `PB1` | `GPIOB[1]` | Out PP 50 MHz | `0` | `SM16380SC` **LE** (shared latch enable) |
| `PF0` | `GPIOF[0]` | Out PP 50 MHz | `0` | `SM5166PF #2` **EN** (active **HIGH**, rows 8..15) |
| `PF1` | `GPIOF[1]` | Out PP 50 MHz | `1` | `SM5166PF #1` **EN** (active **LOW**, rows 0..7) |
| `PA9` | `GPIOA[9]` | Input | — | Factory test key input (`ISTAT` bit 9) |
| `PA10` | `GPIOA[10]` | **AF1** (`USART0_RX`, PU) | — | `AK1052EN048` → `GD32` UART RX (`230400` 8N1) |
| `PA13` | `GPIOA[13]` | SWDIO | — | SWD debug/programming (TSSOP-20 pin 19) |
| `PA14` | `GPIOA[14]` | SWCLK | — | SWD debug/programming (TSSOP-20 pin 20) |
