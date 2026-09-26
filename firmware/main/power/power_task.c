/*
 * Power task: fuel gauge, charger, USB-C current advertisement, temperatures.
 * Posts CP_EV_POWER every 5 s (or immediately on charger/gauge interrupts).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "board_pins.h"
#include "driver/gpio.h"
#include "esp_adc/adc_cali.h"
#include "esp_adc/adc_cali_scheme.h"
#include "esp_adc/adc_oneshot.h"
#include "firmware.h"
#include "freertos/task.h"

static SemaphoreHandle_t s_lock, s_wake;
static cp_power_info_t s_info;
static adc_oneshot_unit_handle_t s_adc;
static adc_cali_handle_t s_cali;

static void IRAM_ATTR pwr_isr(void *arg)
{
    BaseType_t hp = pdFALSE;
    xSemaphoreGiveFromISR(s_wake, &hp);
    if (hp) portYIELD_FROM_ISR();
}

static void adc_init(void)
{
    /* Entropy harvesting with the SAR ADC finished before this point (app_main). */
    adc_oneshot_unit_init_cfg_t u = {.unit_id = ADC_UNIT_1};
    if (adc_oneshot_new_unit(&u, &s_adc) != ESP_OK) return;
    adc_oneshot_chan_cfg_t c = {.atten = ADC_ATTEN_DB_12, .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_oneshot_config_channel(s_adc, ADC_CHANNEL_3, &c); /* GPIO4 CC1 */
    adc_oneshot_config_channel(s_adc, ADC_CHANNEL_4, &c); /* GPIO5 CC2 */
    adc_cali_curve_fitting_config_t cc = {.unit_id = ADC_UNIT_1, .atten = ADC_ATTEN_DB_12,
                                          .bitwidth = ADC_BITWIDTH_DEFAULT};
    adc_cali_create_scheme_curve_fitting(&cc, &s_cali);
}

static int read_mv(adc_channel_t ch)
{
    int raw = 0, mv = 0;
    if (!s_adc || adc_oneshot_read(s_adc, ch, &raw) != ESP_OK) return 0;
    if (s_cali && adc_cali_raw_to_voltage(s_cali, raw, &mv) == ESP_OK) return mv;
    return raw * 3100 / 4095;
}

/* USB Type-C current advertisement via the sink's Rd voltage (USB-C spec). */
uint16_t usbc_detect_current_ma(void)
{
    int v = read_mv(ADC_CHANNEL_3);
    int v2 = read_mv(ADC_CHANNEL_4);
    if (v2 > v) v = v2;
    if (v < 200) return 500; /* no CC termination seen (legacy cable) */
    if (v < 660) return 500;
    if (v < 1230) return 1500;
    return 3000;
}

void power_get(cp_power_info_t *out)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_info;
    xSemaphoreGive(s_lock);
}

static void power_task(void *arg)
{
    bool last_vbus = false;
    for (;;) {
        cp_power_info_t pi;
        memset(&pi, 0, sizeof(pi));
        pi.batt_temp_c10 = INT16_MIN;
        uint16_t mv = 0;
        uint8_t soc = 0;
        int16_t rate = 0;
        if (max17048_read(&mv, &soc, &rate) == ESP_OK) {
            pi.valid = true;
            pi.vbat_mv = mv;
            pi.soc_pct = soc;
            pi.rate_pct_per_h = rate;
        }
        bool vbus = false;
        cp_chg_state_t chg = CP_CHG_NONE;
        uint16_t bat_mv;
        int16_t ts;
        if (bq25895_status(&vbus, &chg, &bat_mv, &ts) == ESP_OK) {
            pi.usb_present = vbus;
            pi.chg = chg;
            pi.batt_temp_c10 = ts;
            if (!pi.valid) pi.vbat_mv = bat_mv;
            if (vbus && !last_vbus) bq25895_set_input_limit(usbc_detect_current_ma());
            pi.input_limit_ma = vbus ? usbc_detect_current_ma() : 0;
            if (pi.input_limit_ma > 2000) pi.input_limit_ma = 2000;
            last_vbus = vbus;
            bq25895_kick_watchdog();
        }
        pi.die_temp_c10 = thermal_die_c10();
        xSemaphoreTake(s_lock, portMAX_DELAY);
        s_info = pi;
        xSemaphoreGive(s_lock);
        cp_event_t e = {.type = CP_EV_POWER};
        fw_post_event(&e, 0);
        xSemaphoreTake(s_wake, pdMS_TO_TICKS(5000));
    }
}

void power_task_start(void)
{
    s_lock = xSemaphoreCreateMutex();
    s_wake = xSemaphoreCreateBinary();
    s_info.batt_temp_c10 = INT16_MIN;
    s_info.die_temp_c10 = INT16_MIN;
    adc_init();
    gpio_set_intr_type(PIN_CHG_INT_N, GPIO_INTR_NEGEDGE);
    gpio_set_intr_type(PIN_FG_ALRT_N, GPIO_INTR_NEGEDGE);
    gpio_install_isr_service(0); /* may already be installed */
    gpio_isr_handler_add(PIN_CHG_INT_N, pwr_isr, NULL);
    gpio_isr_handler_add(PIN_FG_ALRT_N, pwr_isr, NULL);
    xTaskCreatePinnedToCore(power_task, "power", 4096, NULL, 3, NULL, 0);
}
