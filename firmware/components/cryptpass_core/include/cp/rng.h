/*
 * Cryptographically secure RNG: mbedTLS CTR-DRBG (AES-256) seeded and
 * periodically reseeded from the platform hardware entropy source.
 * Never use rand() for anything in this project. (security_grep: allow)
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

int cp_rng_init(void);                          /* idempotent */
int cp_rng_bytes(void *buf, size_t n);          /* CP_OK or error; never returns weak data */
/* Uniform integer in [0, bound) without modulo bias (rejection sampling). */
int cp_rng_uniform(uint32_t bound, uint32_t *out);
/* Mix additional (low-quality, non-secret-critical) entropy, e.g. key timing. */
void cp_rng_mix(const void *data, size_t n);
void cp_rng_shutdown(void);

#ifdef __cplusplus
}
#endif
