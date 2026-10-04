/*
 * PL011 UART0 on GPIO14 (TXD) / GPIO15 (RXD), 115200 8N1.
 * On Pi 3 / Zero 2 W add "dtoverlay=disable-bt" (or miniuart-bt) to config.txt so
 * the firmware does not hand the PL011 to Bluetooth; we remux the pins anyway.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>

#include "rpi.h"

#define UART_DR 0x201000u
#define UART_FR 0x201018u
#define UART_IBRD 0x201024u
#define UART_FBRD 0x201028u
#define UART_LCRH 0x20102Cu
#define UART_CR 0x201030u
#define UART_ICR 0x201044u
#define FR_TXFF (1u << 5)
#define FR_RXFE (1u << 4)
#define BAUD 115200u

void uart_init(void)
{
    mmio_w(UART_CR, 0);
    gpio_fsel(14, GPIO_ALT0);
    gpio_fsel(15, GPIO_ALT0);
    gpio_pull(14, GPIO_PULL_OFF);
    gpio_pull(15, GPIO_PULL_UP);
    uint32_t clk = 48000000u; /* firmware default init_uart_clock on current firmware */
    uint32_t v[2] = {MBOX_CLOCK_UART, 0};
    if (mbox_property(MBOX_TAG_GET_CLOCK_RATE, v, 1, 2) >= 8 && v[1] >= 1000000u) clk = v[1];
    /* divisor = clk / (16 * baud), as 16.6 fixed point */
    uint32_t div64 = (uint32_t)(((uint64_t)clk * 4u + BAUD / 2u) / BAUD);
    mmio_w(UART_ICR, 0x7FF);
    mmio_w(UART_IBRD, div64 >> 6);
    mmio_w(UART_FBRD, div64 & 0x3F);
    mmio_w(UART_LCRH, (3u << 5) | (1u << 4)); /* 8 bit, FIFO on */
    mmio_w(UART_CR, (1u << 0) | (1u << 8) | (1u << 9));
}

void uart_putc(char c)
{
    while (mmio_r(UART_FR) & FR_TXFF) {
    }
    mmio_w(UART_DR, (uint8_t)c);
}

void uart_write(const void *buf, size_t n)
{
    const uint8_t *p = (const uint8_t *)buf;
    for (size_t i = 0; i < n; i++) uart_putc((char)p[i]);
}

int uart_getc(void)
{
    if (mmio_r(UART_FR) & FR_RXFE) return -1;
    return (int)(mmio_r(UART_DR) & 0xFFu);
}

/* ----------------------------------------------------------------- log */

static bool s_log_on = true;

void rpi_log_enable(bool on)
{
    s_log_on = on;
}

void rpi_log(const char *fmt, ...)
{
    if (!s_log_on) return;
    char line[160];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n >= (int)sizeof(line)) n = (int)sizeof(line) - 1;
    for (int i = 0; i < n; i++) {
        if (line[i] == '\n') uart_putc('\r');
        uart_putc(line[i]);
    }
}
