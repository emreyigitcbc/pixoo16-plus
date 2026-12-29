#include "uart_proto.h"
#include "gd32f130.h"
#include "matrix.h"

/* --------------------------------------------------------------------------
 * USART0 RX @ 230400 baud, 8N1 on PA10 (AF1, pull-up)
 * Compatible with AK1052EN048 Bluetooth SoC packet framing:
 *   [0xAA] [LEN_LO] [LEN_HI] [CMD] [PAYLOAD (LEN bytes)] [0xBB]
 *
 * Commands:
 *   CMD 0x00 : Stock Divoom palette-compressed frame (max 1036 B)
 *              [0xAA][r1][r2][dur_lo][dur_hi][reset_pal][num_colors]
 *              [RGB x num_colors][bit-packed 256 pixel indices]
 *   CMD 0x01 : Set brightness (payload[0] = 0..100)
 *   CMD 0x02 : Set power (payload[0] = 0 off, 1 on)
 *   CMD 0x04 : Set rotation (payload[0] = 0..3)
 *   CMD 0x05 : Sleep / clear framebuffer
 *   CMD 0x10 : Custom raw RGB888 frame (768 bytes = 16x16x3)
 *   CMD 0x11 : Custom SM16380SC REG5 gain (payload[0..1] = LE uint16)
 *   CMD 0x12 : Custom compact palette frame (MQTT/BT friendly)
 *              [num_colors (0=256)][RGB x num_colors][bit-packed 256 indices]
 * -------------------------------------------------------------------------- */
#define DMA_BUF_SIZE   64U
#define RING_BUF_SIZE  256U
#define MAX_PAYLOAD    1036U
#define PROTO_TIMEOUT  2000U /* ms */

static uint8_t s_dma_buf[DMA_BUF_SIZE];
static uint8_t s_ring_buf[RING_BUF_SIZE];
static volatile uint16_t s_ring_head = 0U;
static volatile uint16_t s_ring_tail = 0U;

static uint8_t  s_state = 0U;
static uint16_t s_pkt_len = 0U;
static uint16_t s_pkt_pos = 0U;
static uint8_t  s_pkt_cmd = 0U;
static uint32_t s_last_rx_ms = 0U;
static uint8_t  s_payload[MAX_PAYLOAD];
static uint8_t  s_host_active = 0U;

/* Shared palette buffer for stock (CMD 0x00) and custom (CMD 0x12) decoders */
static uint8_t  s_palette[MATRIX_PIXELS][3];
static uint16_t s_palette_count = 0U;

static void ring_push_block(const uint8_t *src, uint16_t len) {
    for (uint16_t i = 0; i < len; i++) {
        uint16_t next = (uint16_t)((s_ring_head + 1U) & (RING_BUF_SIZE - 1U));
        if (next == s_ring_tail) {
            break;
        }
        s_ring_buf[s_ring_head] = src[i];
        s_ring_head = next;
    }
}

void DMA_Channel1_2_IRQHandler(void) {
    uint32_t intf = DMA->INTF;
    /* DMA Channel 2: GIF2 = bit 8, FTF2 = bit 9, HTF2 = bit 10 (matches stock @ 0x08000214) */
    if (intf & (1UL << 10)) { /* HTF2: first half of DMA buffer ready */
        DMA->INTC = (1UL << 10);
        ring_push_block(&s_dma_buf[0], DMA_BUF_SIZE / 2U);
    }
    if (intf & (1UL << 9)) {  /* FTF2: second half of DMA buffer ready */
        DMA->INTC = (1UL << 9);
        ring_push_block(&s_dma_buf[DMA_BUF_SIZE / 2U], DMA_BUF_SIZE / 2U);
    }
}

void uart_proto_init(void) {
    RCU->AHBEN  |= RCU_AHBEN_PAEN | RCU_AHBEN_DMAEN;
    RCU->APB2EN |= RCU_APB2EN_USART0;

    /* PA10 = AF1 (USART0_RX) with pull-up */
    gpio_config_af(GPIOA, 10U, 1U, 1U);

    /* USART0: 230400 baud @ 72 MHz APB2, 8N1, RX only */
    USART0->CTL0 = 0U;
    USART0->CTL1 = 0U;
    USART0->CTL2 = 0U;
    USART0->BAUD = 72000000UL / 230400UL;
    USART0->CTL2 |= (1UL << 6);           /* DENR: DMA enable receiver */
    USART0->CTL0 |= (1UL << 2) | (1UL << 0); /* REN | UEN */

    /* DMA Channel 2 (index 2): USART0_RDATA -> s_dma_buf (circular, 8-bit) */
    DMA->CH[2].CTL   = 0U;
    DMA->CH[2].PADDR = (uint32_t)&USART0->RDATA;
    DMA->CH[2].MADDR = (uint32_t)s_dma_buf;
    DMA->CH[2].CNT   = DMA_BUF_SIZE;
    DMA->CH[2].CTL   = (1UL << 7)   /* MNAGA: memory increment */
                     | (1UL << 5)   /* CMEN: circular mode */
                     | (1UL << 2)   /* HTFIE: half-transfer IRQ */
                     | (1UL << 1)   /* FTFIE: full-transfer IRQ */
                     | (1UL << 0);  /* CHEN: enable channel */

    nvic_enable_irq(DMA_Channel1_2_IRQn, 1U);
}

