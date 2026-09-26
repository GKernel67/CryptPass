/*
 * Persistent settings / lockout counter in NVS. In production NVS is encrypted
 * (HMAC-based NVS encryption, sdkconfig.defaults.production). nvs_commit() is
 * called on every write so the lockout counter is durable before the KDF runs.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/platform.h"
#include "firmware.h"
#include "nvs.h"
#include "nvs_flash.h"

static nvs_handle_t s_h;

esp_err_t kv_init(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        /* Only settings live here; the vault is in its own partition. */
        nvs_flash_erase();
        e = nvs_flash_init();
    }
    if (e == ESP_OK) e = nvs_open("cryptpass", NVS_READWRITE, &s_h);
    return e;
}

int cp_kv_get_u32(const char *key, uint32_t *val)
{
    esp_err_t e = nvs_get_u32(s_h, key, val);
    return e == ESP_OK ? CP_OK : e == ESP_ERR_NVS_NOT_FOUND ? CP_ERR_NOT_FOUND : CP_ERR_IO;
}

int cp_kv_set_u32(const char *key, uint32_t val)
{
    if (nvs_set_u32(s_h, key, val) != ESP_OK) return CP_ERR_IO;
    return nvs_commit(s_h) == ESP_OK ? CP_OK : CP_ERR_IO;
}

int cp_kv_get_blob(const char *key, void *buf, size_t *len)
{
    esp_err_t e = nvs_get_blob(s_h, key, buf, len);
    return e == ESP_OK ? CP_OK : e == ESP_ERR_NVS_NOT_FOUND ? CP_ERR_NOT_FOUND : CP_ERR_IO;
}

int cp_kv_set_blob(const char *key, const void *buf, size_t len)
{
    if (nvs_set_blob(s_h, key, buf, len) != ESP_OK) return CP_ERR_IO;
    return nvs_commit(s_h) == ESP_OK ? CP_OK : CP_ERR_IO;
}

int cp_kv_erase(const char *key)
{
    esp_err_t e = nvs_erase_key(s_h, key);
    if (e != ESP_OK && e != ESP_ERR_NVS_NOT_FOUND) return CP_ERR_IO;
    return nvs_commit(s_h) == ESP_OK ? CP_OK : CP_ERR_IO;
}
