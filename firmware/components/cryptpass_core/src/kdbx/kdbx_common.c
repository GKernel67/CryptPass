/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include <string.h>

#include "cp/io.h"
#include "cp/secmem.h"
#include "kdbx_int.h"

const uint8_t CP_UUID_AES256[16] = {0x31, 0xc1, 0xf2, 0xe6, 0xbf, 0x71, 0x43, 0x50,
                                    0xbe, 0x58, 0x05, 0x21, 0x6a, 0xfc, 0x5a, 0xff};
const uint8_t CP_UUID_CHACHA20[16] = {0xd6, 0x03, 0x8a, 0x2b, 0x8b, 0x6f, 0x4c, 0xb5,
                                      0xa5, 0x24, 0x33, 0x9a, 0x31, 0xdb, 0xb5, 0x9a};
const uint8_t CP_UUID_TWOFISH[16] = {0xad, 0x68, 0xf2, 0x9f, 0x57, 0x6f, 0x4b, 0xb9,
                                     0xa3, 0x6a, 0xd4, 0x7a, 0xf9, 0x65, 0x34, 0x6c};
const uint8_t CP_UUID_KDF_AES[16] = {0xc9, 0xd9, 0xf3, 0x9a, 0x62, 0x8a, 0x44, 0x60,
                                     0xbf, 0x74, 0x0d, 0x08, 0xc1, 0x8a, 0x4f, 0xea};
const uint8_t CP_UUID_KDF_ARGON2D[16] = {0xef, 0x63, 0x6d, 0xdf, 0x8c, 0x29, 0x44, 0x4b,
                                         0x91, 0xf7, 0xa9, 0xa4, 0x03, 0xe3, 0x0a, 0x0c};
const uint8_t CP_UUID_KDF_ARGON2ID[16] = {0x9e, 0x29, 0x8b, 0x19, 0x56, 0xdb, 0x47, 0x73,
                                          0xb2, 0x3d, 0xfc, 0x3e, 0xc6, 0xf0, 0xa1, 0xe6};

/* VariantDictionary value types */
enum { VT_END = 0, VT_U32 = 0x04, VT_U64 = 0x05, VT_BOOL = 0x08, VT_I32 = 0x0C, VT_I64 = 0x0D, VT_STR = 0x18, VT_BYTES = 0x42 };

int cp_vardict_parse_kdf(const uint8_t *p, size_t n, cp_kdf_params_t *out)
{
    memset(out, 0, sizeof(*out));
    if (n < 2) return CP_ERR_FORMAT;
    uint16_t ver = cp_rd16(p);
    if ((ver & 0xFF00) > 0x0100) return CP_ERR_UNSUPPORTED;
    size_t o = 2;
    bool have_uuid = false, have_salt = false;
    for (;;) {
        if (o >= n) return CP_ERR_FORMAT;
        uint8_t t = p[o++];
        if (t == VT_END) break;
        if (o + 4 > n) return CP_ERR_FORMAT;
        uint32_t kl = cp_rd32(p + o);
        o += 4;
        if (kl > 64 || o + kl + 4 > n) return CP_ERR_FORMAT;
        const char *key = (const char *)p + o;
        o += kl;
        uint32_t vl = cp_rd32(p + o);
        o += 4;
        if (vl > n - o) return CP_ERR_FORMAT;
        const uint8_t *v = p + o;
        o += vl;
#define KEYIS(s) (kl == sizeof(s) - 1 && !memcmp(key, s, kl))
        if (KEYIS("$UUID")) {
            if (t != VT_BYTES || vl != 16) return CP_ERR_FORMAT;
            if (!memcmp(v, CP_UUID_KDF_AES, 16)) out->type = CP_KDF_AES;
            else if (!memcmp(v, CP_UUID_KDF_ARGON2D, 16)) out->type = CP_KDF_ARGON2D;
            else if (!memcmp(v, CP_UUID_KDF_ARGON2ID, 16)) out->type = CP_KDF_ARGON2ID;
            else return CP_ERR_UNSUPPORTED;
            have_uuid = true;
        } else if (KEYIS("S")) {
            if (t != VT_BYTES || vl < 8 || vl > 32) return CP_ERR_UNSUPPORTED;
            memcpy(out->salt, v, vl);
            out->salt_len = vl;
            have_salt = true;
        } else if (KEYIS("R")) {
            if (t != VT_U64 || vl != 8) return CP_ERR_FORMAT;
            out->aes_rounds = cp_rd64(v);
        } else if (KEYIS("M")) {
            if (t != VT_U64 || vl != 8) return CP_ERR_FORMAT;
            out->memory = cp_rd64(v);
        } else if (KEYIS("I")) {
            if (t != VT_U64 || vl != 8) return CP_ERR_FORMAT;
            out->iterations = cp_rd64(v);
        } else if (KEYIS("P")) {
            if (t != VT_U32 || vl != 4) return CP_ERR_FORMAT;
            out->parallelism = cp_rd32(v);
        } else if (KEYIS("V")) {
            if (t != VT_U32 || vl != 4) return CP_ERR_FORMAT;
            out->version = cp_rd32(v);
        } else if (KEYIS("K") || KEYIS("A")) {
            if (vl > 0) return CP_ERR_UNSUPPORTED; /* Argon2 secret key / associated data */
        }
#undef KEYIS
    }
    if (!have_uuid || !have_salt) return CP_ERR_FORMAT;
    if (out->type == CP_KDF_AES && out->salt_len != 32) return CP_ERR_FORMAT;
    return CP_OK;
}

