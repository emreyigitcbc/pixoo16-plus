/*
 * Divoom Pixoo 16x16 (AK1052EN048 / PROGV1.0.18) Wireless Management Handler
 *
 * Linked at 0x0028E000 (4 KB free 0xFF region inside PROG's 0x8F000 partition).
 * Invoked from divoom_app_protocol_handle default case (0x002148D0):
 *   r0 = r5 (ctx + 0x180; *(void **)(r5 + 0x18) == active BLE/SPP handle)
 *   r1 = r4 (pkt struct; *(uint16_t *)(r4 + 2) == len, *(uint8_t **)(r4 + 8) == buf)
 *
 * Design guarantees:
 *   - Zero dynamic memory allocation (no malloc/free; all replies <= 72 bytes
 *     so divoom_send_packet uses its static fast-path buffer < 0x96 bytes).
 *   - Bounded stack usage (single 256-byte 4-byte-aligned page buffer + 72-byte reply).
 *   - Hardware safety guardrails: Boot A (sectors 0..7) and executing Slot A
 *     (sectors 32..174) are unconditionally write/erase protected.
 *   - Destructive commands (ERASE, WRITE, REBOOT) require 0xA5 0x5A arming magic.
 *   - Every page write performs an inline on-chip read-back verification.
 */

#include <stdint.h>
#include <stddef.h>

/* Verified PROGV1.0.18 Thumb function addresses (bit 0 = 1 for Thumb interworking) */
typedef void     (*fn_send_packet_t)(void *handle, uint8_t cmd, const uint8_t *data, uint32_t len);
typedef uint32_t (*fn_flash_rw_t)(uint32_t page, uint8_t *buf, uint32_t page_count);
typedef uint32_t (*fn_flash_erase_t)(uint32_t sector_4k);
typedef void     (*fn_set_flash_mode_t)(uint8_t mode);
typedef void     (*fn_led_uart_send_t)(const uint8_t *buf, uint32_t len);
typedef void     (*fn_soc_reboot_t)(void);

#define FN_SEND_PACKET      ((fn_send_packet_t)(0x00211164u | 1u))
#define FN_FLASH_WRITE      ((fn_flash_rw_t)(0x00267324u | 1u))
#define FN_FLASH_READ       ((fn_flash_rw_t)(0x00267350u | 1u))
#define FN_FLASH_ERASE      ((fn_flash_erase_t)(0x00267380u | 1u))
#define FN_SET_FLASH_MODE   ((fn_set_flash_mode_t)(0x002090A2u | 1u))
#define FN_LED_UART_SEND    ((fn_led_uart_send_t)(0x00224756u | 1u))
#define FN_SOC_REBOOT       ((fn_soc_reboot_t)(0x0020BBA4u | 1u))

/* Stock AK1052 software flash write guard modes (0x008033B8):
 *   7 = locked (default; triggers reboot on unexpected write/erase)
 *   8 = unlocked (allow all partitions; our own is_sector_protected() enforces Boot A & Slot A safety)
 */
#define FLASH_MODE_LOCKED   7u
#define FLASH_MODE_UNLOCKED 8u

/* Wireless management opcodes */
#define CMD_FLASH_READ   0xE0u
#define CMD_FLASH_ERASE  0xE1u
#define CMD_FLASH_WRITE  0xE2u
#define CMD_GET_INFO     0xE3u
#define CMD_REBOOT       0xE4u
#define CMD_LED_UART_TX  0xE5u

/* Status codes */
#define ST_OK            0x00u
#define ST_BAD_LEN       0xFAu
#define ST_VERIFY_FAIL   0xFBu
#define ST_BAD_MAGIC     0xFCu
#define ST_OUT_OF_BOUNDS 0xFDu
#define ST_PROTECTED     0xFEu

/* Arming magic for destructive commands */
#define MAGIC0           0xA5u
#define MAGIC1           0x5Au

/* 25Q32ESIG geometry (4 MB = 1024 sectors of 4 KB = 16384 pages of 256 B) */
#define MAX_SECTORS      1024u
#define MAX_PAGES        16384u

