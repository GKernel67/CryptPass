/*
 * Entropy, device-binding HMAC key (eFuse), security status reporting.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "bootloader_random.h"
#include "cp/platform.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "esp_efuse.h"
#include "esp_efuse_table.h"
#include "esp_flash_encrypt.h"
#include "esp_hmac.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_secure_boot.h"
#include "firmware.h"
#include "sdkconfig.h"

static const char *TAG __attribute__((unused)) = "security";
static bool s_have_key;
static hmac_key_id_t s_key_id;

int cp_plat_entropy(uint8_t *buf, size_t n)
{
    esp_fill_random(buf, n);
    return CP_OK;
}

/* With Wi-Fi/BT off, the RNG is only a true RNG while the SAR ADC entropy
 * source is enabled (ESP-IDF "Random Number Generation" docs). Seed the DRBG
 * during that window, before any ADC driver is initialised. */
void security_harvest_entropy_early(void)
{
    bootloader_random_enable();
    cp_rng_init();
    uint8_t extra[64];
    for (int i = 0; i < 8; i++) {
        esp_fill_random(extra, sizeof(extra));
        cp_rng_mix(extra, sizeof(extra));
    }
    cp_memzero(extra, sizeof(extra));
    bootloader_random_disable();
}

/* eFuse key block allocation (docs/FACTORY_PROGRAMMING.md):
 *   KEY0+KEY1 flash encryption (XTS-AES-256), KEY2 secure boot digest,
 *   KEY3 NVS encryption HMAC key, KEY4 CryptPass device-binding HMAC key.
 * The device key is looked up by block, not by purpose: the NVS key also has
 * purpose HMAC_UP and must never be reused for vault binding. */
#define CP_DEVICE_KEY_BLOCK EFUSE_BLK_KEY4

static bool find_key(void)
{
    if (esp_efuse_get_key_purpose(CP_DEVICE_KEY_BLOCK) != ESP_EFUSE_KEY_PURPOSE_HMAC_UP) return false;
    s_key_id = (hmac_key_id_t)(HMAC_KEY0 + (CP_DEVICE_KEY_BLOCK - EFUSE_BLK_KEY0));
    return true;
}

esp_err_t security_device_key_init(void)
{
    s_have_key = find_key();
#if CONFIG_CP_DEVICE_KEY_PROVISION
    if (!s_have_key) {
        esp_efuse_block_t blk = CP_DEVICE_KEY_BLOCK;
        if (!esp_efuse_key_block_unused(blk)) {
            ESP_LOGE(TAG, "eFuse KEY4 is already used for another purpose");
            return ESP_ERR_INVALID_STATE;
        }
        uint8_t key[32];
        bootloader_random_enable();
        esp_fill_random(key, sizeof(key));
        bootloader_random_disable();
        /* HMAC_UP keys are read-protected automatically: software can only use them via the HMAC peripheral. */
        esp_err_t e = esp_efuse_write_key(blk, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, key, sizeof(key));
        cp_memzero(key, sizeof(key));
        if (e != ESP_OK) {
            ESP_LOGE(TAG, "device key provisioning failed: %s", esp_err_to_name(e));
            return e;
        }
        s_have_key = find_key();
        ESP_LOGW(TAG, "device key provisioned");
    }
#endif
    return ESP_OK;
}

int cp_plat_device_hmac(const uint8_t *msg, size_t len, uint8_t out[32])
{
    if (!s_have_key) return CP_ERR_NOT_PROVISIONED;
    return esp_hmac_calculate(s_key_id, msg, len, out) == ESP_OK ? CP_OK : CP_ERR_CRYPTO;
}

int cp_plat_provision_device_key(void)
{
#if CONFIG_CP_DEVICE_KEY_PROVISION
    return security_device_key_init() == ESP_OK ? CP_OK : CP_ERR_IO;
#else
    return CP_ERR_UNSUPPORTED;
#endif
}

void security_fill_info(cp_secinfo_t *o)
{
    memset(o, 0, sizeof(*o));
    o->secure_boot = esp_secure_boot_enabled();
    o->flash_encryption = esp_flash_encryption_enabled();
    o->flash_enc_release = esp_get_flash_encryption_mode() == ESP_FLASH_ENC_MODE_RELEASE;
    o->jtag_disabled = esp_efuse_read_field_bit(ESP_EFUSE_DIS_PAD_JTAG) && esp_efuse_read_field_bit(ESP_EFUSE_DIS_USB_JTAG);
    o->download_mode_secure =
        esp_efuse_read_field_bit(ESP_EFUSE_ENABLE_SECURITY_DOWNLOAD) || esp_efuse_read_field_bit(ESP_EFUSE_DIS_DOWNLOAD_MODE);
    o->device_key_provisioned = s_have_key;
#if CONFIG_NVS_ENCRYPTION
    o->nvs_encrypted = true;
#endif
    o->secure_version = (uint16_t)esp_efuse_read_secure_version();
    strncpy(o->chip, "ESP32-S3", sizeof(o->chip) - 1);
}
