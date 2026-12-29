#include <stdint.h>

#define __IO volatile

/* System Control */
#define SYSCTL_RCGCSSI   (*((__IO uint32_t *)0x400FE61CUL))
#define SYSCTL_RCGCGPIO  (*((__IO uint32_t *)0x400FE608UL))
#define SYSCTL_RCGCUART  (*((__IO uint32_t *)0x400FE618UL))
#define SYSCTL_PRGPIO    (*((__IO uint32_t *)0x400FEA08UL))
#define SYSCTL_PRSSI     (*((__IO uint32_t *)0x400FEA1CUL))
#define SYSCTL_PRUART    (*((__IO uint32_t *)0x400FEA18UL))

/* GPIOA (APB) */
#define GPIOA_DATA       ((__IO uint32_t *)0x40004000UL)
#define GPIOA_DIR        (*((__IO uint32_t *)0x40004400UL))
#define GPIOA_AFSEL      (*((__IO uint32_t *)0x40004420UL))
#define GPIOA_PUR        (*((__IO uint32_t *)0x40004510UL))
#define GPIOA_DEN        (*((__IO uint32_t *)0x4000451CUL))
#define GPIOA_PCTL       (*((__IO uint32_t *)0x4000452CUL))

/* GPIOF (LEDs: PF1=R, PF2=B, PF3=G) */
#define GPIOF_DATA       ((__IO uint32_t *)0x40025000UL)
#define GPIOF_DIR        (*((__IO uint32_t *)0x40025400UL))
#define GPIOF_DEN        (*((__IO uint32_t *)0x4002551CUL))

/* SSI0 */
#define SSI0_CR0         (*((__IO uint32_t *)0x40008000UL))
#define SSI0_CR1         (*((__IO uint32_t *)0x40008004UL))
#define SSI0_DR          (*((__IO uint32_t *)0x40008008UL))
#define SSI0_SR          (*((__IO uint32_t *)0x4000800CUL))
#define SSI0_CPSR        (*((__IO uint32_t *)0x40008010UL))
#define SSI0_CC          (*((__IO uint32_t *)0x40008FC8UL))

/* UART0 */
#define UART0_DR         (*((__IO uint32_t *)0x4000C000UL))
#define UART0_FR         (*((__IO uint32_t *)0x4000C018UL))
#define UART0_IBRD       (*((__IO uint32_t *)0x4000C024UL))
#define UART0_FBRD       (*((__IO uint32_t *)0x4000C028UL))
#define UART0_LCRH       (*((__IO uint32_t *)0x4000C02CUL))
#define UART0_CTL        (*((__IO uint32_t *)0x4000C030UL))
#define UART0_CC         (*((__IO uint32_t *)0x4000CFC8UL))

#define CS_HIGH()  (GPIOA_DATA[0x08] = 0x08)
#define CS_LOW()   (GPIOA_DATA[0x08] = 0x00)

#define FLASH_SIZE_BYTES  0x00400000UL /* 4 MB (GD25Q32E) */

/* Protected regions: NEVER allow erasing/writing Boot A or PFILE (BT keys) */
static uint8_t is_protected_range(uint32_t addr, uint32_t len) {
    uint32_t end = addr + len;
    if (end > FLASH_SIZE_BYTES || end < addr) return 1U;
    /* Boot A: 0x000000..0x007FFF */
    if (addr < 0x008000UL && end > 0x000000UL) return 1U;
    /* PFILE (BT MAC + LinkKeys + config): 0x140000..0x15FFFF */
    if (addr < 0x160000UL && end > 0x140000UL) return 1U;
    return 0U;
}

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;

void Reset_Handler(void);
void Default_Handler(void) { while (1) {} }
int main(void);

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

void Reset_Handler(void) {
    uint32_t *src = &_sidata, *dst = &_sdata;
    while (dst < &_edata) *dst++ = *src++;
    dst = &_sbss;
    while (dst < &_ebss) *dst++ = 0U;
    (void)main();
    while (1) {}
}

static void uart_putc(uint8_t c) {
    while (UART0_FR & (1UL << 5)) {}
    UART0_DR = c;
}

static void uart_puts(const char *s) {
    while (*s) uart_putc((uint8_t)*s++);
}

static uint8_t uart_getc(void) {
    while (UART0_FR & (1UL << 4)) {}
    return (uint8_t)(UART0_DR & 0xFFU);
}

static uint32_t uart_get_u32(void) {
    uint32_t v = (uint32_t)uart_getc();
    v |= (uint32_t)uart_getc() << 8;
    v |= (uint32_t)uart_getc() << 16;
    v |= (uint32_t)uart_getc() << 24;
    return v;
}

