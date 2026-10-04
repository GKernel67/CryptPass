/*
 * VideoCore mailbox, property channel 8.
 * Message buffers live in the .nocache section (mapped non-cacheable), so
 * no cache maintenance is needed around the GPU's accesses.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "rpi.h"

#define MBOX_READ 0xB880u
#define MBOX_STATUS 0xB898u
#define MBOX_WRITE 0xB8A0u
#define MBOX_FULL 0x80000000u
#define MBOX_EMPTY 0x40000000u
#define CH_PROP 8u

static volatile uint32_t s_buf[256] __attribute__((aligned(16), section(".nocache")));

volatile uint32_t *mbox_buffer(void)
{
    return s_buf;
}

bool mbox_call(volatile uint32_t *buf)
{
    uint32_t addr = (uint32_t)(uintptr_t)buf;
    if (addr & 0xF) return false;
    uint64_t deadline = timer_us() + 500000u;
    dsb();
    while (mmio_r(MBOX_STATUS) & MBOX_FULL)
        if (timer_us() > deadline) return false;
    /* 0xC0000000: VideoCore bus alias that bypasses the GPU L2 (Pi 2/3). */
    mmio_w(MBOX_WRITE, ((addr & 0x3FFFFFFFu) | 0xC0000000u) | CH_PROP);
    for (;;) {
        while (mmio_r(MBOX_STATUS) & MBOX_EMPTY)
            if (timer_us() > deadline) return false;
        uint32_t r = mmio_r(MBOX_READ);
        if ((r & 0xF) == CH_PROP) break;
    }
    dsb();
    return buf[1] == 0x80000000u;
}

int mbox_property(uint32_t tag, uint32_t *val, uint32_t req_words, uint32_t buf_words)
{
    if (buf_words > 240) return -1;
    volatile uint32_t *b = s_buf;
    uint32_t i = 0;
    b[i++] = 0; /* size, filled below */
    b[i++] = 0; /* request */
    b[i++] = tag;
    b[i++] = buf_words * 4u;
    b[i++] = req_words * 4u;
    for (uint32_t k = 0; k < buf_words; k++) b[i++] = k < req_words ? val[k] : 0;
    b[i++] = 0; /* end tag */
    b[0] = i * 4u;
    if (!mbox_call(b)) return -1;
    uint32_t rsp = b[4];
    if (!(rsp & 0x80000000u)) return -1;
    rsp &= 0x7FFFFFFFu;
    for (uint32_t k = 0; k < buf_words; k++) val[k] = b[5 + k];
    return (int)rsp;
}
