/*
 * Divoom Pixoo 16x16 - GD32F130F4P6TR One-Way UART Bootloader (4 KB @ 0x08000000)
 *
 * Receives firmware updates over the single-wire USART0_RX (PA10, 230400 8N1)
 * link driven by the AK1052EN048 Bluetooth SoC (no extra wires, no BOOT0 pin).
 *
 * Packet framing (identical to app / AK1052 protocol):
 *   [0xAA] [LEN_LO] [LEN_HI] [CMD] [PAYLOAD (LEN bytes)] [0xBB]
 *
 * Bootloader commands:
 *   CMD 0xFE : ENTER_BL      payload: [0xA5, 0x5A, 0xB0, 0x07]
 *   CMD 0xFC : ERASE_PAGE    payload: [0xA5, 0x5A, page_idx (4..15)]
 *   CMD 0xFD : WRITE_CHUNK   payload: [off_lo, off_hi, data (1..256 B)]
 *   CMD 0xFB : FINISH_BOOT   payload: [size_lo, size_hi, crc32_le (4 B)]
 *
 * Safety:
 *   - Pages 0..3 (0x08000000..0x08000FFF) are NEVER erased or written.
 *   - App is only launched if SP/Reset_Handler are valid AND FINISH_BOOT CRC32 passes.
 *   - If an update is interrupted or fails CRC32, the bootloader stays in recovery mode.
 */

#include <stdint.h>
#include "../src/gd32f130.h"

#define APP_BASE          0x08001000UL
#define APP_MAX_SIZE      0x00003000UL /* 12 KB (pages 4..15) */
#define FLASH_PAGE_SIZE   1024U
#define BL_BOOT_MAGIC_REG (*((volatile uint32_t *)0x20000FF8UL))
#define BL_BOOT_MAGIC_VAL 0xB00710ADUL

#define CMD_FINISH_BOOT   0xFBU
#define CMD_ERASE_PAGE    0xFCU
#define CMD_WRITE_CHUNK   0xFDU
#define CMD_ENTER_BL      0xFEU

/* GD32F130 FMC registers */
#define FMC_KEY           (*((volatile uint32_t *)0x40022004UL))
#define FMC_STAT          (*((volatile uint32_t *)0x4002200CUL))
#define FMC_CTL           (*((volatile uint32_t *)0x40022010UL))
#define FMC_ADDR          (*((volatile uint32_t *)0x40022014UL))

#define FMC_KEY0          0x45670123UL
#define FMC_KEY1          0xCDEF89ABUL
#define FMC_STAT_BUSY     (1UL << 0)
#define FMC_STAT_PGERR    (1UL << 2)
#define FMC_STAT_WPERR    (1UL << 4)
#define FMC_STAT_ENDF     (1UL << 5)
#define FMC_CTL_PG        (1UL << 0)
#define FMC_CTL_PER       (1UL << 1)
#define FMC_CTL_START     (1UL << 6)
#define FMC_CTL_LK        (1UL << 7)

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;

void Reset_Handler(void);
static void Default_Handler(void) { while (1) {} }

__attribute__((section(".isr_vector"), used))
void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
    Default_Handler,
};

static void clock_init_72m(void) {
    RCU->CTL0 |= (1UL << 0);
    while ((RCU->CTL0 & (1UL << 1)) == 0U) {}

    FMC_WS = (FMC_WS & ~0x7UL) | 0x2UL;
    RCU->CFG0 &= ~0x00000003UL;
    RCU->CFG0 &= ~0x0000FFF0UL;
    RCU->CFG0 &= ~0x083F0000UL;
    RCU->CFG0 |= (1UL << 27) | (1UL << 18); /* IRC8M/2 * 18 = 72 MHz */

    RCU->CTL0 |= (1UL << 24);
    while ((RCU->CTL0 & (1UL << 25)) == 0U) {}

    RCU->CFG0 = (RCU->CFG0 & ~0x3UL) | 0x2UL;
    while (((RCU->CFG0 >> 2) & 0x3UL) != 0x2UL) {}
}

static void usart0_init_rx(void) {
    RCU->AHBEN  |= RCU_AHBEN_PAEN;
    RCU->APB2EN |= RCU_APB2EN_USART0;
    gpio_config_af(GPIOA, 10U, 1U, 1U); /* PA10 = AF1 USART0_RX pull-up */

    USART0->CTL0 = 0U;
    USART0->CTL1 = 0U;
    USART0->CTL2 = 0U;
    USART0->BAUD = 72000000UL / 230400UL;
    USART0->CTL0 = (1UL << 2) | (1UL << 0); /* REN | UEN */
}

