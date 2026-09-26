/*
 * USB-Serial-JTAG CDC transport for the transfer protocol.
 * When USB mode is off (default) every received byte is drained and dropped.
 * At most one frame is in flight to the UI (simple flow control).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/secmem.h"
#include "cp/xfer.h"
#include "driver/usb_serial_jtag.h"
#include "firmware.h"
#include "freertos/task.h"

static volatile bool s_enabled;
static SemaphoreHandle_t s_frame_done;
static cp_xfer_parser_t s_parser;
static cp_xfer_frame_t s_frame; /* handed to the UI task */

void usb_link_set_enabled(bool en)
{
    s_enabled = en;
    if (!en) cp_xfer_parser_init(&s_parser);
}

void usb_link_frame_done(void)
{
    xSemaphoreGive(s_frame_done);
}

int usb_link_write(const uint8_t *buf, size_t n)
{
    size_t off = 0;
    int stalls = 0;
    while (off < n) {
        int w = usb_serial_jtag_write_bytes(buf + off, n - off, pdMS_TO_TICKS(200));
        if (w <= 0) {
            if (++stalls > 25) return CP_ERR_IO; /* host not reading for ~5 s */
            continue;
        }
        off += (size_t)w;
        stalls = 0;
    }
    return CP_OK;
}

static void usb_task(void *arg)
{
    static uint8_t buf[512];
    for (;;) {
        int n = usb_serial_jtag_read_bytes(buf, sizeof(buf), pdMS_TO_TICKS(50));
        if (n <= 0) continue;
        if (!s_enabled) {
            cp_memzero(buf, (size_t)n);
            continue;
        }
        for (int i = 0; i < n; i++) {
            if (!cp_xfer_parse_byte(&s_parser, buf[i])) continue;
            memcpy(&s_frame, &s_parser.f, sizeof(s_frame));
            cp_event_t e = {.type = CP_EV_USB_FRAME, .frame = &s_frame};
            if (fw_post_event(&e, pdMS_TO_TICKS(1000))) xSemaphoreTake(s_frame_done, portMAX_DELAY);
        }
        cp_memzero(buf, (size_t)n);
    }
}

void usb_link_start(void)
{
    s_frame_done = xSemaphoreCreateBinary();
    cp_xfer_parser_init(&s_parser);
    usb_serial_jtag_driver_config_t cfg = {.rx_buffer_size = 4096, .tx_buffer_size = 4096};
    if (usb_serial_jtag_driver_install(&cfg) != ESP_OK) return;
    xTaskCreatePinnedToCore(usb_task, "usb", 4096, NULL, 4, NULL, 0);
}
