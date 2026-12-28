#ifndef GD32F130_H
#define GD32F130_H

#include <stdint.h>

#define __IO volatile

/* --------------------------------------------------------------------------
 * Cortex-M3 Core Peripherals
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTRL;
    __IO uint32_t LOAD;
    __IO uint32_t VAL;
    __IO uint32_t CALIB;
} SysTick_Type;

typedef struct {
    __IO uint32_t ISER[2];
    uint32_t RESERVED0[30];
    __IO uint32_t ICER[2];
    uint32_t RESERVED1[30];
    __IO uint32_t ISPR[2];
    uint32_t RESERVED2[30];
    __IO uint32_t ICPR[2];
    uint32_t RESERVED3[30];
    __IO uint32_t IABR[2];
    uint32_t RESERVED4[62];
    __IO uint8_t  IP[84];
} NVIC_Type;

typedef struct {
    __IO uint32_t CPUID;
    __IO uint32_t ICSR;
    __IO uint32_t VTOR;
    __IO uint32_t AIRCR;
    __IO uint32_t SCR;
    __IO uint32_t CCR;
} SCB_Type;

#define SysTick     ((SysTick_Type *)0xE000E010UL)
#define NVIC        ((NVIC_Type    *)0xE000E100UL)
#define SCB         ((SCB_Type     *)0xE000ED00UL)

/* IRQ Numbers (GD32F130) */
#define DMA_Channel1_2_IRQn            10
#define TIMER0_BRK_UP_TRG_COM_IRQn     13
#define TIMER1_IRQn                    15
#define USART0_IRQn                    27

static inline void nvic_enable_irq(uint8_t irqn, uint8_t prio) {
    NVIC->IP[irqn] = (uint8_t)(prio << 4);
    NVIC->ISER[irqn >> 5] = (1UL << (irqn & 31));
}

/* --------------------------------------------------------------------------
 * RCU (Reset and Clock Unit)
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL0;
    __IO uint32_t CFG0;
    __IO uint32_t INT;
    __IO uint32_t APB2RST;
    __IO uint32_t APB1RST;
    __IO uint32_t AHBEN;
    __IO uint32_t APB2EN;
    __IO uint32_t APB1EN;
    __IO uint32_t BDCTL;
    __IO uint32_t RSTSCK;
    __IO uint32_t AHBRST;
    __IO uint32_t CFG1;
    __IO uint32_t CFG2;
    __IO uint32_t CTL1;
} RCU_Type;

#define RCU ((RCU_Type *)0x40021000UL)

#define RCU_AHBEN_DMAEN    (1UL << 0)
#define RCU_AHBEN_PAEN     (1UL << 17)
#define RCU_AHBEN_PBEN     (1UL << 18)
#define RCU_AHBEN_PCEN     (1UL << 19)
#define RCU_AHBEN_PFEN     (1UL << 22)

#define RCU_APB2EN_TIMER0  (1UL << 11)
#define RCU_APB2EN_USART0  (1UL << 14)

#define RCU_APB1EN_TIMER1  (1UL << 0)

/* --------------------------------------------------------------------------
 * GPIO
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL;
    __IO uint32_t OMODE;
    __IO uint32_t OSPD;
    __IO uint32_t PUD;
    __IO uint32_t ISTAT;
    __IO uint32_t OCTL;
    __IO uint32_t BOP;
    __IO uint32_t LOCK;
    __IO uint32_t AFSEL0;
    __IO uint32_t AFSEL1;
    __IO uint32_t BC;
} GPIO_Type;

#define GPIOA ((GPIO_Type *)0x48000000UL)
#define GPIOB ((GPIO_Type *)0x48000400UL)
#define GPIOC ((GPIO_Type *)0x48000800UL)
#define GPIOF ((GPIO_Type *)0x48001400UL)

static inline void gpio_config_output(GPIO_Type *port, uint8_t pin) {
    uint32_t s = pin * 2U;
    port->CTL   = (port->CTL   & ~(3UL << s)) | (1UL << s); /* Output */
    port->OMODE &= ~(1UL << pin);                            /* Push-pull */
    port->OSPD  = (port->OSPD  & ~(3UL << s)) | (3UL << s); /* 50 MHz */
    port->PUD   &= ~(3UL << s);                              /* No pull */
}

