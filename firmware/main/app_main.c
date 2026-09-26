/*
 * CryptPass firmware entry point (ESP32-S3, ESP-IDF v5.5.5).
 *
 * Tasks (docs/ARCHITECTURE.md §4): ui (owns the vault), worker (KDF/save/
 * import/export), input, power, usb. The vault is only touched by the UI task,
 * or by the worker while the UI is in its BUSY state.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"
#include "cp/ui.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_pm.h"
#include "esp_timer.h"
#include "firmware.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "cryptpass";
QueueHandle_t g_ui_queue;

bool fw_post_event(const cp_event_t *ev, TickType_t wait)
{
    return g_ui_queue && xQueueSend(g_ui_queue, ev, wait) == pdTRUE;
}

/* ------------------------------------------------------------------ worker */

typedef struct {
    cp_job_fn fn;
    void *arg;
    uint32_t id;
} job_t;
static QueueHandle_t s_jobs;

int cp_plat_submit_job(cp_job_fn fn, void *arg, uint32_t job_id)
{
    job_t j = {fn, arg, job_id};
    return xQueueSend(s_jobs, &j, 0) == pdTRUE ? CP_OK : CP_ERR_BUSY;
}

static void worker_task(void *p)
{
    job_t j;
    for (;;) {
        if (xQueueReceive(s_jobs, &j, portMAX_DELAY) != pdTRUE) continue;
        int rc = j.fn(j.arg);
        cp_burn_stack(12 * 1024); /* remove key material residue from this stack */
        cp_event_t e = {.type = CP_EV_JOB_DONE, .job_id = j.id, .rc = rc};
        fw_post_event(&e, portMAX_DELAY);
    }
}

void worker_start(void)
{
    s_jobs = xQueueCreate(2, sizeof(job_t));
    xTaskCreatePinnedToCore(worker_task, "worker", 24 * 1024, NULL, 4, NULL, 1);
}

/* ---------------------------------------------------------------------- UI */

static void tick_cb(void *arg)
{
    cp_event_t e = {.type = CP_EV_TICK};
    fw_post_event(&e, 0);
}

static void ui_task(void *p)
{
    cp_ui_init();
    cp_ui_set_kdf_target(CONFIG_CP_KDF_TARGET_MS);
    /* The UI came up: accept this firmware (otherwise the bootloader rolls back). */
    esp_ota_mark_app_valid_cancel_rollback();
    esp_timer_handle_t t;
    esp_timer_create_args_t ta = {.callback = tick_cb, .name = "ui_tick"};
    esp_timer_create(&ta, &t);
    esp_timer_start_periodic(t, 250 * 1000);
    cp_event_t ev;
    for (;;) {
        if (xQueueReceive(g_ui_queue, &ev, portMAX_DELAY) != pdTRUE) continue;
        cp_ui_handle_event(&ev);
        if (ev.type == CP_EV_USB_FRAME) usb_link_frame_done();
        cp_memzero(&ev, sizeof(ev));
    }
}

void app_main(void)
{
    /* 1. Entropy first: the SAR-ADC entropy source is only usable before the ADC driver starts. */
    security_harvest_entropy_early();
    board_gpio_early_init();

    /* 2. Persistent state and device key */
    ESP_ERROR_CHECK(kv_init());
    if (security_device_key_init() != ESP_OK) ESP_LOGE(TAG, "device key unavailable");

    /* 3. Peripherals (missing ones are tolerated on the P0 bench) */
    board_i2c_init();
    if (st7796_init() != ESP_OK) ESP_LOGE(TAG, "display init failed");
    tca8418_init();
    max17048_init();
    bq25895_init();
    thermal_init();

    /* 4. Power management: dynamic frequency scaling only (no auto light
     * sleep while the UI is active; locked idle uses deep sleep instead). */
    esp_pm_config_t pm = {.max_freq_mhz = 240, .min_freq_mhz = 80, .light_sleep_enable = false};
    esp_pm_configure(&pm);

    /* 5. Tasks */
    g_ui_queue = xQueueCreate(32, sizeof(cp_event_t));
    worker_start();
    usb_link_start();
    input_task_start();
    power_task_start();
    xTaskCreatePinnedToCore(ui_task, "ui", 16 * 1024, NULL, 5, NULL, 0);
    /* One-line security state for the factory station (contains no secrets). */
    cp_secinfo_t si;
    security_fill_info(&si);
    ESP_LOGW(TAG, "security: sb=%d fe=%s jtag=%s dl=%s devkey=%d nvsenc=%d secver=%u", si.secure_boot,
             si.flash_encryption ? (si.flash_enc_release ? "release" : "dev") : "off",
             si.jtag_disabled ? "off" : "ON", si.download_mode_secure ? "secure" : "OPEN", si.device_key_provisioned,
             si.nvs_encrypted, si.secure_version);
    ESP_LOGI(TAG, "CryptPass %s started", CP_FW_VERSION_STR);
}
