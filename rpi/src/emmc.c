/*
 * SD card on the BCM2835 Arasan SDHCI ("EMMC") controller, polled PIO.
 *
 * GPIO48-53 are switched to ALT3 so the SD slot is routed to this controller
 * (the firmware may leave it on the SDHOST block). Supports SDSC/SDHC/SDXC,
 * 4-bit bus at 25 MHz, single- and multi-block transfers (auto CMD12).
 * All registers are accessed 32 bits wide (BCM2835 requirement).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "rpi.h"

#define EMMC 0x300000u
#define R_ARG2 (EMMC + 0x00)
#define R_BLKSIZECNT (EMMC + 0x04)
#define R_ARG1 (EMMC + 0x08)
#define R_CMDTM (EMMC + 0x0C)
#define R_RESP0 (EMMC + 0x10)
#define R_RESP1 (EMMC + 0x14)
#define R_RESP2 (EMMC + 0x18)
#define R_RESP3 (EMMC + 0x1C)
#define R_DATA (EMMC + 0x20)
#define R_STATUS (EMMC + 0x24)
#define R_CONTROL0 (EMMC + 0x28)
#define R_CONTROL1 (EMMC + 0x2C)
#define R_INTERRUPT (EMMC + 0x30)
#define R_IRPT_MASK (EMMC + 0x34)
#define R_IRPT_EN (EMMC + 0x38)
#define R_CONTROL2 (EMMC + 0x3C)
#define R_SLOTISR_VER (EMMC + 0xFC)

#define ST_CMD_INHIBIT (1u << 0)
#define ST_DAT_INHIBIT (1u << 1)

#define C1_CLK_INTLEN (1u << 0)
#define C1_CLK_STABLE (1u << 1)
#define C1_CLK_EN (1u << 2)
#define C1_SRST_HC (1u << 24)
#define C1_SRST_CMD (1u << 25)
#define C1_SRST_DATA (1u << 26)

#define INT_CMD_DONE (1u << 0)
#define INT_DATA_DONE (1u << 1)
#define INT_WRITE_RDY (1u << 4)
#define INT_READ_RDY (1u << 5)
#define INT_ERR (1u << 15)
#define INT_CTO (1u << 16)
#define INT_ERR_MASK 0xFFFF8000u

/* CMDTM */
#define TM_BLKCNT_EN (1u << 1)
#define TM_AUTO_CMD12 (1u << 2)
#define TM_DAT_READ (1u << 4)
#define TM_MULTI (1u << 5)
#define RSP_NONE (0u << 16)
#define RSP_136 (1u << 16)
#define RSP_48 (2u << 16)
#define RSP_48B (3u << 16)
#define CMD_CRCCHK (1u << 19)
#define CMD_IXCHK (1u << 20)
#define CMD_ISDATA (1u << 21)
#define CMD(i) ((uint32_t)(i) << 24)

#define R1 (RSP_48 | CMD_CRCCHK | CMD_IXCHK)
#define R1B (RSP_48B | CMD_CRCCHK | CMD_IXCHK)
#define R2 (RSP_136 | CMD_CRCCHK)
#define R3 (RSP_48)
#define R6 (RSP_48 | CMD_CRCCHK | CMD_IXCHK)
#define R7 (RSP_48 | CMD_CRCCHK | CMD_IXCHK)

enum { SD_OK = 0, SD_ERR = -2, SD_TIMEOUT = -3 };
#define CP_SD_TRY(x)          \
    do {                      \
        int _r = (x);         \
        if (_r) return _r;    \
    } while (0)

static bool s_ready, s_sdhc;
static uint32_t s_rca, s_base_hz = 50000000u, s_blocks;
static uint32_t s_wdelay_us = 10;

/* The BCM2835 EMMC block can lose a register write that follows another one
 * within two SD clock cycles (5 us at 400 kHz): pace the writes. */
static void ew(uint32_t reg, uint32_t v)
{
    mmio_w(reg, v);
    delay_us(s_wdelay_us);
}

uint32_t sd_blocks_hint(void)
{
    return s_blocks;
}

static bool wait_clear(uint32_t reg, uint32_t mask, uint32_t us)
{
    uint64_t end = timer_us() + us;
    while (mmio_r(reg) & mask)
        if (timer_us() > end) return false;
    return true;
}

static int wait_int(uint32_t mask, uint32_t us)
{
    uint64_t end = timer_us() + us;
    uint32_t v;
    while (!((v = mmio_r(R_INTERRUPT)) & (mask | INT_ERR_MASK)))
        if (timer_us() > end) return SD_TIMEOUT;
    if (v & INT_ERR_MASK) {
        ew(R_INTERRUPT, v);
        return (v & INT_CTO) ? SD_TIMEOUT : SD_ERR;
    }
    ew(R_INTERRUPT, mask);
    return SD_OK;
}

