/*
 * Divoom Pixoo 16x16 (AK1052EN048 / PROGV1.0.18) Wireless Management Handler v1.3
 *
 * Linked at 0x0028E000 (4 KB free 0xFF region inside PROG's 0x8F000 partition).
 * Invoked from divoom_app_protocol_handle default case (0x002148D0):
 *   r0 = r5 (ctx + 0x180; *(void **)(r5 + 0x18) == active BLE/SPP handle)
 *   r1 = r4 (pkt struct; *(uint16_t *)(r4 + 2) == len, *(uint8_t **)(r4 + 8) == buf)
 *
 * Commands:
 *   0xE0 FLASH_READ      [page_u16, off_u8, cnt<=64]
 *   0xE1 FLASH_ERASE_4K  [sec_u16, 0xA5, 0x5A]                  (Boot A & Slot A locked)
 *   0xE2 FLASH_WRITE     [page_u16, 0xA5, 0x5A, data[256]]      (Boot A & Slot A locked + verify)
 *   0xE3 GET_INFO        []                                     -> v1.3 "WOTA" + bounds
 *   0xE4 REBOOT          [0xA5, 0x5A]
 *   0xE5 LED_UART_TX     [len_u16, raw[1..280]]                 -> GD32F130 PA10 (230400 8N1)
 *   0xE6 MEM_READ        [addr_u32, cnt<=64]                    -> live RAM/MMIO/Flash read
 *   0xE7 MEM_WRITE       [addr_u32, 0xA5, 0x5A, cnt<=64, data]  -> live RAM/MMIO write
 *   0xE8 CALL_ADDR       [fn_u32, r0, r1, r2, r3, 0xA5, 0x5A]   -> returns uint32_t r0
 *   0xE9 COPY_B_TO_A     [sec_cnt_u16, sum32_u32, 0xDE, 0xAD]   -> safe Slot B -> Slot A update
 *
 * Guarantees:
 *   - Zero heap allocation (all replies <= 72 B -> divoom_send_packet fast static path).
 *   - Boot A (sectors 0..7, 0x000000..0x007FFF) is ALWAYS write/erase protected.
 *   - COPY_B_TO_A verifies Slot B "PROG" magic + unsigned 32-bit byte sum on-chip
 *     before erasing a single sector of Slot A.
 */

#include <stdint.h>
#include <stddef.h>

typedef void     (*fn_send_packet_t)(void *handle, uint8_t cmd, const uint8_t *data, uint32_t len);
typedef uint32_t (*fn_flash_rw_t)(uint32_t page, uint8_t *buf, uint32_t page_count);
typedef uint32_t (*fn_flash_erase_t)(uint32_t sector_4k);
typedef void     (*fn_set_flash_mode_t)(uint8_t mode);
typedef void     (*fn_led_uart_send_t)(const uint8_t *buf, uint32_t len);
typedef void     (*fn_soc_reboot_t)(void);
typedef uint32_t (*fn_dyn_call_t)(uint32_t r0, uint32_t r1, uint32_t r2, uint32_t r3);

#define FN_SEND_PACKET      ((fn_send_packet_t)(0x00211164u | 1u))
#define FN_FLASH_WRITE      ((fn_flash_rw_t)(0x00267324u | 1u))
#define FN_FLASH_READ       ((fn_flash_rw_t)(0x00267350u | 1u))
#define FN_FLASH_ERASE      ((fn_flash_erase_t)(0x00267380u | 1u))
#define FN_SET_FLASH_MODE   ((fn_set_flash_mode_t)(0x002090A2u | 1u))
#define FN_LED_UART_SEND    ((fn_led_uart_send_t)(0x00224756u | 1u))
#define FN_SOC_REBOOT       ((fn_soc_reboot_t)(0x0020BBA4u | 1u))

#define FLASH_MODE_LOCKED   7u
#define FLASH_MODE_UNLOCKED 8u

#define CMD_FLASH_READ   0xE0u
#define CMD_FLASH_ERASE  0xE1u
#define CMD_FLASH_WRITE  0xE2u
#define CMD_GET_INFO     0xE3u
#define CMD_REBOOT       0xE4u
#define CMD_LED_UART_TX  0xE5u
#define CMD_MEM_READ     0xE6u
#define CMD_MEM_WRITE    0xE7u
#define CMD_CALL_ADDR    0xE8u
#define CMD_COPY_B_TO_A  0xE9u

