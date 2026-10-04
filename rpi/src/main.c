/*
 * CryptPass for Raspberry Pi — bare-metal "OS": boot, drivers, event loop.
 *
 * A single core runs a cooperative loop (no interrupts):
 *   serial terminal / keypad -> key events -> cp_ui_handle_event()
 *   250 ms tick, 5 s power poll, serial transfer link frames
 *   worker jobs (KDF, save, import, export) run after the UI has drawn its
 *   "busy" screen, then complete with CP_EV_JOB_DONE — the same contract as
 *   the ESP32 worker task.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"
#include "cp/ui.h"
#include "cp/xfer.h"
#include "rpi.h"

#ifndef RPI_KDF_TARGET_MS
#define RPI_KDF_TARGET_MS 1500
#endif

void syscalls_set_heap_end(uintptr_t end);
void rpi_power_init(void);

/* ------------------------------------------------------------ event queue */

#define QLEN 64
static cp_event_t s_q[QLEN];
static unsigned s_qh, s_qt;

static void post(const cp_event_t *e)
{
    unsigned n = (s_qt + 1u) % QLEN;
    if (n == s_qh) return; /* full: drop (the UI ignores floods anyway) */
    s_q[s_qt] = *e;
    s_qt = n;
}

void rpi_post_key(uint8_t code, uint32_t ch, bool repeat)
{
    cp_event_t e = {.type = CP_EV_KEY};
    e.key.code = code;
    e.key.ch = ch;
    e.key.repeat = repeat;
    post(&e);
}

/* ------------------------------------------------------------------- jobs */

static struct {
    cp_job_fn fn;
    void *arg;
    uint32_t id;
    bool pending;
} s_job;

int cp_plat_submit_job(cp_job_fn fn, void *arg, uint32_t job_id)
{
    if (s_job.pending) return CP_ERR_BUSY;
    s_job.fn = fn;
    s_job.arg = arg;
    s_job.id = job_id;
    s_job.pending = true;
    return CP_OK;
}

/* --------------------------------------------------------- serial input */

#define RX_RING 4096
static uint8_t s_rx[RX_RING];
static unsigned s_rxh, s_rxt;

static void uart_drain(void)
{
    int c;
    while ((c = uart_getc()) >= 0) {
        unsigned n = (s_rxt + 1u) % RX_RING;
        if (n == s_rxh) break; /* ring full: leave the rest in the UART FIFO */
        s_rx[s_rxt] = (uint8_t)c;
        s_rxt = n;
    }
}

/* Long computations (AES-KDF) call this: keep serial bytes from overflowing the 16-byte FIFO. */
void cp_plat_yield(void)
{
    uart_drain();
}

/* ------------------------------------------------- serial transfer link */
/* With "USB transfer" enabled in the UI, the serial line carries the CryptPass
 * transfer frames (tools/cryptpass_cli.py). Bytes outside a frame still act
 * as terminal keys, except 'C' (it may start a frame). */

static bool s_link;
static cp_xfer_parser_t s_parser;
static uint32_t s_link_last_byte;

void cp_plat_usb_mode(bool enabled)
{
    if (enabled == s_link) return;
    if (enabled) rpi_log("link: serial transfer mode on (console log paused)\n");
    s_link = enabled;
    cp_xfer_parser_init(&s_parser);
    rpi_log_enable(!enabled);
    if (!enabled) rpi_log("link: serial transfer mode off\n");
}

int cp_plat_usb_write(const uint8_t *buf, size_t n)
{
    if (!s_link) return CP_ERR_STATE;
    uart_write(buf, n);
    return CP_OK;
}

bool rpi_serial_link_active(void)
{
    return s_link;
}

static void dispatch(const cp_event_t *e);

void rpi_serial_link_byte(uint8_t b)
{
    uint32_t now = cp_plat_millis();
    if (s_parser.state != 0 && now - s_link_last_byte > 1000u) cp_xfer_parser_init(&s_parser); /* stale partial frame */
    s_link_last_byte = now;
    if (s_parser.state == 0 && b != 'C') {
        term_input_byte(b, now);
        return;
    }
    if (cp_xfer_parse_byte(&s_parser, b) == 1) {
        cp_event_t e = {.type = CP_EV_USB_FRAME, .frame = &s_parser.f};
        dispatch(&e);
        cp_memzero(&s_parser.f, sizeof(s_parser.f));
    }
}

/* -------------------------------------------------------------- dispatch */

static char s_last_screen[32];

static void report_screen(void)
{
    /* Screen changes go to the console (for the serial user and the QEMU tests).
     * Only the screen's name is printed — never field contents. */
    const char *name = cp_ui_screen_name();
    if (strncmp(name, s_last_screen, sizeof(s_last_screen) - 1)) {
        snprintf(s_last_screen, sizeof(s_last_screen), "%s", name);
        /* Also printed in transfer mode: screen names are lower-case, so the
         * line can never contain the 'C' 'P' frame header. */
        char line[48];
        int n = snprintf(line, sizeof(line), "[ui] screen=%s\r\n", name);
        if (n > 0) uart_write(line, (size_t)(n < (int)sizeof(line) ? n : (int)sizeof(line) - 1));
    }
}