/* Protected 4 KB sector ranges:
 *   Boot A: 0x000000..0x007FFF -> sectors 0..7
 *   Slot A: 0x020000..0x0AEFFF -> sectors 32..174 (active XIP firmware)
 */
static inline int is_sector_protected(uint32_t sector) {
    if (sector < 8u) {
        return 1;
    }
    if (sector >= 32u && sector <= 174u) {
        return 1;
    }
    return 0;
}

static inline uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

/* Entry point placed at exact start of 0x0028E000 via .text.entry */
__attribute__((section(".text.entry"), used, noinline))
void wireless_cmd_handler(void *r5_ctx_off, void *r4_pkt) {
    if (!r5_ctx_off || !r4_pkt) {
        return;
    }

    const uint8_t *pkt_base = (const uint8_t *)r4_pkt;
    uint16_t pkt_len = (uint16_t)(pkt_base[2] | ((uint16_t)pkt_base[3] << 8));
    const uint8_t *buf = *(const uint8_t * const *)(pkt_base + 8);
    if (!buf || pkt_len < 1u) {
        return;
    }

    uint8_t cmd = buf[0];
    if (cmd < CMD_FLASH_READ || cmd > CMD_LED_UART_TX) {
        return;
    }

    void *handle = *(void * const *)((const uint8_t *)r5_ctx_off + 0x18);

    /* Strictly 4-byte aligned buffer required by AK1052 spi_flash_read/write */
    uint8_t page_buf[256] __attribute__((aligned(4)));
    uint8_t resp[72];

    if (cmd == CMD_GET_INFO) {
        /* Reply: status(1) + ver(2) + "WOTA"(4) + flash_size(4) + slotA_start_sec(2) + slotA_end_sec(2) = 15 B */
        resp[0]  = ST_OK;
        resp[1]  = 1u;   /* major */
        resp[2]  = 2u;   /* minor (1.2: adds CMD 0xE5 BLE -> GD32F130 PA10 UART TX bridge) */
        resp[3]  = 'W';
        resp[4]  = 'O';
        resp[5]  = 'T';
        resp[6]  = 'A';
        resp[7]  = 0x00u;
        resp[8]  = 0x00u;
        resp[9]  = 0x40u;
        resp[10] = 0x00u; /* 0x00400000 = 4 MB */
        resp[11] = 32u;   /* Slot A protected start sector (lo) */
        resp[12] = 0u;
        resp[13] = 174u;  /* Slot A protected end sector (lo) */
        resp[14] = 0u;
        FN_SEND_PACKET(handle, CMD_GET_INFO, resp, 15u);
        return;
    }

    if (cmd == CMD_FLASH_READ) {
        /* Req: [cmd, page_lo, page_hi, offset, count] (5 bytes) */
        if (pkt_len < 5u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_FLASH_READ, resp, 1u);
            return;
        }
        uint32_t page   = read_u16_le(buf + 1);
        uint32_t offset = buf[3];
        uint32_t count  = buf[4];

        if (page >= MAX_PAGES || count == 0u || count > 64u || (offset + count) > 256u) {
            resp[0] = ST_OUT_OF_BOUNDS;
            resp[1] = buf[1];
            resp[2] = buf[2];
            resp[3] = buf[3];
            FN_SEND_PACKET(handle, CMD_FLASH_READ, resp, 4u);
            return;
        }

        FN_FLASH_READ(page, page_buf, 1u);

        resp[0] = ST_OK;
        resp[1] = buf[1];
        resp[2] = buf[2];
        resp[3] = buf[3];
        for (uint32_t i = 0; i < count; i++) {
            resp[4u + i] = page_buf[offset + i];
        }
        FN_SEND_PACKET(handle, CMD_FLASH_READ, resp, 4u + count);
        return;
    }

    if (cmd == CMD_FLASH_ERASE) {
        /* Req: [cmd, sector_lo, sector_hi, 0xA5, 0x5A] (5 bytes) */
        if (pkt_len < 5u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_FLASH_ERASE, resp, 1u);
            return;
        }
        uint32_t sector = read_u16_le(buf + 1);
        resp[1] = buf[1];
        resp[2] = buf[2];

        if (buf[3] != MAGIC0 || buf[4] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_FLASH_ERASE, resp, 3u);
            return;
        }
        if (sector >= MAX_SECTORS) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_FLASH_ERASE, resp, 3u);
            return;
        }
        if (is_sector_protected(sector)) {
            resp[0] = ST_PROTECTED;
            FN_SEND_PACKET(handle, CMD_FLASH_ERASE, resp, 3u);
            return;
        }

        FN_SET_FLASH_MODE(FLASH_MODE_UNLOCKED);
        FN_FLASH_ERASE(sector);
        FN_SET_FLASH_MODE(FLASH_MODE_LOCKED);
        resp[0] = ST_OK;
        FN_SEND_PACKET(handle, CMD_FLASH_ERASE, resp, 3u);
        return;
    }

    if (cmd == CMD_FLASH_WRITE) {
        /* Req: [cmd, page_lo, page_hi, 0xA5, 0x5A, data[256]] (261 bytes) */
        if (pkt_len < 261u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_FLASH_WRITE, resp, 1u);
            return;
        }
        uint32_t page   = read_u16_le(buf + 1);
        uint32_t sector = page >> 4;
        resp[1] = buf[1];
        resp[2] = buf[2];

        if (buf[3] != MAGIC0 || buf[4] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_FLASH_WRITE, resp, 3u);
            return;
        }
        if (page >= MAX_PAGES) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_FLASH_WRITE, resp, 3u);
            return;
        }
        if (is_sector_protected(sector)) {
            resp[0] = ST_PROTECTED;
            FN_SEND_PACKET(handle, CMD_FLASH_WRITE, resp, 3u);
            return;
        }

        const uint8_t *src = buf + 5;
        for (uint32_t i = 0; i < 256u; i++) {
            page_buf[i] = src[i];
        }

        FN_SET_FLASH_MODE(FLASH_MODE_UNLOCKED);
        FN_FLASH_WRITE(page, page_buf, 1u);
        FN_SET_FLASH_MODE(FLASH_MODE_LOCKED);

        /* Inline bit-exact read-back verification (reuses page_buf, zero extra stack) */
        for (uint32_t i = 0; i < 256u; i++) {
            page_buf[i] = 0u;
        }
        FN_FLASH_READ(page, page_buf, 1u);

        uint8_t status = ST_OK;
        for (uint32_t i = 0; i < 256u; i++) {
            if (page_buf[i] != src[i]) {
                status = ST_VERIFY_FAIL;
                break;
            }
        }
        resp[0] = status;
        FN_SEND_PACKET(handle, CMD_FLASH_WRITE, resp, 3u);
        return;
    }

    if (cmd == CMD_REBOOT) {
        /* Req: [cmd, 0xA5, 0x5A] (3 bytes) */
        if (pkt_len < 3u || buf[1] != MAGIC0 || buf[2] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_REBOOT, resp, 1u);
            return;
        }
        resp[0] = ST_OK;
        FN_SEND_PACKET(handle, CMD_REBOOT, resp, 1u);

        /* Brief spin so the BLE/SPP ACK notification flushes before SoC reset */
        for (volatile uint32_t d = 0; d < 2000000u; d++) {
            __asm__ volatile ("nop");
        }
        FN_SOC_REBOOT();
    }

    if (cmd == CMD_LED_UART_TX) {
        /* Req: [cmd, tx_len_lo, tx_len_hi, raw_bytes...]
         * Forwards raw bytes straight out the 230400 baud UART to GD32F130 PA10.
         * Zero heap allocation; capped at 280 bytes (covers 256 B chunk + framing).
         */
        if (pkt_len < 4u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_LED_UART_TX, resp, 1u);
            return;
        }
        uint32_t tx_len = read_u16_le(buf + 1);
        if (tx_len == 0u || tx_len > 280u || (uint32_t)pkt_len < (3u + tx_len)) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_LED_UART_TX, resp, 1u);
            return;
        }
        FN_LED_UART_SEND(buf + 3, tx_len);
        resp[0] = ST_OK;
        resp[1] = buf[1];
        resp[2] = buf[2];
        FN_SEND_PACKET(handle, CMD_LED_UART_TX, resp, 3u);
        return;
    }
}