static size_t vd_item(uint8_t *b, size_t o, uint8_t type, const char *key, const void *val, uint32_t vl)
{
    uint32_t kl = (uint32_t)strlen(key);
    b[o++] = type;
    cp_wr32(b + o, kl);
    o += 4;
    memcpy(b + o, key, kl);
    o += kl;
    cp_wr32(b + o, vl);
    o += 4;
    memcpy(b + o, val, vl);
    return o + vl;
}

int cp_vardict_write_kdf(const cp_kdf_params_t *k, uint8_t *b, size_t cap)
{
    if (cap < 256) return CP_ERR_ARG;
    size_t o = 0;
    cp_wr16(b, 0x0100);
    o = 2;
    uint8_t v8[8];
    uint8_t v4[4];
    const uint8_t *uuid = k->type == CP_KDF_AES       ? CP_UUID_KDF_AES
                          : k->type == CP_KDF_ARGON2D ? CP_UUID_KDF_ARGON2D
                          : k->type == CP_KDF_ARGON2ID ? CP_UUID_KDF_ARGON2ID
                                                       : NULL;
    if (!uuid) return CP_ERR_ARG;
    o = vd_item(b, o, VT_BYTES, "$UUID", uuid, 16);
    if (k->type == CP_KDF_AES) {
        cp_wr64(v8, k->aes_rounds);
        o = vd_item(b, o, VT_U64, "R", v8, 8);
        o = vd_item(b, o, VT_BYTES, "S", k->salt, 32);
    } else {
        cp_wr32(v4, k->parallelism);
        o = vd_item(b, o, VT_U32, "P", v4, 4);
        cp_wr64(v8, k->memory);
        o = vd_item(b, o, VT_U64, "M", v8, 8);
        o = vd_item(b, o, VT_BYTES, "S", k->salt, k->salt_len);
        cp_wr64(v8, k->iterations);
        o = vd_item(b, o, VT_U64, "I", v8, 8);
        cp_wr32(v4, k->version);
        o = vd_item(b, o, VT_U32, "V", v4, 4);
    }
    b[o++] = VT_END;
    return (int)o;
}

int cp_kdbx_keys(const uint8_t master_seed[32], const uint8_t T[32], uint8_t cipher_key[32], uint8_t hmac_base[64])
{
    static const uint8_t one = 0x01;
    CP_TRY(cp_sha256_multi(cipher_key, master_seed, 32, T, 32, NULL, 0));
    return cp_sha512_multi(hmac_base, master_seed, 32, T, 32, &one, 1);
}

int cp_kdbx_block_key(uint64_t index, const uint8_t hmac_base[64], uint8_t out[64])
{
    uint8_t idx[8];
    cp_wr64(idx, index);
    return cp_sha512_multi(out, idx, 8, hmac_base, 64, NULL, 0);
}

/* days from civil (Howard Hinnant), for ISO-8601 fallback parsing */
static int64_t days_from_civil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

static bool dig(const char *s, size_t n, int *out)
{
    int v = 0;
    for (size_t i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') return false;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return true;
}

int64_t cp_kdbx_parse_time(const char *s, size_t n, bool *ok)
{
    *ok = false;
    if (n == 12) { /* base64 of int64 LE seconds since 0001-01-01 */
        uint8_t b[9];
        size_t bl = 0;
        if (cp_b64_decode(s, n, b, sizeof(b), &bl) == CP_OK && bl == 8) {
            *ok = true;
            return (int64_t)cp_rd64(b) - CP_KDBX_EPOCH_OFFSET;
        }
    }
    /* ISO 8601: YYYY-MM-DDTHH:MM:SSZ */
    int Y, M, D, h, mi, se;
    if (n >= 19 && s[4] == '-' && s[7] == '-' && s[10] == 'T' && dig(s, 4, &Y) && dig(s + 5, 2, &M) &&
        dig(s + 8, 2, &D) && dig(s + 11, 2, &h) && dig(s + 14, 2, &mi) && dig(s + 17, 2, &se) && M >= 1 && M <= 12 &&
        D >= 1 && D <= 31) {
        *ok = true;
        return days_from_civil(Y, (unsigned)M, (unsigned)D) * 86400 + h * 3600 + mi * 60 + se;
    }
    return 0;
}

void cp_kdbx_format_time(int64_t unix_s, char out[16])
{
    uint8_t b[8];
    cp_wr64(b, (uint64_t)(unix_s + CP_KDBX_EPOCH_OFFSET));
    cp_b64_encode(b, 8, out);
}
