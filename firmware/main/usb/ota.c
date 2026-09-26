/*
 * Firmware update sink (A/B OTA). esp_ota_end() validates the image; with
 * Secure Boot V2 enabled it also verifies the RSA-3072 signature, so unsigned
 * or foreign images are rejected before they can be selected for boot.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/platform.h"
#include "esp_ota_ops.h"
#include "firmware.h"

static esp_ota_handle_t s_h;
static const esp_partition_t *s_part;
static bool s_active;

int cp_plat_ota_begin(uint32_t size)
{
    s_part = esp_ota_get_next_update_partition(NULL);
    if (!s_part || size > s_part->size) return CP_ERR_LIMIT;
    if (esp_ota_begin(s_part, size, &s_h) != ESP_OK) return CP_ERR_IO;
    s_active = true;
    return CP_OK;
}

int cp_plat_ota_write(const uint8_t *buf, size_t n)
{
    if (!s_active) return CP_ERR_STATE;
    return esp_ota_write(s_h, buf, n) == ESP_OK ? CP_OK : CP_ERR_IO;
}

int cp_plat_ota_end(void)
{
    if (!s_active) return CP_ERR_STATE;
    s_active = false;
    esp_err_t e = esp_ota_end(s_h);
    return e == ESP_OK ? CP_OK : e == ESP_ERR_OTA_VALIDATE_FAILED ? CP_ERR_AUTH : CP_ERR_IO;
}

int cp_plat_ota_activate(void)
{
    return (s_part && esp_ota_set_boot_partition(s_part) == ESP_OK) ? CP_OK : CP_ERR_IO;
}

void cp_plat_ota_abort(void)
{
    if (s_active) esp_ota_abort(s_h);
    s_active = false;
}
