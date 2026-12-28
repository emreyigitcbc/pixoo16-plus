# UART Protocol (`AK1052EN048` → `GD32F130F4P6TR`)

The main Bluetooth SoC (`AK1052EN048`) communicates with the display MCU (`GD32F130F4P6TR`) over a unidirectional **UART** link connected to `PA10` (`USART0_RX`).

- **Baud Rate:** `230400` bps (`72 MHz / 312 = 230769`, +0.16% error)
- **Format:** `8N1` (8 data bits, no parity, 1 stop bit)
- **Timeout:** `2000 ms` inter-byte timeout resets the state machine to `WAIT_START`

## Packet Framing

```
+------+--------+--------+-----+-------------------------+------+
| 0xAA | LEN_LO | LEN_HI | CMD | PAYLOAD (LEN bytes)     | 0xBB |
+------+--------+--------+-----+-------------------------+------+
```

- `0xAA`: Start-of-frame marker
- `LEN_LO`, `LEN_HI`: Little-endian 16-bit payload length
- `CMD`: Command ID byte
- `PAYLOAD`: `LEN` raw bytes
- `0xBB`: End-of-frame marker

## Stock Firmware Commands (`CMD 0x00..0x06`)

Verified from `proto_handle_command` (`0x08000438`) jump table in `backup/gd32f130_flash_orig.bin`:

| CMD | Name | Payload | Description |
| :---: | :--- | :--- | :--- |
| `0x00` | Draw Frame | Divoom palette-compressed (max `1036` B) | Decoded by `divoom_decode_frame` (`0x0800060C`): `[0xAA][..][..][dur_lo][dur_hi][reset_palette][num_colors][RGB×N][bit-packed 256 pixel indices]`. Ignored when in factory test mode. |
| `0x01` | Set Brightness | `1` byte (`0..100`) | Maps `0..100%` through thresholds `[11,22,33,44,55,66,77,88,100]` to 9 gamma lookup tables. |
| `0x02` | Set Display Power | `1` byte (`0` or `1`) | `1` turns display on (and exits test mode); `0` blanks display. |
| `0x03` | Reserved | — | No-op in stock firmware. |
| `0x04` | Set Rotation | `1` byte (`0..3`) | `0` = 0°, `1` = 90°, `2` = 180°, `3` = 270°. |
| `0x05` | Sleep / Shutdown | `0` bytes | Disables `USART0` + `DMA Ch2`, clears framebuffer, pulls `PA2` low. |
| `0x06` | Factory Test Mode | `1` byte (`0` or `!=0`) | Cycles White / Red / Green / Blue / Static Diagonal / Moving Diagonal (300 ms). |

## Custom Firmware Extension Commands

The custom firmware in `firmware/` keeps compatibility with the framing and stock commands `0x01`, `0x02`, `0x04`, `0x05`, and adds:

| CMD | Name | Payload | Description |
| :---: | :--- | :--- | :--- |
| `0x10` | Raw RGB888 Frame | `768` bytes (`16×16×3`) | Directly writes the entire row-major RGB888 framebuffer and switches out of the boot demo. |
| `0x11` | Set SM16380SC `REG5` | `2` bytes (LE `uint16`) | Live-updates the SM16380SC current gain register (`REG5`, stock default `0x7FFE`). |
| `0x12` | Compact Palette Frame | `[N][RGB×N][bit-packed 256 idx]` | Custom wrapper using the same decoder core as `CMD 0x00` without the 7-byte Divoom header. Ideal for MQTT→BT bridges (e.g., 2 colors = `39` B, 4 colors = `77` B, 16 colors = `177` B). |

> **Can the SM16380SC be configured over UART?**
> Not directly — `SM16380SC` has no UART and no non-volatile memory. However, with our custom firmware, `CMD 0x11` lets you tune its configuration registers on the fly through the `GD32F130F4P6TR`.
