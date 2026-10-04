/*
 * mbedTLS 3.6 configuration for the bare-metal Raspberry Pi build: only the
 * primitives the CryptPass core uses (same set as on the ESP32-S3).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#define MBEDTLS_HAVE_ASM
#define MBEDTLS_NO_PLATFORM_ENTROPY      /* entropy comes from cp_plat_entropy (BCM283x RNG) */
#define MBEDTLS_PLATFORM_C

#define MBEDTLS_AES_C
#define MBEDTLS_CIPHER_C
#define MBEDTLS_CIPHER_MODE_CBC
#define MBEDTLS_GCM_C
#define MBEDTLS_CHACHA20_C
#define MBEDTLS_SHA224_C
#define MBEDTLS_SHA256_C
#define MBEDTLS_SHA384_C
#define MBEDTLS_SHA512_C
#define MBEDTLS_MD_C
#define MBEDTLS_HKDF_C
#define MBEDTLS_CTR_DRBG_C
