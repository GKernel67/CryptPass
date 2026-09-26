/*
 * Password generator (CSPRNG-backed, rejection sampling — no modulo bias)
 * and heuristic strength estimator.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_PWGEN_MIN 8
#define CP_PWGEN_MAX 64

typedef struct {
    uint8_t length;
    bool upper, lower, digits, symbols;
    bool exclude_ambiguous;
} cp_pwgen_opts_t;

void cp_pwgen_defaults(cp_pwgen_opts_t *o);
/* out must hold length + 1 bytes. Every selected class appears at least once. */
int cp_pwgen_generate(const cp_pwgen_opts_t *o, char *out, size_t cap);
/* Size of the character pool for the options. */
int cp_pwgen_pool_size(const cp_pwgen_opts_t *o);
/* Entropy of generated passwords in bits (length * log2(pool), rounded down). */
int cp_pwgen_entropy_bits(const cp_pwgen_opts_t *o);

typedef enum { CP_STR_VERY_WEAK = 0, CP_STR_WEAK, CP_STR_REASONABLE, CP_STR_STRONG, CP_STR_VERY_STRONG } cp_strength_t;

/* Heuristic estimate (bits) for arbitrary passwords: character classes,
 * repeats, sequences, keyboard runs and a small common-password list.
 * It is an estimate only and is labelled as such in the UI. */
int cp_strength_bits(const char *pw, size_t len);
cp_strength_t cp_strength_rating(int bits);
const char *cp_strength_label(cp_strength_t s);

/* log2 approximation in 1/100 bits for integers (no libm dependency). */
uint32_t cp_log2_x100(uint32_t v);

#ifdef __cplusplus
}
#endif
