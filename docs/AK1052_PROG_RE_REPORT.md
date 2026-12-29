# `AK1052EN048` Main Firmware Reverse Engineering (`PROGV1.0.18`)

- **Binary:** `backup/extracted/ak1052_prog_v1_0_18.bin` (`589,824` bytes, `Slot A == Slot B` bit-for-bit)
- **Header (`0x000000..0x000043`):** `PROGV1.0.18`, `Jun 30 2023`, `11:43:12`, `Speaker`, `Blue`, magic `ZZZZ` (`5A 5A 5A 5A`)
- **Architecture:** ARM9 **Thumb** (`ARM:LE:32:v5t`)
- **Ghidra Image Base:** **`0x00200000`** (`0x00200000..0x0028FFFF`)
- **Entry Point (`VME_Main`):** **`0x0020097C`** (Thumb — called directly from `bootloader_main` @ `0x00004814`)
- **First Code Byte:** `0x00200044` (`f8 b5` = `push {r3-r7, lr}`)

## Key Module Map (Verified Virtual Addresses)

| Module | Source Path | Key Strings / Address | Role |
| :--- | :--- | :--- | :--- |
| **Main Entry** | — | `0x0020097C` (`VME_Main`) | Initializes OS tasks, config, buzzer, BT stack, and display controller. |
| **OTA Updater** | `divoom_update_device.c` | `0x00235F7C` (`update_bios`)<br>`0x00235FAC` (`update_firmware`)<br>`0x00236000` (`check_update`)<br>`0x002363D0` (`"BIOS1"`) | Bluetooth SPP OTA updater with checksum verification (`%s: it fails to check sum! %x:%x`). Updates both `PROG`/`PROG1` firmware and `BIOS1` bootloader partitions, then resets. |
| **Display Driver** | `divoom_screeen_drvier.c` | `0x00224A44`<br>`0x00224A94` (`divoom_screen_direction`) | Sends `0xAA [LEN_LO][LEN_HI][CMD][PAYLOAD] 0xBB` packets over UART (`230400` 8N1) to `GD32F130F4P6TR`. |
| **BT App Protocol** | `divoom_app_protocol.c` | `0x002113B4..0x00212F84`<br>`0x002697EC..0x00269890` | Parses Divoom mobile app SPP/BLE commands, downloads files, manages OTA state. |
| **Buzzer** | — | `0x00214ACC` (`divoom_buzzer_init`) | Drives onboard buzzer for boot beep, alarms, and feedback. |
| **Microphone / Voice** | `divoom_disp_voice_ctrl.c` | `0x002084E4..0x002086C4`<br>`0x0022937C` (`MIC ON`)<br>`0x002293D4` (`ADCS ON`) | Samples onboard mic at `8000 Hz` (`0x1F40`) for music visualizer & voice-reactive modes. |

## Note on Ghidra MCP
The Ghidra MCP server stays attached to the first program opened in CodeBrowser (`ak1052_boot_a.bin`). To inspect `ak1052_prog_v1_0_18.bin` directly via MCP, close the `ak1052_boot_a.bin` tab in Ghidra and leave `ak1052_prog_v1_0_18.bin` (with **Image Base = `0x00200000`**) as the open program.
