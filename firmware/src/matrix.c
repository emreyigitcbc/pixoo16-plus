#include "matrix.h"
#include "gd32f130.h"

/* --------------------------------------------------------------------------
 * Hardware Pinout (verified from stock Pixoo 16x16 REV1-4 firmware dump)
 *   PA0 : SM5166PF Row Address C (bit 2)
 *   PA1 : SM5166PF Row Address A (bit 0)
 *   PA2 : SM5166PF Row Address B (bit 1)
 *   PA3 : SM16380SC SDI_G (Green)
 *   PA4 : SM16380SC SDI_R (Red)
 *   PA5 : SM16380SC GCLK (AF2: TIMER1_CH0, 6 MHz PWM)
 *   PA6 : SM16380SC SDI_B (Blue)
 *   PA7 : SM16380SC DCLK (shared data clock)
 *   PB1 : SM16380SC LE   (shared latch enable)
 *   PF0 : SM5166PF #2 EN (active HIGH, rows 8..15)
 *   PF1 : SM5166PF #1 EN (active LOW,  rows 0..7)
 * -------------------------------------------------------------------------- */
#define PIN_ROW_C   (1UL << 0)  /* PA0 */
#define PIN_ROW_A   (1UL << 1)  /* PA1 */
#define PIN_ROW_B   (1UL << 2)  /* PA2 */
#define PIN_SDI_G   (1UL << 3)  /* PA3 */
#define PIN_SDI_R   (1UL << 4)  /* PA4 */
#define PIN_GCLK    (1UL << 5)  /* PA5 */
#define PIN_SDI_B   (1UL << 6)  /* PA6 */
#define PIN_DCLK    (1UL << 7)  /* PA7 */
#define PIN_LE      (1UL << 1)  /* PB1 */
#define PIN_EN_HI   (1UL << 0)  /* PF0 (rows 8..15, active HIGH) */
#define PIN_EN_LO   (1UL << 1)  /* PF1 (rows 0..7,  active LOW)  */

#define GCLK_CAR_NORMAL  0x82U  /* 131 GCLK pulses per row */
#define GCLK_CAR_VSYNC   0x85U  /* 134 GCLK pulses on VSYNC row */

uint8_t g_framebuffer[MATRIX_PIXELS][3];

static volatile uint8_t  s_display_on   = 1U;
static volatile uint8_t  s_brightness   = 60U; /* 0..100% */
static volatile uint8_t  s_rotation     = 0U;  /* 0..3 (0/90/180/270 deg) */
static volatile uint16_t s_gain_reg5    = 0x7FFEU;
static volatile uint8_t  s_row          = 0U;
static volatile uint8_t  s_vsync_ready  = 0U;
static volatile uint8_t  s_reg_dirty    = 0U;

static inline void nop_delay(void) {
    __asm volatile("nop\nnop");
}

/* Simple gamma 2.0 curve scaled to SM16380SC 16-bit PWM range (0..65025).
 * Avoids storing 4.5 KB of lookup tables in the 16 KB Flash! */
static inline uint16_t rgb_to_pwm16(uint8_t val) {
    uint32_t g = (uint32_t)val * (uint32_t)val; /* 0..65025 */
    return (uint16_t)((g * (uint32_t)s_brightness) / 100U);
}

static void sm16380_send_le_clocks(uint8_t count) {
    GPIOA->BC  = PIN_DCLK;
    GPIOB->BOP = PIN_LE;
    for (uint8_t i = 0; i < count; i++) {
        GPIOA->BOP = PIN_DCLK;
        nop_delay();
        GPIOA->BC  = PIN_DCLK;
    }
    GPIOB->BC  = PIN_LE;
}

