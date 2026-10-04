/*
 * Flat 1:1 mapping with 1 MiB sections (ARMv7 short descriptors).
 *   RAM below the peripherals : Normal, write-back write-allocate, shareable
 *   .nocache section, frame buffer: Normal non-cacheable (shared with the GPU)
 *   peripherals and above     : Device, execute-never
 * Caches are required for usable Argon2 speed, and Normal memory is required
 * for the unaligned accesses the compiler emits for ARMv7-A.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "rpi.h"

#define SECT 0x2u
#define SECT_AP_RW (3u << 10)
#define SECT_TEX1 (1u << 12)
#define SECT_C (1u << 3)
#define SECT_B (1u << 2)
#define SECT_S (1u << 16)
#define SECT_XN (1u << 4)
#define NORMAL_WBWA (SECT | SECT_AP_RW | SECT_TEX1 | SECT_C | SECT_B | SECT_S)
#define NORMAL_NC (SECT | SECT_AP_RW | SECT_TEX1 | SECT_S)
#define DEVICE (SECT | SECT_AP_RW | SECT_B | SECT_XN)

extern char __nocache_start[], __nocache_end[];
static uint32_t s_tt[4096] __attribute__((aligned(16384)));
static bool s_on;

static void tlb_flush(void)
{
    __asm__ volatile("dsb\n mcr p15, 0, %0, c8, c7, 0\n mcr p15, 0, %0, c7, c5, 6\n dsb\n isb" ::"r"(0) : "memory");
}

/* Clean + invalidate the whole data cache by set/way (all levels up to LoC). */
static void dcache_clean_inv_all(void)
{
    uint32_t clidr;
    __asm__ volatile("mrc p15, 1, %0, c0, c0, 1" : "=r"(clidr));
    uint32_t loc = (clidr >> 24) & 7u;
    for (uint32_t level = 0; level < loc; level++) {
        uint32_t ctype = (clidr >> (level * 3u)) & 7u;
        if (ctype < 2) continue; /* no data cache at this level */
        uint32_t ccsidr;
        __asm__ volatile("mcr p15, 2, %0, c0, c0, 0\n isb" ::"r"(level << 1)); /* CSSELR */
        __asm__ volatile("mrc p15, 1, %0, c0, c0, 0" : "=r"(ccsidr));        /* CCSIDR */
        uint32_t line_shift = (ccsidr & 7u) + 4u;
        uint32_t ways = ((ccsidr >> 3) & 0x3FFu) + 1u;
        uint32_t sets = ((ccsidr >> 13) & 0x7FFFu) + 1u;
        uint32_t way_shift = ways > 1 ? (uint32_t)__builtin_clz(ways - 1u) : 0;
        for (uint32_t w = 0; w < ways; w++)
            for (uint32_t s = 0; s < sets; s++) {
                uint32_t v = (level << 1) | (s << line_shift) | (ways > 1 ? (w << way_shift) : 0);
                __asm__ volatile("mcr p15, 0, %0, c7, c14, 2" ::"r"(v) : "memory");
            }
    }
    __asm__ volatile("dsb\n isb" ::: "memory");
}

void mmu_init(void)
{
    uint32_t nc0 = (uint32_t)(uintptr_t)__nocache_start >> 20, nc1 = (uint32_t)(uintptr_t)__nocache_end >> 20;
    for (uint32_t i = 0; i < 4096; i++) {
        uint32_t base = i << 20;
        uint32_t attr;
        if (base >= RPI_PERIPH_BASE)
            attr = DEVICE;
        else if (i >= nc0 && i < nc1)
            attr = NORMAL_NC;
        else
            attr = NORMAL_WBWA;
        s_tt[i] = base | attr;
    }
    __asm__ volatile("dsb" ::: "memory");
    uint32_t ttbr = (uint32_t)(uintptr_t)s_tt | 0x4Au; /* inner/outer WBWA walks, shareable */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 2" ::"r"(0));           /* TTBCR: TTBR0 only */
    __asm__ volatile("mcr p15, 0, %0, c2, c0, 0" ::"r"(ttbr));        /* TTBR0 */
    __asm__ volatile("mcr p15, 0, %0, c3, c0, 0" ::"r"(0x55555555u)); /* DACR: client */
    __asm__ volatile("mcr p15, 0, %0, c7, c5, 0" ::"r"(0));           /* ICIALLU */
    tlb_flush();
    uint32_t sctlr;
    __asm__ volatile("mrc p15, 0, %0, c1, c0, 0" : "=r"(sctlr));
    sctlr |= (1u << 0) | (1u << 2) | (1u << 11) | (1u << 12); /* M, C, Z, I */
    sctlr &= ~((1u << 1) | (1u << 28) | (1u << 29));            /* no alignment fault, no TEX remap/AFE */
    __asm__ volatile("mcr p15, 0, %0, c1, c0, 0\n isb" ::"r"(sctlr) : "memory");
    s_on = true;
}

void mmu_set_uncached(uint32_t addr, uint32_t size)
{
    if (!s_on || !size) return;
    dcache_clean_inv_all();
    for (uint32_t i = addr >> 20; i <= (addr + size - 1u) >> 20 && i < 4096; i++)
        if ((i << 20) < RPI_PERIPH_BASE) s_tt[i] = (i << 20) | NORMAL_NC | SECT_XN;
    __asm__ volatile("dsb" ::: "memory");
    tlb_flush();
    dcache_clean_inv_all();
}