static void uart_put_hex8(uint8_t v) {
    static const char H[] = "0123456789ABCDEF";
    uart_putc((uint8_t)H[v >> 4]);
    uart_putc((uint8_t)H[v & 0x0FU]);
}

static uint8_t spi_xfer(uint8_t tx) {
    while ((SSI0_SR & (1UL << 1)) == 0U) {}
    SSI0_DR = tx;
    while ((SSI0_SR & (1UL << 2)) == 0U) {}
    return (uint8_t)(SSI0_DR & 0xFFU);
}

static void spi_release_pd(void) {
    CS_LOW();
    (void)spi_xfer(0xABU);
    CS_HIGH();
    for (volatile uint32_t d = 0; d < 1000U; d++) {}
}

static void spi_read_jedec(uint8_t id[3]) {
    CS_LOW();
    (void)spi_xfer(0x9FU);
    id[0] = spi_xfer(0xFFU);
    id[1] = spi_xfer(0xFFU);
    id[2] = spi_xfer(0xFFU);
    CS_HIGH();
}

static void spi_write_enable(void) {
    CS_LOW();
    (void)spi_xfer(0x06U);
    CS_HIGH();
}

static void spi_wait_busy(void) {
    while (1) {
        CS_LOW();
        (void)spi_xfer(0x05U); /* RDSR1 */
        uint8_t sr = spi_xfer(0xFFU);
        CS_HIGH();
        if ((sr & 0x01U) == 0U) break;
    }
}

static void hw_init(void) {
    SYSCTL_RCGCGPIO |= (1UL << 0) | (1UL << 5);
    SYSCTL_RCGCSSI  |= (1UL << 0);
    SYSCTL_RCGCUART |= (1UL << 0);
    while ((SYSCTL_PRGPIO & ((1UL << 0) | (1UL << 5))) != ((1UL << 0) | (1UL << 5))) {}
    while ((SYSCTL_PRSSI  & (1UL << 0)) == 0U) {}
    while ((SYSCTL_PRUART & (1UL << 0)) == 0U) {}

    /* LEDs: PF1=R (error), PF2=B (idle), PF3=G (busy) */
    GPIOF_DIR |= 0x0E;
    GPIOF_DEN |= 0x0E;
    GPIOF_DATA[0x0E] = 0x04;

    /* UART0 on PA0/PA1 @ 460800 baud (16 MHz) */
    GPIOA_AFSEL |= 0x03;
    GPIOA_PCTL   = (GPIOA_PCTL & ~0x000000FFUL) | 0x00000011UL;
    GPIOA_DEN   |= 0x03;

    UART0_CTL  = 0;
    UART0_IBRD = 2;
    UART0_FBRD = 11;
    UART0_LCRH = 0x70;
    UART0_CC   = 0;
    UART0_CTL  = 0x301;

    /* SPI0 on PA2(CLK), PA4(MISO), PA5(MOSI); CS# on PA3 */
    GPIOA_AFSEL &= ~0x08UL;
    GPIOA_DIR   |=  0x08UL;
    GPIOA_DEN   |=  0x08UL;
    CS_HIGH();

    GPIOA_AFSEL |= 0x34UL;
    GPIOA_PCTL   = (GPIOA_PCTL & ~0x00FF0F00UL) | 0x00220200UL;
    GPIOA_DEN   |= 0x34UL;
    GPIOA_PUR   |= 0x10UL;

    SSI0_CR1  = 0;
    SSI0_CC   = 0;
    SSI0_CPSR = 4;      /* 4 MHz SPI clock */
    SSI0_CR0  = 0x0007; /* Mode 0, 8-bit */
    SSI0_CR1  = 0x02;
}

static uint8_t s_page_buf[256];