static void sm16380_write_config_reg(uint16_t value, uint8_t le_clocks) {
    uint8_t le_start = (uint8_t)(16U - le_clocks);
    for (uint8_t i = 0; i < 16U; i++) {
        if (i >= le_start) {
            GPIOB->BOP = PIN_LE;
        }
        if (value & 0x8000U) {
            GPIOA->BOP = PIN_SDI_R | PIN_SDI_G | PIN_SDI_B;
        } else {
            GPIOA->BC  = PIN_SDI_R | PIN_SDI_G | PIN_SDI_B;
        }
        value <<= 1;
        GPIOA->BOP = PIN_DCLK;
        nop_delay();
        GPIOA->BC  = PIN_DCLK;
    }
    GPIOA->BC = PIN_SDI_R | PIN_SDI_G | PIN_SDI_B;
    GPIOB->BC = PIN_LE;
}

static void sm16380_init_regs(void) {
    GPIOB->BC = PIN_LE;
    GPIOA->BC = PIN_GCLK | PIN_SDI_R | PIN_SDI_G | PIN_SDI_B | PIN_DCLK;

    /* Verified stock initialization sequence from 0x08001DE8 */
    sm16380_send_le_clocks(10U);                      /* Reset */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x67BFU,  4U); /* REG1 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x0000U,  8U); /* REG2 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x1002U, 16U); /* REG3 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x0000U, 12U); /* REG4 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(s_gain_reg5, 6U); /* REG5 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x0000U, 15U); /* REG6 */
    sm16380_send_le_clocks(14U); sm16380_write_config_reg(0x0000U, 11U); /* REG7 */
}

static void sm16380_write_pixel_rgb(uint8_t r, uint8_t g, uint8_t b) {
    uint16_t pr = rgb_to_pwm16(r);
    uint16_t pg = rgb_to_pwm16(g);
    uint16_t pb = rgb_to_pwm16(b);

    GPIOA->BC = PIN_DCLK;
    for (uint8_t bit = 0; bit < 15U; bit++) {
        if (pr & 0x8000U) GPIOA->BOP = PIN_SDI_R; else GPIOA->BC = PIN_SDI_R;
        if (pg & 0x8000U) GPIOA->BOP = PIN_SDI_G; else GPIOA->BC = PIN_SDI_G;
        if (pb & 0x8000U) GPIOA->BOP = PIN_SDI_B; else GPIOA->BC = PIN_SDI_B;

        GPIOA->BOP = PIN_DCLK;
        pr <<= 1;
        pg <<= 1;
        pb <<= 1;
        GPIOA->BC = PIN_DCLK;
    }

    /* Final 16th bit with LE=1 (DATA_LATCH): guard against TIMER0 ISR */
    uint32_t primask;
    __asm volatile("mrs %0, primask\ncpsid i" : "=r"(primask) :: "memory");
    GPIOB->BOP = PIN_LE;
    if (pr & 0x8000U) GPIOA->BOP = PIN_SDI_R; else GPIOA->BC = PIN_SDI_R;
    if (pg & 0x8000U) GPIOA->BOP = PIN_SDI_G; else GPIOA->BC = PIN_SDI_G;
    if (pb & 0x8000U) GPIOA->BOP = PIN_SDI_B; else GPIOA->BC = PIN_SDI_B;
    GPIOA->BOP = PIN_DCLK;
    nop_delay();
    GPIOA->BC = PIN_DCLK;
    GPIOB->BC = PIN_LE;
    __asm volatile("msr primask, %0" :: "r"(primask) : "memory");
}

static uint8_t rotate_index(uint8_t idx) {
    uint8_t x = idx & 0x0FU;
    uint8_t y = idx >> 4;
    switch (s_rotation & 3U) {
    case 1U:  return (uint8_t)((15U - x) * 16U + y);          /* 90 deg  */
    case 2U:  return (uint8_t)(255U - idx);                   /* 180 deg */
    case 3U:  return (uint8_t)(x * 16U + (15U - y));          /* 270 deg */
    default:  return idx;                                     /* 0 deg   */
    }
}

void matrix_push_frame(void) {
    s_vsync_ready = 0U;
    for (uint16_t i = 0; i < MATRIX_PIXELS; i++) {
        uint8_t idx = rotate_index((uint8_t)i);
        sm16380_write_pixel_rgb(
            g_framebuffer[idx][0],
            g_framebuffer[idx][1],
            g_framebuffer[idx][2]
        );
    }
    s_vsync_ready = 1U;
}

