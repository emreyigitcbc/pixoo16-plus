# Stock Firmware Reverse Engineering Report (`GD32F130F4P6TR`)

- **Binary:** `backup/gd32f130_flash_orig.bin` (16,384 bytes; 15,520 bytes used: `0x08000000..0x08003C9F`)
- **SHA-256:** `D99126F63FFF5040C9157BB00F3EB4275FDBD5E1D1D5B94938B91245F7424B67`
- **Option Bytes (`0x1FFFF800`):** `A5 5A FF 00 ...` (RDP/SPC unlocked — no read protection)
- **Toolchain / SDK:** ARMCC (Keil MDK) + GigaDevice GD32F1x0 Standard Peripheral Library (SPL)
- **System Clock:** `72 MHz` (`IRC8M / 2 × 18` PLL, no external crystal)
- **SysTick:** `100 Hz` (`10 ms` tick; display refresh every `20 ms` = `50 Hz`)
- **Ghidra Note:** When importing the raw binary into Ghidra, set **Image Base = `0x08000000`** so all absolute vectors and literal-pool references resolve cleanly.

---

## 1. SM16380SC + SM5166PF Driving Architecture

### 1.1 Row Selection (`matrix_scan_next_row` — `0x080011A0`)
Before switching rows, both `SM5166PF` enable lines are blanked (`PF1 = 1`, `PF0 = 0`), then `PA1 (A)`, `PA2 (B)`, `PA0 (C)` are updated and the target driver is enabled:

| Row (`0..15`) | `PF1` (EN0, active LOW) | `PF0` (EN1, active HIGH) | `PA0` (C) | `PA2` (B) | `PA1` (A) |
| :---: | :---: | :---: | :---: | :---: | :---: |
| `0..7` | `0` | `0` | `(row >> 2) & 1` | `(row >> 1) & 1` | `row & 1` |
| `8..15` | `1` | `1` | `((row - 8) >> 2) & 1` | `((row - 8) >> 1) & 1` | `(row - 8) & 1` |

### 1.2 Timer Synchronization (`matrix_timers_init` — `0x080015B4`)
- **`TIMER1` (Master — GCLK):** `PSC = 5`, `CAR = 1`, `CH0CV = 1` (PWM0 on `PA5` AF2) → `72 MHz / 6 / 2 = 6 MHz` square wave. Outputs Update Event as `TRGO`.
- **`TIMER0` (Slave — Row Scan):** External Clock Mode 1 triggered by `ITR1` (`TIMER1_TRGO`).
  - Normal rows: `CAR = 0x82` (`131` GCLK pulses per row).
  - VSYNC row (`row == 0` when a new frame is latched): `CAR = 0x85` (`134` GCLK pulses).
  - `TIMER0_BRK_UP_TRG_COM_IRQHandler` (`0x0800033C`) pauses `TIMER1`, calls `matrix_scan_next_row()`, updates `CAR`, and resumes `TIMER1`.

### 1.3 SM16380SC Initialization Sequence (`sm16380_init` — `0x08001DE8`)
- `sm16380_send_le_clocks(n)` (`0x08001E80`): Holds `PB1 (LE) = 1` while pulsing `PA7 (DCLK)` `n` times.
- `sm16380_write_config_reg(val16, le_clocks)` (`0x08001EC8`): Shifts 16 bits MSB-first on `PA4/PA3/PA6`, raising `LE = 1` for the final `le_clocks` clocks.
- Boot sequence:
  1. `send_le_clocks(10)` (Reset)
  2. `send_le_clocks(14)` + `write_config_reg(0x67BF, 4)` (`REG1`)
  3. `send_le_clocks(14)` + `write_config_reg(0x0000, 8)` (`REG2`)
  4. `send_le_clocks(14)` + `write_config_reg(0x1002, 16)` (`REG3`)
  5. `send_le_clocks(14)` + `write_config_reg(0x0000, 12)` (`REG4`)
  6. `send_le_clocks(14)` + `write_config_reg(0x0000, 6)` (`REG5` — runtime gain updated to `0x7FFE`)
  7. `send_le_clocks(14)` + `write_config_reg(0x0000, 15)` (`REG6`)
  8. `send_le_clocks(14)` + `write_config_reg(0x0000, 11)` (`REG7`)

