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

/* CS# on PA3 (bit 3 -> data mask offset 0x08 << 2 = 0x20) */
#define CS_HIGH()  (GPIOA_DATA[0x08] = 0x08)
#define CS_LOW()   (GPIOA_DATA[0x08] = 0x00)

#define FLASH_SIZE_BYTES  0x00400000UL /* 4 MB (GD25Q32E) */

extern uint32_t _estack, _sidata, _sdata, _edata, _sbss, _ebss;

void Reset_Handler(void);
void Default_Handler(void) { while (1) {} }
int main(void);

__attribute__((section(".isr_vector"), used))
void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),
    Reset_Handler,
    Default_Handler, /* NMI */
    Default_Handler, /* HardFault */
    Default_Handler, /* MemManage */
    Default_Handler, /* BusFault */
    Default_Handler, /* UsageFault */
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
    while (UART0_FR & (1UL << 5)) {} /* TXFF */
    UART0_DR = c;
}

static void uart_puts(const char *s) {
    while (*s) uart_putc((uint8_t)*s++);
}

static uint8_t uart_getc(void) {
    while (UART0_FR & (1UL << 4)) {} /* RXFE */
    return (uint8_t)(UART0_DR & 0xFFU);
}

static void uart_put_hex8(uint8_t v) {
    static const char H[] = "0123456789ABCDEF";
    uart_putc((uint8_t)H[v >> 4]);
    uart_putc((uint8_t)H[v & 0x0FU]);
}

static uint8_t spi_xfer(uint8_t tx) {
    while ((SSI0_SR & (1UL << 1)) == 0U) {} /* TNF: TX FIFO not full */
    SSI0_DR = tx;
    while ((SSI0_SR & (1UL << 2)) == 0U) {} /* RNE: RX FIFO not empty */
    return (uint8_t)(SSI0_DR & 0xFFU);
}

static void read_jedec(uint8_t id[3]) {
    CS_LOW();
    (void)spi_xfer(0x9FU);
    id[0] = spi_xfer(0xFFU);
    id[1] = spi_xfer(0xFFU);
    id[2] = spi_xfer(0xFFU);
    CS_HIGH();
}

static void hw_init(void) {
    /* Enable GPIOA, GPIOF, SSI0, UART0 clocks (default 16 MHz system clock) */
    SYSCTL_RCGCGPIO |= (1UL << 0) | (1UL << 5);
    SYSCTL_RCGCSSI  |= (1UL << 0);
    SYSCTL_RCGCUART |= (1UL << 0);
    while ((SYSCTL_PRGPIO & ((1UL << 0) | (1UL << 5))) != ((1UL << 0) | (1UL << 5))) {}
    while ((SYSCTL_PRSSI  & (1UL << 0)) == 0U) {}
    while ((SYSCTL_PRUART & (1UL << 0)) == 0U) {}

    /* LEDs PF1(R), PF2(B), PF3(G) */
    GPIOF_DIR |= 0x0E;
    GPIOF_DEN |= 0x0E;
    GPIOF_DATA[0x0E] = 0x04; /* Blue = ready */

    /* UART0 on PA0 (RX), PA1 (TX) @ 460800 baud (16 MHz / (16 * 460800) = 2.1701) */
    GPIOA_AFSEL |= 0x03;
    GPIOA_PCTL   = (GPIOA_PCTL & ~0x000000FFUL) | 0x00000011UL;
    GPIOA_DEN   |= 0x03;

    UART0_CTL  = 0;
    UART0_IBRD = 2;
    UART0_FBRD = 11;
    UART0_LCRH = 0x70; /* 8N1, FIFO enabled */
    UART0_CC   = 0;
    UART0_CTL  = 0x301; /* UARTEN | TXE | RXE */

    /* SPI0 on PA2 (CLK), PA4 (MISO), PA5 (MOSI); CS# on PA3 (GPIO output) */
    GPIOA_AFSEL &= ~0x08UL;
    GPIOA_DIR   |=  0x08UL;
    GPIOA_DEN   |=  0x08UL;
    CS_HIGH();

    GPIOA_AFSEL |= 0x34UL;
    GPIOA_PCTL   = (GPIOA_PCTL & ~0x00FF0F00UL) | 0x00220200UL;
    GPIOA_DEN   |= 0x34UL;
    GPIOA_PUR   |= 0x10UL; /* Weak pull-up on MISO (PA4) */

    SSI0_CR1  = 0;       /* Disable, master mode */
    SSI0_CC   = 0;       /* System clock (16 MHz) */
    SSI0_CPSR = 4;       /* 16 MHz / 4 = 4 MHz SPI clock */
    SSI0_CR0  = 0x0007;  /* Mode 0, 8-bit, Freescale SPI */
    SSI0_CR1  = 0x02;    /* Enable SSI0 */
}

int main(void) {
    hw_init();
    uart_puts("READY\r\n");

    while (1) {
        uint8_t cmd = uart_getc();
        if (cmd == 'I') {
            uint8_t id[3];
            read_jedec(id);
            uart_puts("JEDEC:");
            uart_put_hex8(id[0]);
            uart_put_hex8(id[1]);
            uart_put_hex8(id[2]);
            uart_puts("\r\n");
        } else if (cmd == 'D') {
            uint8_t id[3];
            read_jedec(id);
            uart_puts("DUMP_START:");
            uart_put_hex8(id[0]);
            uart_put_hex8(id[1]);
            uart_put_hex8(id[2]);
            uart_puts(":00400000\n");

            GPIOF_DATA[0x0E] = 0x08; /* Green = reading */

            /* Release Power-Down just in case (0xAB) */
            CS_LOW();
            (void)spi_xfer(0xABU);
            CS_HIGH();
            for (volatile uint32_t d = 0; d < 1000U; d++) {}

            /* Continuous 0x03 READ from 0x000000 for 4 MB */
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
            GPIOF_DATA[0x0E] = 0x04; /* Back to Blue = done */
        }
    }
}