static inline void gpio_config_af(GPIO_Type *port, uint8_t pin, uint8_t af, uint8_t pud) {
    uint32_t s = pin * 2U;
    port->CTL   = (port->CTL   & ~(3UL << s)) | (2UL << s); /* Alternate function */
    port->OMODE &= ~(1UL << pin);                            /* Push-pull */
    port->OSPD  = (port->OSPD  & ~(3UL << s)) | (3UL << s); /* 50 MHz */
    port->PUD   = (port->PUD   & ~(3UL << s)) | ((uint32_t)pud << s);
    if (pin < 8U) {
        uint32_t as = pin * 4U;
        port->AFSEL0 = (port->AFSEL0 & ~(0xFUL << as)) | ((uint32_t)af << as);
    } else {
        uint32_t as = (pin - 8U) * 4U;
        port->AFSEL1 = (port->AFSEL1 & ~(0xFUL << as)) | ((uint32_t)af << as);
    }
}

static inline void gpio_config_input(GPIO_Type *port, uint8_t pin, uint8_t pud) {
    uint32_t s = pin * 2U;
    port->CTL &= ~(3UL << s);                                /* Input */
    port->PUD  = (port->PUD & ~(3UL << s)) | ((uint32_t)pud << s);
}

/* --------------------------------------------------------------------------
 * TIMER
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL0;
    __IO uint32_t CTL1;
    __IO uint32_t SMCFG;
    __IO uint32_t DMAINTEN;
    __IO uint32_t INTF;
    __IO uint32_t SWEVG;
    __IO uint32_t CHCTL0;
    __IO uint32_t CHCTL1;
    __IO uint32_t CHCTL2;
    __IO uint32_t CNT;
    __IO uint32_t PSC;
    __IO uint32_t CAR;
    __IO uint32_t CREP;
    __IO uint32_t CH0CV;
    __IO uint32_t CH1CV;
    __IO uint32_t CH2CV;
    __IO uint32_t CH3CV;
    __IO uint32_t CCHP;
} TIMER_Type;

#define TIMER0 ((TIMER_Type *)0x40012C00UL)
#define TIMER1 ((TIMER_Type *)0x40000000UL)

/* --------------------------------------------------------------------------
 * USART
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL0;
    __IO uint32_t CTL1;
    __IO uint32_t CTL2;
    __IO uint32_t BAUD;
    __IO uint32_t GP;
    __IO uint32_t RT;
    __IO uint32_t CMD;
    __IO uint32_t STAT;
    __IO uint32_t INTC;
    __IO uint32_t RDATA;
    __IO uint32_t TDATA;
} USART_Type;

#define USART0 ((USART_Type *)0x40013800UL)

/* --------------------------------------------------------------------------
 * DMA (Channel 2 used for USART0_RX)
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL;
    __IO uint32_t CNT;
    __IO uint32_t PADDR;
    __IO uint32_t MADDR;
    uint32_t RESERVED;
} DMA_Channel_Type;

typedef struct {
    __IO uint32_t INTF;
    __IO uint32_t INTC;
    DMA_Channel_Type CH[7];
} DMA_Type;

#define DMA ((DMA_Type *)0x40020000UL)

/* --------------------------------------------------------------------------
 * FWDGT (Free Watchdog Timer)
 * -------------------------------------------------------------------------- */
typedef struct {
    __IO uint32_t CTL;
    __IO uint32_t PSC;
    __IO uint32_t RLD;
    __IO uint32_t STAT;
} FWDGT_Type;

#define FWDGT ((FWDGT_Type *)0x40003000UL)

#define FWDGT_KEY_ENABLE  0xCCCCUL
#define FWDGT_KEY_RELOAD  0xAAAAUL
#define FWDGT_KEY_UNLOCK  0x5555UL

static inline void fwdgt_reload(void) {
    FWDGT->CTL = FWDGT_KEY_RELOAD;
}

/* --------------------------------------------------------------------------
 * FMC (Flash Memory Controller)
 * -------------------------------------------------------------------------- */
#define FMC_WS (*((__IO uint32_t *)0x40022000UL))

#endif /* GD32F130_H */
