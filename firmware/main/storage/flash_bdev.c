/*
 * cp_bdev_t over raw ESP partitions. With flash encryption enabled, the
 * partitions are flagged `encrypted`: writes are encrypted and reads decrypted
 * transparently by esp_partition_* (writes must be 16-byte aligned).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/platform.h"
#include "esp_partition.h"
#include "firmware.h"

typedef struct {
    const esp_partition_t *p;
    cp_bdev_t dev;
} fbd_t;

static fbd_t s_vault, s_staging;

static int fb_read(void *ctx, uint32_t off, void *buf, size_t n)
{
    return esp_partition_read(((fbd_t *)ctx)->p, off, buf, n) == ESP_OK ? CP_OK : CP_ERR_IO;
}

static int fb_write(void *ctx, uint32_t off, const void *buf, size_t n)
{
    return esp_partition_write(((fbd_t *)ctx)->p, off, buf, n) == ESP_OK ? CP_OK : CP_ERR_IO;
}

static int fb_erase(void *ctx, uint32_t off, size_t n)
{
    return esp_partition_erase_range(((fbd_t *)ctx)->p, off, n) == ESP_OK ? CP_OK : CP_ERR_IO;
}

static cp_bdev_t *open_part(fbd_t *f, const char *label)
{
    if (f->p) return &f->dev;
    f->p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, label);
    if (!f->p) return NULL;
    f->dev.read = fb_read;
    f->dev.write = fb_write;
    f->dev.erase = fb_erase;
    f->dev.size = f->p->size;
    f->dev.erase_size = f->p->erase_size;
    f->dev.ctx = f;
    return &f->dev;
}

cp_bdev_t *flash_bdev_get(const char *label)
{
    if (!strcmp(label, "vault")) return open_part(&s_vault, "vault");
    return open_part(&s_staging, "staging");
}
