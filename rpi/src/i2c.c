/*
 * BSC1 I2C master on GPIO2 (SDA1) / GPIO3 (SCL1), polled, 7-bit addresses.
 * Used for the CryptPass keypad controller (TCA8418) and an optional
 * MAX17048 fuel gauge (e.g. on a UPS HAT).
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rpi.h"

#define BSC1 0x804000u
#define R_C (BSC1 + 0x00)
#define R_S (BSC1 + 0x04)
#define R_DLEN (BSC1 + 0x08)
#define R_A (BSC1 + 0x0C)
#define R_FIFO (BSC1 + 0x10)
#define R_DIV (BSC1 + 0x14)

#define C_I2CEN (1u << 15)
#define C_ST (1u << 7)
#define C_CLEAR (1u << 4)
#define C_READ (1u << 0)
#define S_CLKT (1u << 9)
#define S_ERR (1u << 8)
#define S_RXD (1u << 5)
#define S_TXD (1u << 4)
#define S_DONE (1u << 1)
#define S_TA (1u << 0)

#define MBOX_CLOCK_CORE 4u

void i2c_init(uint32_t hz)
{
    gpio_fsel(2, GPIO_ALT0);
    gpio_fsel(3, GPIO_ALT0);
    uint32_t core = 250000000u; /* VPU clock; queried because it varies with core_freq / turbo */
    uint32_t v[2] = {MBOX_CLOCK_CORE, 0};
    if (mbox_property(MBOX_TAG_GET_CLOCK_RATE, v, 1, 2) >= 8 && v[1] >= 100000000u) core = v[1];
    mmio_w(R_DIV, (core / hz) & ~1u);
    mmio_w(R_C, C_I2CEN | C_CLEAR);
    mmio_w(R_S, S_CLKT | S_ERR | S_DONE);
}

static int finish(uint64_t deadline)
{
    while (!(mmio_r(R_S) & S_DONE))
        if (timer_us() > deadline) {
            mmio_w(R_C, C_I2CEN | C_CLEAR);
            return -1;
        }
    uint32_t s = mmio_r(R_S);
    mmio_w(R_S, S_CLKT | S_ERR | S_DONE);
    return (s & (S_ERR | S_CLKT)) ? -1 : 0;
}

int i2c_write(uint8_t addr, const uint8_t *buf, size_t n)
{
    if (n > 16) return -1;
    uint64_t deadline = timer_us() + 20000u;
    mmio_w(R_C, C_I2CEN | C_CLEAR);
    mmio_w(R_S, S_CLKT | S_ERR | S_DONE);
    mmio_w(R_A, addr);
    mmio_w(R_DLEN, (uint32_t)n);
    for (size_t i = 0; i < n; i++) mmio_w(R_FIFO, buf[i]); /* FIFO holds 16 bytes */
    mmio_w(R_C, C_I2CEN | C_ST);
    return finish(deadline);
}

int i2c_write_read(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn)
{
    if (wn && i2c_write(addr, w, wn)) return -1;
    uint64_t deadline = timer_us() + 20000u;
    mmio_w(R_C, C_I2CEN | C_CLEAR);
    mmio_w(R_S, S_CLKT | S_ERR | S_DONE);
    mmio_w(R_A, addr);
    mmio_w(R_DLEN, (uint32_t)rn);
    mmio_w(R_C, C_I2CEN | C_ST | C_READ);
    size_t got = 0;
    while (got < rn) {
        uint32_t s = mmio_r(R_S);
        if (s & S_RXD) {
            r[got++] = (uint8_t)mmio_r(R_FIFO);
            continue;
        }
        if (s & (S_ERR | S_CLKT)) break;
        if ((s & S_DONE) && !(s & S_RXD)) break;
        if (timer_us() > deadline) break;
    }
    int rc = finish(deadline);
    return (rc || got != rn) ? -1 : 0;
}