/* Matches stock calc_bits_per_pixel @ 0x080007B8 */
static uint8_t calc_bits_per_pixel(uint16_t num_colors) {
    if (num_colors <= 1U) {
        return (num_colors == 0U) ? 8U : 1U;
    }
    uint16_t max_idx = (uint16_t)(num_colors - 1U);
    uint8_t bits = 0U;
    while (max_idx != 0U) {
        bits++;
        max_idx >>= 1;
    }
    return bits;
}

/* Shared bit-packed palette decoder wrapper used by both CMD 0x00 and CMD 0x12.
 *   append      : 0 = replace palette, 1 = append to existing palette
 *   num_colors  : raw count byte (0 means 256 when append == 0)
 *   pal_rgb     : pointer to num_colors * 3 RGB bytes
 *   bits_ptr    : pointer to bit-packed 256 pixel indices (LSB-first)
 *   bits_len    : available bytes at bits_ptr
 */
static uint8_t palette_decode_wrapper(
    uint8_t append,
    uint8_t num_colors_raw,
    const uint8_t *pal_rgb,
    uint16_t pal_avail,
    const uint8_t *bits_ptr,
    uint16_t bits_len
) {
    uint16_t n = (num_colors_raw == 0U && !append) ? 256U : (uint16_t)num_colors_raw;
    if ((uint16_t)(n * 3U) > pal_avail) {
        return 0U;
    }

    if (!append) {
        s_palette_count = 0U;
    }
    if ((uint16_t)(s_palette_count + n) > MATRIX_PIXELS) {
        return 0U;
    }

    for (uint16_t i = 0U; i < n; i++) {
        uint16_t dst = (uint16_t)(s_palette_count + i);
        s_palette[dst][0] = pal_rgb[i * 3U + 0U];
        s_palette[dst][1] = pal_rgb[i * 3U + 1U];
        s_palette[dst][2] = pal_rgb[i * 3U + 2U];
    }
    s_palette_count = (uint16_t)(s_palette_count + n);

    uint8_t bpp = calc_bits_per_pixel(s_palette_count);
    uint16_t need_bytes = (uint16_t)((MATRIX_PIXELS * bpp + 7U) >> 3);
    if (bits_len < need_bytes) {
        return 0U;
    }

    for (uint16_t px = 0U; px < MATRIX_PIXELS; px++) {
        uint32_t bit_pos = (uint32_t)px * (uint32_t)bpp;
        uint16_t byte_idx = (uint16_t)(bit_pos >> 3);
        uint8_t  bit_off  = (uint8_t)(bit_pos & 7U);

        uint16_t raw = (uint16_t)bits_ptr[byte_idx];
        if ((byte_idx + 1U) < bits_len) {
            raw |= (uint16_t)bits_ptr[byte_idx + 1U] << 8;
        }
        uint8_t pal_idx = (uint8_t)((raw >> bit_off) & ((1U << bpp) - 1U));
        if (pal_idx >= s_palette_count) {
            pal_idx = 0U;
        }
        g_framebuffer[px][0] = s_palette[pal_idx][0];
        g_framebuffer[px][1] = s_palette[pal_idx][1];
        g_framebuffer[px][2] = s_palette[pal_idx][2];
    }

    matrix_push_frame();
    s_host_active = 1U;
    return 1U;
}

/* Stock Divoom CMD 0x00 frame format (matches divoom_decode_frame @ 0x0800060C) */
static uint8_t decode_divoom_frame(const uint8_t *data, uint16_t len) {
    if (len < 7U || data[0] != 0xAAU) {
        return 0U;
    }
    uint8_t append = (data[5] != 0U) ? 1U : 0U;
    uint8_t n_raw  = data[6];
    uint16_t n     = (n_raw == 0U && !append) ? 256U : (uint16_t)n_raw;
    uint16_t pal_bytes = (uint16_t)(n * 3U);
    uint16_t hdr_and_pal = (uint16_t)(7U + pal_bytes);
    if (len < hdr_and_pal) {
        return 0U;
    }
    return palette_decode_wrapper(
        append,
        n_raw,
        &data[7],
        (uint16_t)(len - 7U),
        &data[hdr_and_pal],
        (uint16_t)(len - hdr_and_pal)
    );
}

