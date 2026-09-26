/*
 * Quick-unlock PIN (PRODUCT_REQUIREMENTS F-DB-04).
 *
 * After a master-password unlock the user may set a PIN. T (the KDF output)
 * is then encrypted with a key derived from the device HMAC eFuse key and
 * the PIN, and kept in retained (RTC) memory, which is lost on power removal.
 * Five wrong PINs erase the blob. Requires a provisioned device key: without
 * it quick unlock is unavailable (it is not emulated in software).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_QU_MAX_ATTEMPTS 5
#define CP_QU_PIN_MIN 4
#define CP_QU_PIN_MAX 12

bool cp_qu_available(void);          /* device key provisioned */
bool cp_qu_armed(void);              /* blob present */
uint8_t cp_qu_attempts_left(void);
int cp_qu_arm(const char *pin, size_t len, const uint8_t T[32], uint64_t vault_generation);
/* On success fills T. Wrong PIN => CP_ERR_AUTH (blob erased after the last attempt). */
int cp_qu_unlock(const char *pin, size_t len, uint8_t T[32]);
void cp_qu_disarm(void);

#ifdef __cplusplus
}
#endif