static void rows_blank(void) {
    GPIOF->BOP = PIN_EN_LO; /* PF1 = 1 (disable rows 0..7)  */
    GPIOF->BC  = PIN_EN_HI; /* PF0 = 0 (disable rows 8..15) */
}

static void row_select(uint8_t row) {
    uint8_t addr = row & 0x07U;
    uint32_t set = 0U;
    uint32_t clr = 0U;

    if (addr & 1U) set |= PIN_ROW_A; else clr |= PIN_ROW_A;
    if (addr & 2U) set |= PIN_ROW_B; else clr |= PIN_ROW_B;
    if (addr & 4U) set |= PIN_ROW_C; else clr |= PIN_ROW_C;

    if (set) GPIOA->BOP = set;
    if (clr) GPIOA->BC  = clr;

    if (row < 8U) {
        GPIOF->BC  = PIN_EN_LO; /* PF1 = 0 -> enable SM5166PF #1 */
    } else {
        GPIOF->BOP = PIN_EN_HI; /* PF0 = 1 -> enable SM5166PF #2 */
    }
}

/* Called on every TIMER0 Update Event (after 131/134 GCLK pulses) */
static uint8_t matrix_scan_next_row(void) {
    rows_blank();

    if (!s_display_on || s_brightness == 0U) {
        return 0U;
    }

    s_row = (uint8_t)((s_row + 1U) & 0x0FU);
    uint8_t ret = 1U;

    if (s_row == 0U && s_vsync_ready) {
        /* Emit 3 DCLK pulses with LE=1 to latch the new frame (VSYNC) */
        GPIOA->BC  = PIN_DCLK;
        GPIOB->BOP = PIN_LE;
        for (uint8_t i = 0; i < 3U; i++) {
            GPIOA->BOP = PIN_DCLK;
            nop_delay();
            GPIOA->BC  = PIN_DCLK;
        }
        GPIOB->BC = PIN_LE;
        s_vsync_ready = 0U;
        ret = 2U;
    } else if (s_row == 1U) {
        ret = 3U;
    }

    row_select(s_row);
    return ret;
}

void TIMER0_BRK_UP_TRG_COM_IRQHandler(void) {
    if ((TIMER0->INTF & 1UL) && (TIMER0->DMAINTEN & 1UL)) {
        /* Match stock 0x0800034E settle delay before pausing GCLK */
        __asm volatile("nop\nnop\nnop\nnop\nnop");
        TIMER0->INTF &= ~1UL;
        TIMER1->CTL0 &= ~1UL; /* Pause GCLK */

        uint8_t res = matrix_scan_next_row();
        if (res != 0U) {
            if (res == 2U) {
                TIMER0->CAR = GCLK_CAR_VSYNC;
            } else if (res == 3U) {
                TIMER0->CAR = GCLK_CAR_NORMAL;
            }
            TIMER1->CTL0 |= 1UL; /* Resume GCLK */
        }
    }
}

static void timers_init(void) {
    RCU->APB1EN |= RCU_APB1EN_TIMER1;
    RCU->APB2EN |= RCU_APB2EN_TIMER0;

    /* PA5 = AF2 (TIMER1_CH0) for 6 MHz GCLK PWM output */
    gpio_config_af(GPIOA, 5U, 2U, 0U);

    /* TIMER1 (Master): 72 MHz / (5+1) / (1+1) = 6 MHz square wave */
    TIMER1->CTL0     = 0U;
    TIMER1->PSC      = 5U;
    TIMER1->CAR      = 1U;
    TIMER1->CH0CV    = 1U;
    TIMER1->CHCTL0   = (6UL << 4);        /* PWM0 mode on CH0 */
    TIMER1->CHCTL2   = (1UL << 0);        /* CH0EN */
    TIMER1->CTL0    |= (1UL << 7);        /* ARPE */
    TIMER1->CTL1     = (2UL << 4);        /* MMS = Update event TRGO */
    TIMER1->SMCFG    = (1UL << 7);        /* Master/Slave mode enable */
    TIMER1->SWEVG    = 1UL;

    /* TIMER0 (Slave): External Clock Mode 1 driven by TIMER1_TRGO (ITR1) */
    TIMER0->CTL0     = 0U;
    TIMER0->PSC      = 0U;
    TIMER0->CAR      = GCLK_CAR_NORMAL;
    TIMER0->SMCFG    = (1UL << 4) | 7UL;  /* TRGS = ITR1, SMC = Ext Clk 1 */
    TIMER0->DMAINTEN = 1UL;               /* UPIE (update interrupt enable) */
    TIMER0->SWEVG    = 1UL;

    nvic_enable_irq(TIMER0_BRK_UP_TRG_COM_IRQn, 0U);

    rows_blank();
    s_row = 0U;
    row_select(0U);

    TIMER1->CTL0 |= 1UL;
    TIMER0->CTL0 |= 1UL;
}

