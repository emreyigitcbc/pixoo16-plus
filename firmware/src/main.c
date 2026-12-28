#include "gd32f130.h"
#include "matrix.h"
#include "uart_proto.h"

static volatile uint32_t g_ms = 0U;
static volatile uint8_t  g_frame_tick = 0U;

void SysTick_Handler(void) {
    g_ms += 10U;
    if ((g_ms % 20U) == 0U) {
        g_frame_tick = 1U; /* 50 Hz refresh flag */
    }
}

static void systick_init_10ms(void) {
    SysTick->LOAD = (72000000UL / 100UL) - 1UL;
    SysTick->VAL  = 0UL;
    SysTick->CTRL = 7UL; /* CLKSOURCE=HCLK, TICKINT=1, ENABLE=1 */
}

static void fwdgt_init_1s(void) {
    /* IRC40K / 64 = 625 Hz; reload = 625 -> ~1 s timeout */
    FWDGT->CTL = FWDGT_KEY_UNLOCK;
    while (FWDGT->STAT & 1UL) {}
    FWDGT->PSC = 4U; /* /64 */
    while (FWDGT->STAT & 2UL) {}
    FWDGT->RLD = 625U;
    FWDGT->CTL = FWDGT_KEY_RELOAD;
    FWDGT->CTL = FWDGT_KEY_ENABLE;
}

/* Simple integer HSV-like rainbow gradient for the boot demo */
static void demo_draw_rainbow(uint8_t phase) {
    for (uint8_t y = 0; y < MATRIX_HEIGHT; y++) {
        for (uint8_t x = 0; x < MATRIX_WIDTH; x++) {
            uint8_t h = (uint8_t)(phase + x * 10U + y * 6U);
            uint8_t region = (uint8_t)(h / 43U);
            uint8_t rem    = (uint8_t)((h - region * 43U) * 6U);
            uint8_t r = 0U, g = 0U, b = 0U;
            switch (region) {
            case 0: r = 255U; g = rem;  b = 0U;   break;
            case 1: r = (uint8_t)(255U - rem); g = 255U; b = 0U; break;
            case 2: r = 0U;   g = 255U; b = rem;  break;
            case 3: r = 0U;   g = (uint8_t)(255U - rem); b = 255U; break;
            case 4: r = rem;  g = 0U;   b = 255U; break;
            default:r = 255U; g = 0U;   b = (uint8_t)(255U - rem); break;
            }
            matrix_set_pixel(x, y, r, g, b);
        }
    }
}

int main(void) {
    systick_init_10ms();
    matrix_init();
    uart_proto_init();
    fwdgt_init_1s();

    uint8_t phase = 0U;

    while (1) {
        fwdgt_reload();
        uart_proto_poll(g_ms);

        if (g_frame_tick) {
            g_frame_tick = 0U;
            if (!uart_proto_has_host_frame()) {
                demo_draw_rainbow(phase);
                phase = (uint8_t)(phase + 2U);
                matrix_push_frame();
            }
        }
    }
}