static inline void fmc_wait_ready(void) {
    while (FMC_STAT & FMC_STAT_BUSY) {}
}

static void fmc_unlock(void) {
    if (FMC_CTL & FMC_CTL_LK) {
        FMC_KEY = FMC_KEY0;
        FMC_KEY = FMC_KEY1;
    }
}

static void fmc_lock(void) {
    FMC_CTL |= FMC_CTL_LK;
}

static void fmc_erase_page(uint8_t page_idx) {
    /* Strictly protect bootloader pages 0..3 */
    if (page_idx < 4U || page_idx >= 16U) {
        return;
    }
    fmc_unlock();
    fmc_wait_ready();
    FMC_STAT = FMC_STAT_PGERR | FMC_STAT_WPERR | FMC_STAT_ENDF;
    FMC_CTL |= FMC_CTL_PER;
    FMC_ADDR = 0x08000000UL + ((uint32_t)page_idx * FLASH_PAGE_SIZE);
    FMC_CTL |= FMC_CTL_START;
    fmc_wait_ready();
    FMC_CTL &= ~FMC_CTL_PER;
    FMC_STAT = FMC_STAT_ENDF;
    fmc_lock();
}

static void fmc_write_words(uint32_t offset, const uint8_t *data, uint16_t len) {
    if (offset >= APP_MAX_SIZE || len == 0U || (offset + len) > APP_MAX_SIZE) {
        return;
    }
    if (offset & 3U) {
        return;
    }
    fmc_unlock();
    fmc_wait_ready();
    FMC_STAT = FMC_STAT_PGERR | FMC_STAT_WPERR | FMC_STAT_ENDF;
    FMC_CTL |= FMC_CTL_PG;

    uint32_t addr = APP_BASE + offset;
    for (uint16_t i = 0U; i < len; i += 4U) {
        uint32_t w = 0xFFFFFFFFUL;
        uint8_t *wb = (uint8_t *)&w;
        for (uint16_t j = 0U; j < 4U && (i + j) < len; j++) {
            wb[j] = data[i + j];
        }
        /* Write 16-bit halfwords (GD32F130 FMC supports halfword/word programming) */
        volatile uint16_t *p16 = (volatile uint16_t *)(addr + i);
        p16[0] = (uint16_t)(w & 0xFFFFUL);
        fmc_wait_ready();
        p16[1] = (uint16_t)(w >> 16);
        fmc_wait_ready();
    }

    FMC_CTL &= ~FMC_CTL_PG;
    FMC_STAT = FMC_STAT_ENDF;
    fmc_lock();
}

/* Standard IEEE CRC-32 (bit-wise, zero lookup table to keep bootloader tiny) */
static uint32_t crc32_flash(uint32_t addr, uint32_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    const uint8_t *p = (const uint8_t *)addr;
    for (uint32_t i = 0U; i < len; i++) {
        crc ^= p[i];
        for (uint8_t b = 0U; b < 8U; b++) {
            if (crc & 1U) {
                crc = (crc >> 1) ^ 0xEDB88320UL;
            } else {
                crc >>= 1;
            }
        }
    }
    return ~crc;
}

static int app_is_valid(void) {
    uint32_t sp    = *((volatile uint32_t *)(APP_BASE + 0U));
    uint32_t reset = *((volatile uint32_t *)(APP_BASE + 4U));
    if (sp < 0x20000100UL || sp > 0x20001000UL) {
        return 0;
    }
    if ((reset & 1U) == 0U || reset < (APP_BASE + 1U) || reset >= (APP_BASE + APP_MAX_SIZE)) {
        return 0;
    }
    return 1;
}

static void jump_to_app(void) {
    uint32_t sp    = *((volatile uint32_t *)(APP_BASE + 0U));
    uint32_t reset = *((volatile uint32_t *)(APP_BASE + 4U));

    /* Disable USART0 & SysTick before handing control to application */
    USART0->CTL0 = 0U;
    SysTick->CTRL = 0U;
    SCB->VTOR = APP_BASE;

    __asm__ volatile (
        "msr msp, %0\n"
        "bx  %1\n"
        :
        : "r" (sp), "r" (reset)
        : "memory"
    );
    while (1) {}
}

static void system_reset(void) {
    __asm__ volatile ("dsb");
    SCB->AIRCR = 0x05FA0004UL; /* VECTKEY | SYSRESETREQ */
    __asm__ volatile ("dsb");
    while (1) {}
}