#define ST_OK            0x00u
#define ST_BAD_CHECKSUM  0xF9u
#define ST_BAD_LEN       0xFAu
#define ST_VERIFY_FAIL   0xFBu
#define ST_BAD_MAGIC     0xFCu
#define ST_OUT_OF_BOUNDS 0xFDu
#define ST_PROTECTED     0xFEu

#define MAGIC0           0xA5u
#define MAGIC1           0x5Au
#define SWAP_MAGIC0      0xDEu
#define SWAP_MAGIC1      0xADu

#define MAX_SECTORS      1024u
#define MAX_PAGES        16384u

/* Slot A: 0x020000 (sector 32), Slot B: 0x0B0000 (sector 176), max 143 sectors (0x8F000 B) */
#define SLOT_A_SEC_START 32u
#define SLOT_A_SEC_END   174u
#define SLOT_B_SEC_START 176u
#define SLOT_MAX_SECTORS 143u

static inline int is_sector_protected(uint32_t sector) {
    if (sector < 8u) {
        return 1; /* Boot A */
    }
    if (sector >= SLOT_A_SEC_START && sector <= SLOT_A_SEC_END) {
        return 1; /* Active Slot A */
    }
    return 0;
}

static inline uint16_t read_u16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline uint32_t read_u32_le(const uint8_t *p) {
    return (uint32_t)p[0]
         | ((uint32_t)p[1] << 8)
         | ((uint32_t)p[2] << 16)
         | ((uint32_t)p[3] << 24);
}

