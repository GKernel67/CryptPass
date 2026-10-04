/*
 * BCM283x system timer and GPIO.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rpi.h"

#define SYST_CLO 0x3004u
#define SYST_CHI 0x3008u

#define GPFSEL0 0x200000u
#define GPSET0 0x20001Cu
#define GPCLR0 0x200028u
#define GPLEV0 0x200034u
#define GPPUD 0x200094u
#define GPPUDCLK0 0x200098u

uint64_t timer_us(void)
{
    uint32_t hi, lo;
    do {
        hi = mmio_r(SYST_CHI);
        lo = mmio_r(SYST_CLO);
    } while (hi != mmio_r(SYST_CHI));
    return ((uint64_t)hi << 32) | lo;
}

void delay_us(uint32_t us)
{
    uint64_t end = timer_us() + us;
    while (timer_us() < end) {
    }
}

void gpio_fsel(unsigned pin, unsigned fn)
{
    uint32_t reg = GPFSEL0 + (pin / 10u) * 4u, sh = (pin % 10u) * 3u;
    uint32_t v = mmio_r(reg);
    v &= ~(7u << sh);
    v |= (fn & 7u) << sh;
    mmio_w(reg, v);
}

void gpio_pull(unsigned pin, unsigned pull)
{
    /* BCM2835/6/7 sequence: set control, wait 150 cycles, clock the pin, wait, release. */
    mmio_w(GPPUD, pull & 3u);
    delay_us(5);
    mmio_w(GPPUDCLK0 + (pin / 32u) * 4u, 1u << (pin % 32u));
    delay_us(5);
    mmio_w(GPPUD, 0);
    mmio_w(GPPUDCLK0 + (pin / 32u) * 4u, 0);
}

void gpio_write(unsigned pin, bool high)
{
    mmio_w((high ? GPSET0 : GPCLR0) + (pin / 32u) * 4u, 1u << (pin % 32u));
}

bool gpio_read(unsigned pin)
{
    return (mmio_r(GPLEV0 + (pin / 32u) * 4u) >> (pin % 32u)) & 1u;
}