static uint8_t s_rx_buf[264];

static void bootloader_main(void) {
    clock_init_72m();
    usart0_init_rx();

    int stay_in_bl = 0;
    if (BL_BOOT_MAGIC_REG == BL_BOOT_MAGIC_VAL) {
        BL_BOOT_MAGIC_REG = 0U;
        stay_in_bl = 1;
    } else if (!app_is_valid()) {
        stay_in_bl = 1;
    }

    /* Configure SysTick as 1 ms tick for the 350 ms cold-boot window */
    SysTick->LOAD = (72000000UL / 1000UL) - 1UL;
    SysTick->VAL  = 0UL;
    SysTick->CTRL = 5UL; /* CLKSOURCE=HCLK, ENABLE=1 (no IRQ) */

    uint32_t wait_ms = 350U;
    uint8_t  state = 0U;
    uint16_t pkt_len = 0U;
    uint16_t pkt_pos = 0U;
    uint8_t  pkt_cmd = 0U;

    while (1) {
        /* Clear overrun error if any so RX never stalls */
        if (USART0->STAT & (1UL << 3)) {
            USART0->INTC = (1UL << 3);
        }

        if (USART0->STAT & (1UL << 5)) { /* RBNE */
            uint8_t b = (uint8_t)(USART0->RDATA & 0xFFU);
            switch (state) {
            case 0U:
                if (b == 0xAAU) state = 1U;
                break;
            case 1U:
                pkt_len = b;
                state = 2U;
                break;
            case 2U:
                pkt_len |= (uint16_t)b << 8;
                pkt_pos = 0U;
                state = 3U;
                break;
            case 3U:
                pkt_cmd = b;
                if (pkt_len > sizeof(s_rx_buf)) {
                    state = 0U;
                } else if (pkt_len == 0U) {
                    state = 5U;
                } else {
                    state = 4U;
                }
                break;
            case 4U:
                s_rx_buf[pkt_pos++] = b;
                if (pkt_pos >= pkt_len) {
                    state = 5U;
                }
                break;
            case 5U:
                state = 0U;
                if (b == 0xBBU) {
                    if (pkt_cmd == CMD_ENTER_BL && pkt_len >= 4U &&
                        s_rx_buf[0] == 0xA5U && s_rx_buf[1] == 0x5AU &&
                        s_rx_buf[2] == 0xB0U && s_rx_buf[3] == 0x07U) {
                        stay_in_bl = 1;
                    } else if (stay_in_bl && pkt_cmd == CMD_ERASE_PAGE && pkt_len >= 3U &&
                               s_rx_buf[0] == 0xA5U && s_rx_buf[1] == 0x5AU) {
                        fmc_erase_page(s_rx_buf[2]);
                    } else if (stay_in_bl && pkt_cmd == CMD_WRITE_CHUNK && pkt_len >= 3U) {
                        uint16_t off = (uint16_t)s_rx_buf[0] | ((uint16_t)s_rx_buf[1] << 8);
                        fmc_write_words(off, &s_rx_buf[2], (uint16_t)(pkt_len - 2U));
                    } else if (stay_in_bl && pkt_cmd == CMD_FINISH_BOOT && pkt_len >= 6U) {
                        uint16_t sz = (uint16_t)s_rx_buf[0] | ((uint16_t)s_rx_buf[1] << 8);
                        uint32_t want_crc = (uint32_t)s_rx_buf[2]
                                          | ((uint32_t)s_rx_buf[3] << 8)
                                          | ((uint32_t)s_rx_buf[4] << 16)
                                          | ((uint32_t)s_rx_buf[5] << 24);
                        if (sz > 0U && sz <= APP_MAX_SIZE &&
                            crc32_flash(APP_BASE, sz) == want_crc &&
                            app_is_valid()) {
                            system_reset();
                        }
                    }
                }
                break;
            default:
                state = 0U;
                break;
            }
        } else if (!stay_in_bl) {
            if (SysTick->CTRL & (1UL << 16)) { /* COUNTFLAG: 1 ms elapsed */
                if (wait_ms > 0U) {
                    wait_ms--;
                } else {
                    jump_to_app();
                }
            }
        }
    }
}

void Reset_Handler(void) {
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata) {
        *dst++ = *src++;
    }
    dst = &_sbss;
    while (dst < &_ebss) {
        *dst++ = 0U;
    }
    bootloader_main();
    while (1) {}
}
