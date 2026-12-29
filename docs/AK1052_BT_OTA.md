# `AK1052EN048` Bluetooth SPP OTA Protocol (`divoom_update_device.c`)

Verified from Thumb disassembly of `backup/extracted/ak1052_prog_v1_0_18.bin` (`Image Base = 0x00200000`).

## Key Finding: NO Cryptographic Signature Check!
`divoom_update_device_check_update` (`0x00235D82`) validates the uploaded firmware using **only a plain unsigned 32-bit byte sum**:

```c
uint32_t sum = 0;
for (uint16_t page = 0; page < ctx->total_pages; page++) {
    uint16_t n = (page == ctx->total_pages - 1) ? (ctx->file_size & 0xFF) : 256;
    if (n == 0) n = 256;
    spi_flash_read_page(target_page(ctx, page), buf, 1); /* 0x00267350 */
    for (uint16_t i = 0; i < n; i++) {
        sum += buf[i];
    }
}
if (sum == ctx->expected_sum) {
    bt_send_cmd(0x99, { 0x00, 0x01 }, 2); /* OK */
    divoom_update_device_update_firmware(ctx); /* 0x00235C72 -> flash & reset */
} else {
    bt_send_cmd(0x99, { 0x00, 0x02 }, 2); /* Checksum fail */
}
```

## Update Lifecycle Functions
| Address | Name | Behavior |
| :--- | :--- | :--- |
| `0x00236172` | `divoom_update_device_erase_target` | Erases `4 KB` sectors (`0x00267380`) on the staging area, then `64 KB` blocks (`0x00267394`) on the backup area while kicking WDT (`0x00266F04`). |
| `0x00235F18` | `divoom_update_device_write_chunk` | Copies `256`-byte chunks into `ctx + 0x38`, writes each page to SPI Flash (`0x00267324`). When `(max_seq + 1) << 8 >= file_size`, calls `divoom_update_device_check_update()`. |
| `0x00235D82` | `divoom_update_device_check_update` | Computes plain 32-bit byte sum of all written pages, compares with `ctx->expected_sum` (`ctx + 0x30`), sends BT command **`0x99`** ACK (`{0x00, 0x01}` ok / `{0x00, 0x02}` fail), and triggers `0x00235C72`. |
| `0x00235C72` | `divoom_update_device_update_firmware` | Updates `PROG`/`PROG1` (and `BIOS1` when applicable) and resets the SoC. |
| `0x00235E88` | `divoom_update_device_check_timeout` | Requests retransmission of missing chunks (`0x05DC` = 1.5 s) or exits on timeout (`0x2710` = 10 s). |

## Verified BLE GATT Service & Characteristics
Observed live on `Pixoo-luna` (`11:75:58:BC:02:8D`, MTU `23` B):
- **Service:** `49535343-fe7d-4ae5-8fa9-9fafd205e455` (ISSC Transparent UART)
- **Notify (RX):** `49535343-1e4d-4bd9-ba61-23c647249616` (also `49535343-aca3-481c-91ec-d85e28a60318`)
- **Write (TX):** `49535343-8841-43f4-a8d4-ecbe34729bb3`

## Verified OTA Command Opcodes (from `bt_send_cmd` @ `0x00211164`)
- **`0x97`** (4 B): `divoom_update_device_send_version` (version reply)
- **`0x98`** (2 or 4 B): `divoom_update_device_init` (init / erase ACK)
- **`0x99`** (2 or 4 B): `divoom_update_device_check_update` (chunk / checksum verify ACK: `{0x00, 0x01}` OK, `{0x00, 0x02}` fail)
- **`0x48`** / **`0x25`**: Status / completion notifications
- Response framing uses `0x55` (data) / `0xAA` (ACK) status bytes via `0x00211048`.

## Safety Recommendation Before Desoldering `25Q32ESIG`
Keep the 6 SPI Flash wires attached until you have tested your **first** custom Bluetooth OTA round-trip (or keep a `CH341A` + SOIC-8 clip handy). Because the bootloader (`ANYKAT3C`) has no interactive UART recovery shell, the Tiva C SPI Flash interface is your only unbrick path if a custom image fails to boot.