### 1.4 Pixel Shift & Gamma Tables (`0x08000544`, `0x08002A00..0x08003BFF`)
- 256 pixels are shifted out every `20 ms` (`50 Hz`).
- Each 8-bit R/G/B value is mapped to a 16-bit PWM value through one of 9 gamma tables (512 B each, `4.5 KB` total in Flash; peak values from `5680` at level 1 up to `64944` at level 9).
- First 15 bits are shifted with `LE = 0`; the 16th bit is shifted with `LE = 1` (`DATA_LATCH`).
- After all 256 pixels are shifted, `g_vsync_ready = 1`; on the next `row == 0` tick, **3 DCLK pulses with `LE = 1`** latch the new frame (**VSYNC**).

---

## 2. Key SRAM Map

| Address | Size | Symbol | Description |
| :--- | :---: | :--- | :--- |
| `0x20000000` | 4 B | `SystemCoreClock` | `72000000` |
| `0x20000004` | 1 B | `g_test_mode` | `0`: normal, `1`: factory test mode |
| `0x20000005` | 1 B | `g_display_on` | Display power flag |
| `0x20000006` | 1 B | `g_frame_cmd_state` | `0xFF` idle, `0xFE` decode pending, `0xFD` brightness dirty |
| `0x20000008` | 4 B | `g_systick_10ms` | 10 ms uptime counter |
| `0x20000010` | 1 B | `g_brightness_level` | `0..9` |
| `0x20000018` | 1 B | `g_matrix_refresh_flag` | Set every 20 ms |
| `0x20000020` | 4 B | `g_scan_state` | `[0]=row`, `[1]=reg_update_req`, `[2]=vsync_ready`, `[3]=scan_enable` |
| `0x20000040` | 8 B | `g_sm16380_cfg` | `[2..3]=REG5 gain (0x7FFE)`, `[4..7]=active gamma table pointer` |
| `0x2000004C` | 36 B | `g_gamma_tables[9]` | Pointers to `0x08002A00..0x08003A00` |
| `0x20000080` | 1036 B | `g_uart_frame_buf` | Raw `CMD 0` frame buffer |
| `0x2000048C` | 768 B | `g_framebuffer[256][3]` | 16×16 RGB888 framebuffer |
| `0x2000078C` | 32 B | `g_decoder_ctx` | Divoom palette decoder state |
| `0x200007AC` | 768 B | `g_palette_buf[256][3]` | Active color palette |
| `0x20000AAC` | 64 B | `g_uart_dma_buf` | Circular DMA Ch2 RX buffer |
| `0x20000AEC` | 256 B | `g_uart_ring_buf` | UART RX ring buffer |
| `0x20000BFC` | 80 B | `g_proto_parser` | UART packet parser state machine |

---

## 3. Application Function Map (Non-SPL)

Standard GD32F1x0 SPL/HAL functions (`gpio_*`, `timer_*`, `dma_*`, `usart_*`, `rcu_*`, `nvic_*`, `exti_*`, `fwdgt_*`) and ARM runtime helpers (`__aeabi_memcpy/memset/memclr`) are omitted for brevity.

