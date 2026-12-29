#include "gd32f130.h"

extern uint32_t _estack;
extern uint32_t _sidata, _sdata, _edata;
extern uint32_t _sbss, _ebss;

extern int main(void);

void Reset_Handler(void);
void Default_Handler(void);

void NMI_Handler(void)                    __attribute__((weak, alias("Default_Handler")));
void HardFault_Handler(void)              __attribute__((weak, alias("Default_Handler")));
void MemManage_Handler(void)              __attribute__((weak, alias("Default_Handler")));
void BusFault_Handler(void)               __attribute__((weak, alias("Default_Handler")));
void UsageFault_Handler(void)             __attribute__((weak, alias("Default_Handler")));
void SVC_Handler(void)                    __attribute__((weak, alias("Default_Handler")));
void DebugMon_Handler(void)               __attribute__((weak, alias("Default_Handler")));
void PendSV_Handler(void)                 __attribute__((weak, alias("Default_Handler")));
void SysTick_Handler(void)                __attribute__((weak, alias("Default_Handler")));
void DMA_Channel1_2_IRQHandler(void)      __attribute__((weak, alias("Default_Handler")));
void TIMER0_BRK_UP_TRG_COM_IRQHandler(void) __attribute__((weak, alias("Default_Handler")));

__attribute__((section(".isr_vector"), used))
void (*const g_vectors[])(void) = {
    (void (*)(void))(&_estack),      /*  0: Initial SP */
    Reset_Handler,                   /*  1: Reset */
    NMI_Handler,                     /*  2: NMI */
    HardFault_Handler,               /*  3: HardFault */
    MemManage_Handler,               /*  4: MemManage */
    BusFault_Handler,                /*  5: BusFault */
    UsageFault_Handler,              /*  6: UsageFault */
    0, 0, 0, 0,                      /*  7..10: Reserved */
    SVC_Handler,                     /* 11: SVCall */
    DebugMon_Handler,                /* 12: DebugMon */
    0,                               /* 13: Reserved */
    PendSV_Handler,                  /* 14: PendSV */
    SysTick_Handler,                 /* 15: SysTick */
    /* External IRQs (0..) */
    Default_Handler,                 /*  0: WWDGT */
    Default_Handler,                 /*  1: LVD */
    Default_Handler,                 /*  2: RTC */
    Default_Handler,                 /*  3: FMC */
    Default_Handler,                 /*  4: RCU */
    Default_Handler,                 /*  5: EXTI0_1 */
    Default_Handler,                 /*  6: EXTI2_3 */
    Default_Handler,                 /*  7: EXTI4_15 */
    Default_Handler,                 /*  8: TSI */
    Default_Handler,                 /*  9: DMA_Channel0 */
    DMA_Channel1_2_IRQHandler,       /* 10: DMA_Channel1_2 */
    Default_Handler,                 /* 11: DMA_Channel3_4 */
    Default_Handler,                 /* 12: ADC_CMP */
    TIMER0_BRK_UP_TRG_COM_IRQHandler,/* 13: TIMER0_BRK_UP_TRG_COM */
    Default_Handler,                 /* 14: TIMER0_Channel */
    Default_Handler,                 /* 15: TIMER1 */
};

/* Configure system clock to 72 MHz using internal IRC8M oscillator:
 * IRC8M (8 MHz) / 2 = 4 MHz -> PLL x18 = 72 MHz (matches stock firmware).
 */
static void system_clock_72m_irc8m(void) {
    /* Enable IRC8M and wait until stable */
    RCU->CTL0 |= (1UL << 0);
    while ((RCU->CTL0 & (1UL << 1)) == 0U) {}

    /* Set 2 Flash wait states for 72 MHz reliability */
    FMC_WS = (FMC_WS & ~0x7UL) | 0x2UL;

    /* Reset clock selection & prescalers (AHB = APB1 = APB2 = SYSCLK) */
    RCU->CFG0 &= ~0x00000003UL;          /* Select IRC8M as SYSCLK */
    RCU->CFG0 &= ~0x0000FFF0UL;          /* AHB/APB1/APB2 prescalers = /1 */
    RCU->CFG0 &= ~0x083F0000UL;          /* Clear PLLSRC, PLLMF[4:0] */

    /* PLLSRC = IRC8M/2 (0), PLLMF = 18 -> PLLMF[4]=1 (bit 27), PLLMF[3:0]=1 (bit 18) */
    RCU->CFG0 |= (1UL << 27) | (1UL << 18);

    /* Enable PLL and wait for lock */
    RCU->CTL0 |= (1UL << 24);
    while ((RCU->CTL0 & (1UL << 25)) == 0U) {}

    /* Switch SYSCLK to PLL and wait until active */
    RCU->CFG0 = (RCU->CFG0 & ~0x3UL) | 0x2UL;
    while (((RCU->CFG0 >> 2) & 0x3UL) != 0x2UL) {}

    /* Vector table relocated after 4 KB UART bootloader */
    SCB->VTOR = 0x08001000UL;
}

void Reset_Handler(void) {
    uint32_t *src = &_sidata;
    uint32_t *dst = &_sdata;
    while (dst < &_edata) {
        *dst++ = *src++;
    }

    dst = &_sbss;
    while (dst < &_ebss) {
        *dst++ = 0U;
    }

    system_clock_72m_irc8m();

    (void)main();

    while (1) {}
}

void Default_Handler(void) {
    while (1) {}
}
