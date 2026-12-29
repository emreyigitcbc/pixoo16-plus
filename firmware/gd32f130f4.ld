/* Linker script for GigaDevice GD32F130F4P6TR (Cortex-M3)
 * Flash: 12 KB @ 0x08001000 (pages 4..15; pages 0..3 hold the 4 KB UART bootloader)
 * SRAM:   4 KB @ 0x20000000 (top 32 B reserved for bootloader magic word)
 */

MEMORY
{
    FLASH (rx)  : ORIGIN = 0x08001000, LENGTH = 12K
    SRAM  (rwx) : ORIGIN = 0x20000000, LENGTH = 0x0FE0
}

_estack = 0x20000FE0;

ENTRY(Reset_Handler)

SECTIONS
{
    .isr_vector :
    {
        . = ALIGN(4);
        KEEP(*(.isr_vector))
        . = ALIGN(4);
    } > FLASH

    .text :
    {
        . = ALIGN(4);
        *(.text*)
        *(.rodata*)
        . = ALIGN(4);
    } > FLASH

    _sidata = LOADADDR(.data);

    .data :
    {
        . = ALIGN(4);
        _sdata = .;
        *(.data*)
        . = ALIGN(4);
        _edata = .;
    } > SRAM AT > FLASH

    .bss :
    {
        . = ALIGN(4);
        _sbss = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(4);
        _ebss = .;
    } > SRAM

    /DISCARD/ :
    {
        *(.note*)
        *(.comment*)
        *(.ARM.exidx*)
        *(.ARM.extab*)
    }
}