### Startup, Main Loop & Interrupts
| Address | Name | Summary |
| :--- | :--- | :--- |
| `0x080002C8` | `SystemInit` | Resets RCU, calls `system_clock_72m_irc8m()`, sets `VTOR = 0x08000000`. |
| `0x080021C4` | `system_clock_72m_irc8m` | Configures IRC8M/2 × 18 PLL = 72 MHz. |
| `0x08002214` | `systick_config_10ms` | Configures SysTick for 100 Hz (10 ms). |
| `0x08001F4C` | `main` | Calls `app_main_loop()`. |
| `0x08000828` | `system_board_init` | Initializes NVIC, SysTick, state, GPIO, UART, decoder, matrix, FWDGT, timers. |
| `0x08001420` | `app_main_loop` | Superloop: `fwdgt_reload`, `app_matrix_loop`, `uart_proto_poll`, `app_test_mode_task`. |
| `0x080004E4` | `app_state_init` | Clears globals and framebuffer. |
| `0x08001A8C` | `fwdgt_setup` | Configures Free Watchdog (~1 s timeout). |
| `0x080002C2` | `SysTick_Handler` | Calls `systick_tick_10ms()`. |
| `0x08001438` | `systick_tick_10ms` | Sets 20 ms refresh flag and 300 ms test animation flag. |
| `0x08000424` | `delay_decrement` | Decrements delay counter at `0x20000070`. |
| `0x0800033C` | `TIMER0_BRK_UP_TRG_COM_IRQHandler` | Main 1/16 row scan ISR (`matrix_scan_next_row`). |
| `0x08000398` | `TIMER13_IRQHandler` | Calls `key_scan_tick()`. |
| `0x080003B8` | `TIMER14_IRQHandler` | Calls `matrix_scan_next_row_sw_gclk()`. |
| `0x080003D8` | `TIMER15_IRQHandler` | Increments counter at `0x20000030`. |
| `0x08000272` | `EXTI4_15_IRQHandler` | `EXTI5` fallback row scan trigger. |
| `0x08000214` | `DMA_Channel1_2_IRQHandler` | `USART0_RX` DMA half/full transfer ISR. |
| `0x08000254` | `DMA_Channel3_4_IRQHandler` | Clears `DMA Ch4` flag (unused). |

### LED Matrix Driver (`SM16380SC` / `SM5166PF`)
| Address | Name | Summary |
| :--- | :--- | :--- |
| `0x0800086C` | `gpio_matrix_init` | Initializes the 11 matrix pins from table `0x08002974`. |
| `0x080015B4` | `matrix_timers_init` | Sets up `TIMER1` (6 MHz GCLK master) and `TIMER0` (`ITR1` slave). |
| `0x080004DC` | `gclk_timer_enable` | Enables `TIMER1`. |
| `0x080009D0` | `matrix_hardware_init` | Blanks rows, sets brightness 100%, runs `sm16380_init()`. |
| `0x08001DE8` | `sm16380_init` | Sends reset + `REG1..REG7` config sequence and first frame. |
| `0x08001E80` | `sm16380_send_le_clocks` | Pulses `DCLK` `n` times while `LE = 1`. |
| `0x08001EC8` | `sm16380_write_config_reg` | Shifts 16-bit register MSB-first with trailing `LE` clocks. |
| `0x08001F30` | `sm16380_update_gain` | Writes runtime `REG5` gain (`0x7FFE`). |
| `0x08000544` | `sm16380_write_pixel_rgb` | Parallel bit-bang of 16-bit gamma-mapped R/G/B pixel. |
| `0x08000518` | `matrix_send_frame` | Sends all 256 pixels from `g_framebuffer`. |
| `0x080009B8` | `matrix_push_frame` | Safely shifts a frame and sets `vsync_ready = 1`. |
| `0x080011A0` | `matrix_scan_next_row` | Advances row `0..15`, performs blanking & VSYNC latch. |
| `0x08000A2C` | `matrix_scan_next_row_sw_gclk` | Software-bit-banged GCLK fallback scanner. |
| `0x08001EB0` | `gclk_pulse_134` | Generates 134 software GCLK pulses on `PA5`. |
| `0x08001314` | `matrix_reset_row_scan` | Resets row index to `0`. |
| `0x080013D0` | `matrix_set_power` | Toggles display on/off. |
| `0x08001344` | `matrix_set_brightness` | Maps `0..100` to 9 gamma lookup tables. |
| `0x080013AC` | `matrix_brightness_init` | Sets default brightness to `100%` (level 9). |
| `0x08000508` | `matrix_select_gamma_table` | Updates active gamma table pointer. |
| `0x08000938` | `app_display_task` | Decodes pending frame (`0xFE`) and handles gain updates. |
| `0x0800099C` | `app_matrix_loop` | Calls `app_display_task()` + `matrix_push_frame()` at 50 Hz. |
| `0x08001400` | `frame_request_decode` | Sets `g_frame_cmd_state = 0xFE`. |
| `0x0800140C` | `frame_mark_brightness_dirty` | Sets `g_frame_cmd_state = 0xFD` if idle. |

