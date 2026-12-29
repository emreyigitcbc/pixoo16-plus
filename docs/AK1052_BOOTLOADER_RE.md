# `AK1052EN048` Bootloader Reverse Engineering (`ak1052_boot_a.bin`)

Analyzed in Ghidra (`ARM:LE:32:v5t`, `142` functions, SHA-256: `46bf80eee44f09d71e25298cdc6d43da17439434a081bf04a6b7d64c21a07b49`).

## 1. Exact Boot Sequence
1. **`Reset` (`0x00000000`):** Disables MMU (CP15 control reg bit 0), zeroes BSS, calls `setup_arm_stacks()` (`0x00001D28`), then jumps to `bootloader_main()` (`0x00004814`).
2. **`mmu_init_tables` (`0x0000457C`):** Configures ARM9 MMU translation tables (`0x00000000..0x00400000`, `0x00400000..0x00800000`, and `0x00800000+` SDRAM/SRAM region).
3. **`uart_debug_init_115200` (`0x0000443C`):** Initializes `UART0` (`RX0/TX0`) at **`115200` baud (`0x1C200`)** for read-only debug output.
4. **`spiflash_init_spip` (`0x000046E8`):** Reads the `SPIP` parameter block (`0x000044`: `GD25Q32B`, JEDEC `0x001640C8`, `4 MB`, `60 MHz`), initializes SPI0, and prints `id:`, `T:`, `P:`, `E:`, `F:`, `C:`, `L:`, `K:`.
5. **`boot_check_hw` (`0x00004678`):** Performs hardware initialization and prints `INIT`.
6. **Handoff to `PROGV1.0.18`:** Calls initialization hooks in `PROGV1.0.18` (`0x0022B604`, `0x0022B458`, `0x002671A0`, `0x00229F44`), then jumps to **`0x0020097C`** (`VME_Main`!).

> **Ghidra Base Address Discovery:** Because the bootloader jumps directly to **`0x0020097C`**, import `backup/extracted/ak1052_prog_v1_0_18.bin` into Ghidra with **`Image Base = 0x00200000`** (`ARM:LE:32:v5t`)!

## 2. Official 10-Entry Partition Table (at `0x00006000` in Bootloader)

| # | Name | Flash Offset | Size | Purpose |
| :---: | :--- | :---: | :---: | :--- |
| 0 | **`BIOS1`** | `0x008000` | `0x004B84` (`19 KB`) | Backup bootloader mirror |
| 1 | **`GIF`** | `0x00E000` | `0x012000` (`72 KB`) | Boot / system GIF storage |
| 2 | **`PROG`** | `0x020000` | `0x08145C` (`517 KB`) | Main firmware Slot A (`PROGV1.0.18`, mapped at `0x00200000`) |
| 3 | **`BOARD`** | `0x0AF000` | `0x000448` (`1.1 KB`) | Board configuration block A |
| 4 | **`PROG1`** | `0x0B0000` | `0x08145C` (`517 KB`) | Main firmware Slot B (OTA mirror — **0 diff bytes vs Slot A**) |
| 5 | **`BOAR1`** | `0x13F000` | `0x000448` (`1.1 KB`) | Board configuration block B |
| 6 | **`PFILE`** | `0x140000` | `0x050000` (`320 KB`) | Persistent files, BT name & pairing keys |
| 7 | **`MOVIE`** | `0x190000` | `0x1B0000` (`1,728 KB`) | Built-in animation & audio/buzzer assets |
| 8 | **`PIC`** | `0x340000` | `0x040000` (`256 KB`) | User pictures storage |
| 9 | **`DIVM`** | `0x380000` | `0x080000` (`512 KB`) | Divoom reserved/user data |