int main(void) {
    hw_init();
    spi_release_pd();
    uart_puts("READY\r\n");

    while (1) {
        uint8_t cmd = uart_getc();

        if (cmd == 'I') {
            uint8_t id[3];
            spi_read_jedec(id);
            uart_puts("JEDEC:");
            uart_put_hex8(id[0]);
            uart_put_hex8(id[1]);
            uart_put_hex8(id[2]);
            uart_puts("\r\n");
        } else if (cmd == 'D') {
            uint8_t id[3];
            spi_read_jedec(id);
            uart_puts("DUMP_START:");
            uart_put_hex8(id[0]);
            uart_put_hex8(id[1]);
            uart_put_hex8(id[2]);
            uart_puts(":00400000\n");

            GPIOF_DATA[0x0E] = 0x08;
            CS_LOW();
            (void)spi_xfer(0x03U);
            (void)spi_xfer(0x00U);
            (void)spi_xfer(0x00U);
            (void)spi_xfer(0x00U);
            for (uint32_t i = 0; i < FLASH_SIZE_BYTES; i++) {
                uart_putc(spi_xfer(0xFFU));
                if ((i & 0xFFFFUL) == 0UL) {
                    GPIOF_DATA[0x0E] = (i & 0x10000UL) ? 0x08 : 0x04;
                }
            }
            CS_HIGH();
            GPIOF_DATA[0x0E] = 0x04;
        } else if (cmd == 'R') {
            /* Read arbitrary range: 'R' + addr(u32) + len(u32) */
            uint32_t addr = uart_get_u32();
            uint32_t len  = uart_get_u32();
            if (addr + len > FLASH_SIZE_BYTES || addr + len < addr) {
                uart_puts("ERR:RANGE\n");
                continue;
            }
            GPIOF_DATA[0x0E] = 0x08;
            CS_LOW();
            (void)spi_xfer(0x03U);
            (void)spi_xfer((uint8_t)(addr >> 16));
            (void)spi_xfer((uint8_t)(addr >> 8));
            (void)spi_xfer((uint8_t)(addr));
            for (uint32_t i = 0; i < len; i++) {
                uart_putc(spi_xfer(0xFFU));
            }
            CS_HIGH();
            GPIOF_DATA[0x0E] = 0x04;
        } else if (cmd == 'E') {
            /* Safe 4 KB sector erase: 'E' + addr(u32) */
            uint32_t addr = uart_get_u32();
            if ((addr & 0xFFFUL) != 0UL) {
                GPIOF_DATA[0x0E] = 0x02;
                uart_puts("ERR:ALIGN\n");
                continue;
            }
            if (is_protected_range(addr, 0x1000UL)) {
                GPIOF_DATA[0x0E] = 0x02;
                uart_puts("ERR:PROTECTED\n");
                continue;
            }
            GPIOF_DATA[0x0E] = 0x08;
            spi_write_enable();
            CS_LOW();
            (void)spi_xfer(0x20U); /* 4 KB Sector Erase */
            (void)spi_xfer((uint8_t)(addr >> 16));
            (void)spi_xfer((uint8_t)(addr >> 8));
            (void)spi_xfer((uint8_t)(addr));
            CS_HIGH();
            spi_wait_busy();
            GPIOF_DATA[0x0E] = 0x04;
            uart_puts("OK\n");
        } else if (cmd == 'W') {
            /* Safe 256 B page program + inline verify: 'W' + addr(u32) + 256 bytes */
            uint32_t addr = uart_get_u32();
            for (uint16_t i = 0; i < 256U; i++) {
                s_page_buf[i] = uart_getc();
            }
            if ((addr & 0xFFUL) != 0UL) {
                GPIOF_DATA[0x0E] = 0x02;
                uart_puts("ERR:ALIGN\n");
                continue;
            }
            if (is_protected_range(addr, 256UL)) {
                GPIOF_DATA[0x0E] = 0x02;
                uart_puts("ERR:PROTECTED\n");
                continue;
            }
            GPIOF_DATA[0x0E] = 0x08;
            spi_write_enable();
            CS_LOW();
            (void)spi_xfer(0x02U); /* Page Program */
            (void)spi_xfer((uint8_t)(addr >> 16));
            (void)spi_xfer((uint8_t)(addr >> 8));
            (void)spi_xfer((uint8_t)(addr));
            for (uint16_t i = 0; i < 256U; i++) {
                (void)spi_xfer(s_page_buf[i]);
            }
            CS_HIGH();
            spi_wait_busy();

            /* Read-back verify on Tiva C itself */
            uint8_t ok = 1U;
            CS_LOW();
            (void)spi_xfer(0x03U);
            (void)spi_xfer((uint8_t)(addr >> 16));
            (void)spi_xfer((uint8_t)(addr >> 8));
            (void)spi_xfer((uint8_t)(addr));
            for (uint16_t i = 0; i < 256U; i++) {
                if (spi_xfer(0xFFU) != s_page_buf[i]) {
                    ok = 0U;
                }
            }
            CS_HIGH();

            if (ok) {
                GPIOF_DATA[0x0E] = 0x04;
                uart_puts("OK\n");
            } else {
                GPIOF_DATA[0x0E] = 0x02;
                uart_puts("ERR:VERIFY\n");
            }
        }
    }
}
