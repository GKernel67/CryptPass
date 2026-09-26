/*
 * Secure memory helpers.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Zeroise memory in a way the compiler cannot elide (mbedtls_platform_zeroize). */
void cp_memzero(void *p, size_t n);

/* Constant-time equality; returns true if equal. */
bool cp_ct_equal(const void *a, const void *b, size_t n);

/* Overwrite approximately `bytes` of the current task's unused stack below the
 * caller's frame, removing residue of secrets left by deeper calls. */
void cp_burn_stack(size_t bytes);

/* Allocate zeroed internal-RAM memory for secrets; freed memory is wiped. */
void *cp_secure_alloc(size_t n);
void cp_secure_free(void *p);
size_t cp_secure_live_allocations(void); /* leak check for tests */

/* Wipe and free a PSRAM allocation of known size. */
void cp_large_free_wipe(void *p, size_t n);

#ifdef __cplusplus
}
#endif
