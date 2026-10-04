/*
 * BCM2835/6/7 hardware RNG (RNG200-predecessor "RNG" block at +0x104000).
 * Used as the entropy source for the mbedTLS CTR-DRBG (cp_plat_entropy).
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rpi.h"

#define RNG_CTRL 0x104000u
#define RNG_STATUS 0x104004u
#define RNG_DATA 0x104008u
#define RNG_INT_MASK 0x104010u

void hwrng_init(void)
{
    mmio_w(RNG_STATUS, 0x40000u);                          /* discard the first 0x40000 warm-up bits */
    mmio_w(RNG_INT_MASK, mmio_r(RNG_INT_MASK) | 1u);       /* no interrupts */
    mmio_w(RNG_CTRL, mmio_r(RNG_CTRL) | 1u);               /* enable */
}

bool hwrng_read(uint32_t *out)
{
    uint64_t deadline = timer_us() + 1000000u;
    while ((mmio_r(RNG_STATUS) >> 24) == 0)
        if (timer_us() > deadline) return false;
    *out = mmio_r(RNG_DATA);
    return true;
}
