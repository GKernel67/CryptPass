/*
 * ESP32-S3 internal temperature sensor (die temperature).
 * SPDX-License-Identifier: Apache-2.0
 */
#include "driver/temperature_sensor.h"
#include "firmware.h"

static temperature_sensor_handle_t s_ts;

esp_err_t thermal_init(void)
{
    temperature_sensor_config_t c = TEMPERATURE_SENSOR_CONFIG_DEFAULT(-10, 80);
    esp_err_t e = temperature_sensor_install(&c, &s_ts);
    if (e == ESP_OK) e = temperature_sensor_enable(s_ts);
    return e;
}

int16_t thermal_die_c10(void)
{
    float t;
    if (!s_ts || temperature_sensor_get_celsius(s_ts, &t) != ESP_OK) return INT16_MIN;
    return (int16_t)(t * 10.0f);
}
