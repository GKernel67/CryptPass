/*
 * CryptPass bare-metal Raspberry Pi platform: internal driver interfaces.
 * Target: BCM2836/BCM2837 (Pi 2B, Pi 3B/3B+, Zero 2 W, CM3) in 32-bit mode.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef RPI_PERIPH_BASE
#define RPI_PERIPH_BASE 0x3F000000u /* BCM2836/7 ARM physical address of the peripherals */
#endif
#define RPI_LOCAL_BASE 0x40000000u  /* BCM2836/7 ARM-local peripherals (1 MiB) */

/* ---- MMIO ---- */
static inline void mmio_w(uint32_t off, uint32_t v)
{
    *(volatile uint32_t *)(uintptr_t)(RPI_PERIPH_BASE + off) = v;
}
static inline uint32_t mmio_r(uint32_t off)
{
    return *(volatile uint32_t *)(uintptr_t)(RPI_PERIPH_BASE + off);
}
static inline void dmb(void)
{
    __asm__ volatile("dmb" ::: "memory");
}
static inline void dsb(void)
{
    __asm__ volatile("dsb" ::: "memory");
}

/* ---- system timer (1 MHz free-running) ---- */
uint64_t timer_us(void);
void delay_us(uint32_t us);
static inline void delay_ms(uint32_t ms)
{
    delay_us(ms * 1000u);
}

/* ---- GPIO ---- */
enum { GPIO_IN = 0, GPIO_OUT = 1, GPIO_ALT0 = 4, GPIO_ALT1 = 5, GPIO_ALT2 = 6, GPIO_ALT3 = 7, GPIO_ALT4 = 3, GPIO_ALT5 = 2 };
enum { GPIO_PULL_OFF = 0, GPIO_PULL_DOWN = 1, GPIO_PULL_UP = 2 };
void gpio_fsel(unsigned pin, unsigned fn);
void gpio_pull(unsigned pin, unsigned pull);
void gpio_write(unsigned pin, bool high);
bool gpio_read(unsigned pin);

/* ---- PL011 UART (GPIO14/15, 115200 8N1) ---- */
void uart_init(void);
void uart_putc(char c);
void uart_write(const void *buf, size_t n);
int uart_getc(void); /* -1 if no byte is waiting */

/* ---- console log (UART). Suppressed while the serial link carries transfer frames. ---- */
void rpi_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void rpi_log_enable(bool on);

/* ---- VideoCore mailbox property interface ---- */
#define MBOX_TAG_GET_BOARD_REV 0x00010002u
#define MBOX_TAG_GET_BOARD_SERIAL 0x00010004u
#define MBOX_TAG_GET_ARM_MEMORY 0x00010005u
#define MBOX_TAG_GET_CLOCK_RATE 0x00030002u
#define MBOX_TAG_GET_TEMPERATURE 0x00030006u
#define MBOX_TAG_BLANK_SCREEN 0x00040002u
#define MBOX_TAG_SET_GPIO_STATE 0x00038041u
#define MBOX_CLOCK_EMMC 1u
#define MBOX_CLOCK_UART 2u
/* One request/response tag; value buffer is in/out (words). Returns response length or -1. */
int mbox_property(uint32_t tag, uint32_t *val, uint32_t req_words, uint32_t buf_words);
/* Raw property call: buf is a complete property message (must lie in the .nocache section). */
bool mbox_call(volatile uint32_t *buf);
volatile uint32_t *mbox_buffer(void); /* 1 KiB scratch message buffer in .nocache */

/* ---- MMU / caches ---- */
void mmu_init(void);
void mmu_set_uncached(uint32_t addr, uint32_t size); /* GPU-shared memory (frame buffer) */

/* ---- frame buffer (HDMI / DSI through the GPU) ---- */
bool fb_init(int w, int h);
void fb_flush(const uint16_t *src, int x, int y, int w, int h, uint8_t brightness_pct);
void fb_blank(bool blank);
bool fb_ready(void);

/* ---- hardware RNG ---- */
void hwrng_init(void);
bool hwrng_read(uint32_t *out); /* false on timeout */

/* ---- SD card (Arasan SDHCI "EMMC" controller) ---- */
int sd_init(void);
int sd_read(uint32_t lba, uint32_t count, void *buf);
int sd_write(uint32_t lba, uint32_t count, const void *buf); /* buf NULL: write 0xFF blocks */
uint32_t sd_blocks_hint(void);

/* ---- persistent storage on the SD data partition (MBR type 0xDA) ---- */
int storage_init(void);
const char *storage_status(void);

/* ---- BSC1 I2C master (GPIO2 SDA / GPIO3 SCL) ---- */
void i2c_init(uint32_t hz);
int i2c_write(uint8_t addr, const uint8_t *buf, size_t n);
int i2c_write_read(uint8_t addr, const uint8_t *w, size_t wn, uint8_t *r, size_t rn);

/* ---- input sources (feed cp_event_t keys into the main loop) ---- */
struct cp_key;
typedef void (*key_sink_t)(const void *cp_key);
void term_input_byte(uint8_t b, uint32_t now_ms); /* ANSI terminal decoder */
void term_input_poll(uint32_t now_ms);            /* ESC timeout */
bool keypad_init(void);                           /* TCA8418 on I2C; false if absent */
void keypad_poll(uint32_t now_ms);
bool gauge_init(void);                            /* MAX17048 fuel gauge; false if absent */
bool gauge_read(uint16_t *mv, uint8_t *soc, int16_t *rate);

/* ---- main loop glue ---- */
void rpi_post_key(uint8_t code, uint32_t ch, bool repeat);
bool rpi_serial_link_active(void);
void rpi_serial_link_byte(uint8_t b);