### UART Protocol & Divoom Frame Decoder
| Address | Name | Summary |
| :--- | :--- | :--- |
| `0x080016E8` | `uart_proto_init` | Initializes `PA10`, `USART0` (230400 8N1), and `DMA Ch2`. |
| `0x0800173C` | `uart_proto_deinit` | Disables `DMA Ch2` and `USART0`. |
| `0x080026E4` | `usart0_gpio_init` | Configures `PA10` as AF1 with pull-up. |
| `0x0800271C` | `usart0_init_230400` | Configures `USART0` RX-only @ `230400` baud. |
| `0x0800269C` | `usart0_dma_rx_config` | Sets up circular `DMA Ch2` RX. |
| `0x08001788` | `uart_dma_half_cb` | Copies first 32 B of DMA buffer to ring buffer. |
| `0x08001754` | `uart_dma_full_cb` | Copies second 32 B of DMA buffer to ring buffer. |
| `0x080017BC` | `uart_proto_poll` | Parses `0xAA [LEN_LO][LEN_HI][CMD][PAYLOAD] 0xBB` packets. |
| `0x080016D8` | `proto_dispatch_packet` | Calls `proto_handle_command()`. |
| `0x08000438` | `proto_handle_command` | Dispatches `CMD 0x00..0x06` (see [PROTOCOL.md](PROTOCOL.md)). |
| `0x080005F4` | `divoom_decoder_init` | Clears palette decoder state. |
| `0x0800060C` | `divoom_decode_frame` | Decodes Divoom palette-compressed 16×16 frames. |
| `0x0800075C` | `pixel_rotate_index` | Rotates pixel index (0°/90°/180°/270°, table at `0x08002868`). |
| `0x0800078C` | `divoom_set_rotation` | Sets rotation mode `0..3`. |
| `0x08000790` | `rgb_copy_from_indexed` | Copies 3-byte RGB from indexed array. |
| `0x080007A4` | `rgb_copy_to_indexed` | Copies 3-byte RGB into indexed array. |
| `0x080007B8` | `calc_bits_per_pixel` | Computes bits-per-pixel (`1..8`) from palette size. |
| `0x080007E4` | `bitstream_read_index` | Extracts `bpp`-bit palette index from bitstream. |

### Factory Test Mode & Button Scanner
| Address | Name | Summary |
| :--- | :--- | :--- |
| `0x08001530` | `app_test_mode_task` | Cycles White / Red / Green / Blue / Static Diag / Moving Diag. |
| `0x080014C8` | `fb_fill_rgb` | Fills framebuffer with solid RGB color. |
| `0x080013BC` | `fb_set_pixel_idx` | Writes RGB pixel by linear index `0..255`. |
| `0x0800090C` | `fb_set_pixel_xy` | Bounds-checked `(x, y)` pixel write. |
| `0x080014F8` | `test_pattern_static_diagonal` | Draws static white diagonal line. |
| `0x08001474` | `test_pattern_diagonal_sweep` | Draws scrolling white double-diagonal line. |
| `0x08001A3C` | `key_read_pa9` | Reads `PA9` (`0x0C` if active, else `0`). |
| `0x08001980` | `key_debounce_fsm` | Short/long/repeat key debounce state machine. |
| `0x08001A74` | `key_scan_tick` | Polls `PA9`, runs FSM, pushes events to FIFO. |
| `0x08001A50` | `key_fifo_push` | Pushes event to 16-byte queue (`0x20000C4C`). |
| `0x08001A0C` | `key_fifo_pop` | Pops event from 16-byte queue. |
| `0x080019F4` | `test_key_poll` | Advances test pattern on short release (`0x8C`). |