/* Custom compact palette wrapper (CMD 0x12): no legacy 7-byte header */
static uint8_t decode_custom_palette_frame(const uint8_t *data, uint16_t len) {
    if (len < 1U) {
        return 0U;
    }
    uint8_t n_raw = data[0];
    uint16_t n    = (n_raw == 0U) ? 256U : (uint16_t)n_raw;
    uint16_t pal_bytes = (uint16_t)(n * 3U);
    uint16_t hdr_and_pal = (uint16_t)(1U + pal_bytes);
    if (len < hdr_and_pal) {
        return 0U;
    }
    return palette_decode_wrapper(
        0U,
        n_raw,
        &data[1],
        (uint16_t)(len - 1U),
        &data[hdr_and_pal],
        (uint16_t)(len - hdr_and_pal)
    );
}

static void handle_command(uint8_t cmd, const uint8_t *data, uint16_t len) {
    switch (cmd) {
    case 0x00U: /* Stock Divoom palette-compressed frame */
        (void)decode_divoom_frame(data, len);
        break;
    case 0x01U: /* Brightness (0..100) */
        if (len >= 1U) matrix_set_brightness(data[0]);
        break;
    case 0x02U: /* Display power (0/1) */
        if (len >= 1U) matrix_set_power(data[0]);
        break;
    case 0x04U: /* Rotation (0..3) */
        if (len >= 1U) matrix_set_rotation(data[0]);
        break;
    case 0x05U: /* Sleep / blank */
        matrix_clear();
        matrix_push_frame();
        break;
    case 0x10U: /* Custom raw RGB888 frame (16x16x3 = 768 bytes) */
        if (len >= MATRIX_PIXELS * 3U) {
            for (uint16_t i = 0; i < MATRIX_PIXELS; i++) {
                g_framebuffer[i][0] = data[i * 3U + 0U];
                g_framebuffer[i][1] = data[i * 3U + 1U];
                g_framebuffer[i][2] = data[i * 3U + 2U];
            }
            matrix_push_frame();
            s_host_active = 1U;
        }
        break;
    case 0x11U: /* Custom SM16380SC REG5 gain (LE uint16) */
        if (len >= 2U) {
            uint16_t gain = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
            matrix_set_gain(gain);
        }
        break;
    case 0x12U: /* Custom compact palette frame wrapper */
        (void)decode_custom_palette_frame(data, len);
        break;
    case 0xFEU: /* Wireless bootloader entry: [0xA5, 0x5A, 0xDE, 0xAD] */
        if (len >= 4U && data[0] == 0xA5U && data[1] == 0x5AU &&
            data[2] == 0xDEU && data[3] == 0xADU) {
            *((volatile uint32_t *)0x20000FF8UL) = 0xB00710ADUL;
            __asm__ volatile ("dsb");
            SCB->AIRCR = 0x05FA0004UL; /* SYSRESETREQ into bootloader */
            __asm__ volatile ("dsb");
            while (1) {}
        }
        break;
    default:
        break;
    }
}

void uart_proto_poll(uint32_t now_ms) {
    if (s_state != 0U && (now_ms - s_last_rx_ms) > PROTO_TIMEOUT) {
        s_state = 0U;
    }

    while (s_ring_tail != s_ring_head) {
        uint8_t b = s_ring_buf[s_ring_tail];
        s_ring_tail = (uint16_t)((s_ring_tail + 1U) & (RING_BUF_SIZE - 1U));
        s_last_rx_ms = now_ms;

        switch (s_state) {
        case 0U: /* Start byte */
            if (b == 0xAAU) s_state = 1U;
            break;
        case 1U: /* LEN_LO */
            s_pkt_len = b;
            s_state = 2U;
            break;
        case 2U: /* LEN_HI */
            s_pkt_len |= (uint16_t)b << 8;
            s_pkt_pos = 0U;
            s_state = 3U;
            break;
        case 3U: /* CMD */
            s_pkt_cmd = b;
            if (s_pkt_len > MAX_PAYLOAD) {
                s_state = 0U;
            } else if (s_pkt_len == 0U) {
                s_state = 5U;
            } else {
                s_state = 4U;
            }
            break;
        case 4U: /* PAYLOAD */
            s_payload[s_pkt_pos++] = b;
            if (s_pkt_pos >= s_pkt_len) {
                s_state = 5U;
            }
            break;
        case 5U: /* End byte */
            s_state = 0U;
            if (b == 0xBBU) {
                handle_command(s_pkt_cmd, s_payload, s_pkt_len);
            }
            break;
        default:
            s_state = 0U;
            break;
        }
    }
}

uint8_t uart_proto_has_host_frame(void) {
    return s_host_active;
}