static void reset_line(uint32_t bit)
{
    ew(R_CONTROL1, mmio_r(R_CONTROL1) | bit);
    wait_clear(R_CONTROL1, bit, 100000);
}

static int set_clock(uint32_t hz)
{
    if (!wait_clear(R_STATUS, ST_CMD_INHIBIT | ST_DAT_INHIBIT, 100000)) return SD_TIMEOUT;
    uint32_t c1 = mmio_r(R_CONTROL1) & ~C1_CLK_EN;
    ew(R_CONTROL1, c1);
    delay_us(10);
    /* 10-bit divided clock (SDHCI v3): f = base / (2 * div), div = 0 -> base */
    uint32_t div = (s_base_hz + 2u * hz - 1u) / (2u * hz);
    if (div > 0x3FF) div = 0x3FF;
    c1 &= ~(0xFFE0u | (0xFu << 16)); /* divider, generator select, data timeout */
    c1 |= ((div & 0xFFu) << 8) | (((div >> 8) & 3u) << 6) | C1_CLK_INTLEN;
    c1 |= 0xEu << 16; /* data timeout = TMCLK * 2^27 */
    ew(R_CONTROL1, c1);
    uint64_t end = timer_us() + 100000u;
    while (!(mmio_r(R_CONTROL1) & C1_CLK_STABLE))
        if (timer_us() > end) return SD_TIMEOUT;
    ew(R_CONTROL1, c1 | C1_CLK_EN);
    delay_us(10);
    s_wdelay_us = hz <= 400000u ? 10u : 1u;
    return SD_OK;
}

static int cmd(uint32_t cmdtm, uint32_t arg, uint32_t *resp)
{
    bool busy = (cmdtm & (3u << 16)) == RSP_48B;
    if (!wait_clear(R_STATUS, ST_CMD_INHIBIT | ((busy || (cmdtm & CMD_ISDATA)) ? ST_DAT_INHIBIT : 0), 500000))
        return SD_TIMEOUT;
    ew(R_INTERRUPT, 0xFFFFFFFFu);
    ew(R_ARG1, arg);
    ew(R_CMDTM, cmdtm);
    int rc = wait_int(INT_CMD_DONE, 500000);
    if (rc) {
        reset_line(C1_SRST_CMD);
        return rc;
    }
    if (resp) {
        resp[0] = mmio_r(R_RESP0);
        if ((cmdtm & (3u << 16)) == RSP_136) {
            resp[1] = mmio_r(R_RESP1);
            resp[2] = mmio_r(R_RESP2);
            resp[3] = mmio_r(R_RESP3);
        }
    }
    if (busy) {
        rc = wait_int(INT_DATA_DONE, 1000000);
        if (rc) reset_line(C1_SRST_DATA);
    }
    return rc;
}

static int app_cmd(uint32_t cmdtm, uint32_t arg, uint32_t *resp)
{
    CP_SD_TRY(cmd(CMD(55) | R1, s_rca << 16, NULL));
    return cmd(cmdtm, arg, resp);
}