static inline void write_u32_le(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
    p[2] = (uint8_t)((v >> 16) & 0xFFu);
    p[3] = (uint8_t)((v >> 24) & 0xFFu);
}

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
    if (cmd < CMD_FLASH_READ || cmd > CMD_COPY_B_TO_A) {
        return;
    }

    void *handle = *(void * const *)((const uint8_t *)r5_ctx_off + 0x18);

    /* Strictly 4-byte aligned buffer required by AK1052 spi_flash_read/write */
    uint8_t page_buf[256] __attribute__((aligned(4)));
    uint8_t resp[72];

    if (cmd == CMD_GET_INFO) {
        resp[0]  = ST_OK;
        resp[1]  = 1u;   /* major */
        resp[2]  = 3u;   /* minor: WOTA v1.3 */
        resp[3]  = 'W';
        resp[4]  = 'O';
        resp[5]  = 'T';
        resp[6]  = 'A';
        resp[7]  = 0x00u;
        resp[8]  = 0x00u;
        resp[9]  = 0x40u;
        resp[10] = 0x00u; /* 4 MB */
        resp[11] = SLOT_A_SEC_START;
        resp[12] = 0u;
        resp[13] = SLOT_A_SEC_END;
        resp[14] = 0u;
        FN_SEND_PACKET(handle, CMD_GET_INFO, resp, 15u);
        return;
    }

    if (cmd == CMD_FLASH_READ) {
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
        if (pkt_len < 3u || buf[1] != MAGIC0 || buf[2] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_REBOOT, resp, 1u);
            return;
        }
        resp[0] = ST_OK;
        FN_SEND_PACKET(handle, CMD_REBOOT, resp, 1u);
        for (volatile uint32_t d = 0; d < 2000000u; d++) {
            __asm__ volatile ("nop");
        }
        FN_SOC_REBOOT();
    }

    if (cmd == CMD_LED_UART_TX) {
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

    if (cmd == CMD_MEM_READ) {
        /* Req: [cmd, addr_u32, cnt_u8] (6 bytes) */
        if (pkt_len < 6u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_MEM_READ, resp, 1u);
            return;
        }
        uint32_t addr = read_u32_le(buf + 1);
        uint32_t cnt  = buf[5];
        if (cnt == 0u || cnt > 64u) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_MEM_READ, resp, 1u);
            return;
        }
        const volatile uint8_t *src = (const volatile uint8_t *)addr;
        resp[0] = ST_OK;
        for (uint32_t i = 0; i < cnt; i++) {
            resp[1u + i] = src[i];
        }
        FN_SEND_PACKET(handle, CMD_MEM_READ, resp, 1u + cnt);
        return;
    }

    if (cmd == CMD_MEM_WRITE) {
        /* Req: [cmd, addr_u32, 0xA5, 0x5A, cnt_u8, data[cnt]] */
        if (pkt_len < 9u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_MEM_WRITE, resp, 1u);
            return;
        }
        if (buf[5] != MAGIC0 || buf[6] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_MEM_WRITE, resp, 1u);
            return;
        }
        uint32_t addr = read_u32_le(buf + 1);
        uint32_t cnt  = buf[7];
        if (cnt == 0u || cnt > 64u || (uint32_t)pkt_len < (8u + cnt)) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_MEM_WRITE, resp, 1u);
            return;
        }
        volatile uint8_t *dst = (volatile uint8_t *)addr;
        for (uint32_t i = 0; i < cnt; i++) {
            dst[i] = buf[8u + i];
        }
        resp[0] = ST_OK;
        resp[1] = (uint8_t)cnt;
        FN_SEND_PACKET(handle, CMD_MEM_WRITE, resp, 2u);
        return;
    }

    if (cmd == CMD_CALL_ADDR) {
        /* Req: [cmd, fn_u32, r0_u32, r1_u32, r2_u32, r3_u32, 0xA5, 0x5A] (23 bytes) */
        if (pkt_len < 23u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_CALL_ADDR, resp, 1u);
            return;
        }
        if (buf[21] != MAGIC0 || buf[22] != MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_CALL_ADDR, resp, 1u);
            return;
        }
        fn_dyn_call_t fn = (fn_dyn_call_t)read_u32_le(buf + 1);
        uint32_t a0 = read_u32_le(buf + 5);
        uint32_t a1 = read_u32_le(buf + 9);
        uint32_t a2 = read_u32_le(buf + 13);
        uint32_t a3 = read_u32_le(buf + 17);
        uint32_t ret = fn(a0, a1, a2, a3);
        resp[0] = ST_OK;
        write_u32_le(resp + 1, ret);
        FN_SEND_PACKET(handle, CMD_CALL_ADDR, resp, 5u);
        return;
    }

    if (cmd == CMD_COPY_B_TO_A) {
        /* Req: [cmd, sec_cnt_u16, expected_sum32_u32, 0xDE, 0xAD] (9 bytes)
         * Safe on-chip Slot B -> Slot A self-updater (AK1052 runs from RAM).
         * Verifies "PROG" header AND unsigned 32-bit byte sum BEFORE touching Slot A.
         */
        if (pkt_len < 9u) {
            resp[0] = ST_BAD_LEN;
            FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 1u);
            return;
        }
        if (buf[7] != SWAP_MAGIC0 || buf[8] != SWAP_MAGIC1) {
            resp[0] = ST_BAD_MAGIC;
            FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 1u);
            return;
        }
        uint32_t sec_cnt = read_u16_le(buf + 1);
        uint32_t want_sum = read_u32_le(buf + 3);
        if (sec_cnt == 0u || sec_cnt > SLOT_MAX_SECTORS) {
            resp[0] = ST_OUT_OF_BOUNDS;
            FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 1u);
            return;
        }

        /* Pass 1: Verify Slot B header ("PROG") and full 32-bit byte sum */
        uint32_t total_pages = sec_cnt << 4;
        uint32_t sum = 0u;
        for (uint32_t p = 0u; p < total_pages; p++) {
            FN_FLASH_READ((SLOT_B_SEC_START << 4) + p, page_buf, 1u);
            if (p == 0u && !(page_buf[0] == 'P' && page_buf[1] == 'R' &&
                             page_buf[2] == 'O' && page_buf[3] == 'G')) {
                resp[0] = ST_BAD_CHECKSUM;
                FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 1u);
                return;
            }
            for (uint32_t i = 0u; i < 256u; i++) {
                sum += page_buf[i];
            }
        }
        if (sum != want_sum) {
            resp[0] = ST_BAD_CHECKSUM;
            write_u32_le(resp + 1, sum);
            FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 5u);
            return;
        }

        /* Pass 2: Verified! Copy Slot B -> Slot A sector by sector */
        FN_SET_FLASH_MODE(FLASH_MODE_UNLOCKED);
        for (uint32_t s = 0u; s < sec_cnt; s++) {
            uint32_t src_sec = SLOT_B_SEC_START + s;
            uint32_t dst_sec = SLOT_A_SEC_START + s;
            FN_FLASH_ERASE(dst_sec);
            for (uint32_t p = 0u; p < 16u; p++) {
                FN_FLASH_READ((src_sec << 4) + p, page_buf, 1u);
                FN_FLASH_WRITE((dst_sec << 4) + p, page_buf, 1u);
            }
        }
        FN_SET_FLASH_MODE(FLASH_MODE_LOCKED);

        resp[0] = ST_OK;
        write_u32_le(resp + 1, sum);
        FN_SEND_PACKET(handle, CMD_COPY_B_TO_A, resp, 5u);
        for (volatile uint32_t d = 0; d < 2000000u; d++) {
            __asm__ volatile ("nop");
        }
        FN_SOC_REBOOT();
    }
}