void matrix_init(void) {
    RCU->AHBEN |= RCU_AHBEN_PAEN | RCU_AHBEN_PBEN | RCU_AHBEN_PFEN;

    /* Configure output pins matching stock table @ 0x08002974 */
    gpio_config_output(GPIOA, 0U); /* ROW C */
    gpio_config_output(GPIOA, 1U); /* ROW A */
    gpio_config_output(GPIOA, 2U); /* ROW B */
    gpio_config_output(GPIOA, 3U); /* SDI_G */
    gpio_config_output(GPIOA, 4U); /* SDI_R */
    gpio_config_output(GPIOA, 5U); /* GCLK (reconfigured to AF2 in timers_init) */
    gpio_config_output(GPIOA, 6U); /* SDI_B */
    gpio_config_output(GPIOA, 7U); /* DCLK  */
    gpio_config_output(GPIOB, 1U); /* LE    */
    gpio_config_output(GPIOF, 0U); /* EN_HI */
    gpio_config_output(GPIOF, 1U); /* EN_LO */

    rows_blank();
    matrix_clear();
    sm16380_init_regs();
    matrix_push_frame();
    timers_init();
}

void matrix_set_power(uint8_t on) {
    uint8_t was_off = !s_display_on;
    s_display_on = on ? 1U : 0U;
    if (!s_display_on) {
        rows_blank();
    } else if (was_off && s_brightness > 0U) {
        TIMER1->CTL0 |= 1UL;
    }
}

void matrix_set_brightness(uint8_t percent) {
    if (percent > 100U) percent = 100U;
    uint8_t was_zero = (s_brightness == 0U);
    s_brightness = percent;
    if (was_zero && percent > 0U && s_display_on) {
        TIMER1->CTL0 |= 1UL;
    }
}

void matrix_set_rotation(uint8_t rot) {
    s_rotation = rot & 3U;
}

void matrix_set_gain(uint16_t gain) {
    s_gain_reg5 = gain;
    s_reg_dirty = 1U;
    /* Safe to update immediately while GCLK is briefly paused */
    uint32_t ctl1 = TIMER1->CTL0;
    TIMER1->CTL0 = ctl1 & ~1UL;
    sm16380_send_le_clocks(14U);
    sm16380_write_config_reg(s_gain_reg5, 6U);
    TIMER1->CTL0 = ctl1;
    s_reg_dirty = 0U;
}

void matrix_clear(void) {
    matrix_fill_rgb(0U, 0U, 0U);
}

void matrix_fill_rgb(uint8_t r, uint8_t g, uint8_t b) {
    for (uint16_t i = 0; i < MATRIX_PIXELS; i++) {
        g_framebuffer[i][0] = r;
        g_framebuffer[i][1] = g;
        g_framebuffer[i][2] = b;
    }
}

void matrix_set_pixel(uint8_t x, uint8_t y, uint8_t r, uint8_t g, uint8_t b) {
    if (x >= MATRIX_WIDTH || y >= MATRIX_HEIGHT) return;
    uint16_t idx = (uint16_t)y * MATRIX_WIDTH + x;
    g_framebuffer[idx][0] = r;
    g_framebuffer[idx][1] = g;
    g_framebuffer[idx][2] = b;
}
