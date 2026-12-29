/* Linker script for AK1052EN048 PROGV1.0.18 wireless handler code cave
 * Mapped inside PROG's 0x8F000 partition at VA 0x0028E000 (SPI Flash 0x0AE000).
 */
MEMORY
{
    CAVE (rx) : ORIGIN = 0x0028E000, LENGTH = 4096
}

ENTRY(wireless_cmd_handler)

SECTIONS
{
    .text : {
        KEEP(*(.text.entry))
        *(.text*)
        *(.rodata*)
    } > CAVE

    /DISCARD/ : {
        *(.ARM.exidx*)
        *(.ARM.attributes*)
        *(.comment*)
        *(.note*)
    }
}