int sd_init(void)
{
    s_ready = false;
    for (unsigned p = 48; p <= 53; p++) {
        gpio_fsel(p, GPIO_ALT3);
        gpio_pull(p, p == 48 ? GPIO_PULL_OFF : GPIO_PULL_UP);
    }
    uint32_t v[2] = {MBOX_CLOCK_EMMC, 0};
    if (mbox_property(MBOX_TAG_GET_CLOCK_RATE, v, 1, 2) >= 8 && v[1] >= 1000000u) s_base_hz = v[1];

    ew(R_CONTROL0, 0);
    ew(R_CONTROL2, 0);
    reset_line(C1_SRST_HC);
    if (mmio_r(R_CONTROL1) & C1_SRST_HC) return SD_TIMEOUT;
    ew(R_CONTROL0, 0xF00u); /* SD bus power on, 3.3 V */
    delay_us(1000);
    CP_SD_TRY(set_clock(400000));
    ew(R_IRPT_EN, 0);            /* polled: nothing reaches the ARM interrupt controller */
    ew(R_IRPT_MASK, 0xFFFFFFFFu); /* but report every status bit */
    ew(R_INTERRUPT, 0xFFFFFFFFu);
    delay_us(2000);

    s_rca = 0;
    CP_SD_TRY(cmd(CMD(0) | RSP_NONE, 0, NULL));
    uint32_t r[4];
    bool v2 = cmd(CMD(8) | R7, 0x1AA, r) == SD_OK;
    if (v2 && (r[0] & 0xFFF) != 0x1AA) return SD_ERR;
    uint32_t ocr = 0;
    uint64_t end = timer_us() + 2000000u;
    do {
        if (app_cmd(CMD(41) | R3, (v2 ? 0x40000000u : 0) | 0x00FF8000u, &ocr)) return SD_ERR;
        if (ocr & 0x80000000u) break;
        delay_ms(10);
    } while (timer_us() < end);
    if (!(ocr & 0x80000000u)) return SD_TIMEOUT;
    s_sdhc = (ocr & 0x40000000u) != 0;

    CP_SD_TRY(cmd(CMD(2) | R2, 0, r));            /* CID */
    CP_SD_TRY(cmd(CMD(3) | R6, 0, r));            /* RCA */
    s_rca = r[0] >> 16;
    CP_SD_TRY(cmd(CMD(9) | R2, s_rca << 16, r));  /* CSD (bits shifted right by 8 by the controller) */
    if (((r[3] >> 22) & 3u) == 1u) {              /* CSD v2: C_SIZE in bits [69:48] -> r[1] [29:8] */
        uint32_t c_size = (r[1] >> 8) & 0x3FFFFFu;
        s_blocks = (c_size + 1u) * 1024u;
    } else {                                      /* CSD v1 */
        uint32_t read_bl_len = (r[2] >> 8) & 0xFu;
        uint32_t c_size = ((r[2] & 0x3u) << 10) | (r[1] >> 22);
        uint32_t mult = (r[1] >> 7) & 7u;
        s_blocks = ((c_size + 1u) << (mult + 2u)) << read_bl_len >> 9;
    }
    CP_SD_TRY(cmd(CMD(7) | R1B, s_rca << 16, NULL)); /* select */
    CP_SD_TRY(set_clock(25000000));
    if (!s_sdhc) CP_SD_TRY(cmd(CMD(16) | R1, 512, NULL));
    if (app_cmd(CMD(6) | R1, 2, NULL) == SD_OK) /* 4-bit bus */
        ew(R_CONTROL0, mmio_r(R_CONTROL0) | (1u << 1));
    s_ready = true;
    rpi_log("sd: %s card, %lu MiB, base clock %lu Hz\n", s_sdhc ? "SDHC/XC" : "SDSC",
            (unsigned long)(s_blocks / 2048u), (unsigned long)s_base_hz);
    return SD_OK;
}

static int xfer(bool write, uint32_t lba, uint32_t count, uint8_t *buf)
{
    if (!s_ready) return SD_ERR;
    if (!count) return SD_OK;
    uint32_t arg = s_sdhc ? lba : lba * 512u;
    uint32_t tm = CMD_ISDATA | R1 | TM_BLKCNT_EN | (write ? 0 : TM_DAT_READ);
    if (count > 1)
        tm |= CMD(write ? 25 : 18) | TM_MULTI | TM_AUTO_CMD12;
    else
        tm |= CMD(write ? 24 : 17);
    if (!wait_clear(R_STATUS, ST_CMD_INHIBIT | ST_DAT_INHIBIT, 500000)) return SD_TIMEOUT;
    ew(R_BLKSIZECNT, (count << 16) | 512u);
    int rc = cmd(tm, arg, NULL);
    for (uint32_t b = 0; !rc && b < count; b++) {
        rc = wait_int(write ? INT_WRITE_RDY : INT_READ_RDY, 1000000);
        if (rc) break;
        for (int i = 0; i < 128; i++) {
            if (write) {
                uint32_t w = 0xFFFFFFFFu;
                if (buf) memcpy(&w, buf + b * 512u + (uint32_t)i * 4u, 4);
                mmio_w(R_DATA, w);
            } else {
                uint32_t w = mmio_r(R_DATA);
                memcpy(buf + b * 512u + (uint32_t)i * 4u, &w, 4);
            }
        }
    }
    /* DATA_DONE for writes is signalled after the card leaves its busy state: durable. */
    if (!rc) rc = wait_int(INT_DATA_DONE, 2000000);
    if (rc) {
        reset_line(C1_SRST_CMD);
        reset_line(C1_SRST_DATA);
        if (count > 1) cmd(CMD(12) | R1B, 0, NULL);
    }
    return rc;
}

int sd_read(uint32_t lba, uint32_t count, void *buf)
{
    return xfer(false, lba, count, (uint8_t *)buf);
}

int sd_write(uint32_t lba, uint32_t count, const void *buf)
{
    return xfer(true, lba, count, (uint8_t *)(uintptr_t)buf);
}