static void dispatch(const cp_event_t *e)
{
    cp_ui_handle_event(e);
    report_screen();
    /* A job submitted by this event runs now: its busy screen is already on the display. */
    while (s_job.pending) {
        cp_job_fn fn = s_job.fn;
        void *arg = s_job.arg;
        uint32_t id = s_job.id;
        uint32_t t0 = cp_plat_millis();
        int rc = fn(arg);
        s_job.pending = false;
        cp_burn_stack(16 * 1024); /* key material residue on the stack */
        rpi_log("[job] id=%lu rc=%d %lums\n", (unsigned long)id, rc, (unsigned long)(cp_plat_millis() - t0));
        cp_event_t d = {.type = CP_EV_JOB_DONE, .job_id = id, .rc = rc};
        cp_ui_handle_event(&d);
        report_screen();
    }
}

/* -------------------------------------------------------------- exceptions */

void rpi_fatal_exception(uint32_t kind, uint32_t lr, uint32_t spsr)
{
    static const char *const names[] = {"reset", "undefined instruction", "SVC", "prefetch abort",
                                        "data abort", "?", "IRQ", "FIQ"};
    uint32_t dfsr, dfar, ifsr, ifar;
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 0" : "=r"(dfsr));
    __asm__ volatile("mrc p15, 0, %0, c6, c0, 0" : "=r"(dfar));
    __asm__ volatile("mrc p15, 0, %0, c5, c0, 1" : "=r"(ifsr));
    __asm__ volatile("mrc p15, 0, %0, c6, c0, 2" : "=r"(ifar));
    rpi_log_enable(true);
    rpi_log("\nFATAL: %s at lr=%08lx spsr=%08lx dfsr=%08lx dfar=%08lx ifsr=%08lx ifar=%08lx\n",
            names[kind & 7u], (unsigned long)lr, (unsigned long)spsr, (unsigned long)dfsr, (unsigned long)dfar,
            (unsigned long)ifsr, (unsigned long)ifar);
    /* Do not leave secrets on screen or in RAM longer than necessary. */
    memset(cp_plat_framebuffer(), 0, CP_LCD_W * CP_LCD_H * 2);
    fb_blank(true);
    for (;;) __asm__ volatile("wfe");
}

/* ------------------------------------------------------------------- boot */

static void heap_limit(void)
{
    uint32_t m[2] = {0, 0};
    uint32_t end = 0x1F000000u;
    if (mbox_property(MBOX_TAG_GET_ARM_MEMORY, m, 0, 2) >= 8 && m[1] >= 0x04000000u) end = m[0] + m[1];
    end -= 0x100000u; /* margin */
    syscalls_set_heap_end(end);
    rpi_log("mem: ARM RAM %lu MiB\n", (unsigned long)((end + 0x100000u) >> 20));
}

void rpi_main(void)
{
    mmu_init();
    uart_init();
    rpi_log("\nCryptPass for Raspberry Pi (bare metal) - %s\n", cp_plat_build_info());
    heap_limit();
    hwrng_init();
    if (!fb_init(CP_LCD_W, CP_LCD_H)) rpi_log("display: frame buffer allocation failed (no display?)\n");
    else rpi_log("display: %dx%d RGB565 frame buffer\n", CP_LCD_W, CP_LCD_H);
    if (storage_init()) rpi_log("storage: %s - vault unavailable\n", storage_status());
    i2c_init(100000);
    if (keypad_init())
        rpi_log("keypad: TCA8418 found\n");
    else
        rpi_log("keypad: not found (use the serial terminal)\n");
    rpi_power_init();
    cp_secinfo_t si;
    cp_plat_security_info(&si);
    rpi_log("board: %s\n", si.chip);

    cp_ui_init();
    cp_ui_set_kdf_target(RPI_KDF_TARGET_MS);
    report_screen();
    rpi_log("ready\n");

    uint32_t next_tick = cp_plat_millis() + 250u, next_power = cp_plat_millis() + 5000u;
    for (;;) {
        uint32_t now = cp_plat_millis();
        uart_drain();
        while (s_rxh != s_rxt) {
            uint8_t b = s_rx[s_rxh];
            s_rxh = (s_rxh + 1u) % RX_RING;
            if (s_link)
                rpi_serial_link_byte(b);
            else
                term_input_byte(b, now);
        }
        term_input_poll(now);
        keypad_poll(now);
        while (s_qh != s_qt) {
            cp_event_t e = s_q[s_qh];
            s_qh = (s_qh + 1u) % QLEN;
            dispatch(&e);
            cp_memzero(&e, sizeof(e));
        }
        if ((int32_t)(now - next_tick) >= 0) {
            next_tick = now + 250u;
            cp_event_t e = {.type = CP_EV_TICK};
            dispatch(&e);
        }
        if ((int32_t)(now - next_power) >= 0) {
            next_power = now + 5000u;
            cp_event_t e = {.type = CP_EV_POWER};
            dispatch(&e);
        }
    }
}
