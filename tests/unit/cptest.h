/*
 * Minimal unit-test harness (no dependencies).
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int cpt_failures, cpt_checks;
#define CHECK(cond)                                                                   \
    do {                                                                              \
        cpt_checks++;                                                                 \
        if (!(cond)) {                                                                \
            cpt_failures++;                                                           \
            fprintf(stderr, "%s:%d: CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                             \
    } while (0)
#define CHECK_EQ(a, b)                                                                            \
    do {                                                                                          \
        long long _a = (long long)(a), _b = (long long)(b);                                       \
        cpt_checks++;                                                                             \
        if (_a != _b) {                                                                           \
            cpt_failures++;                                                                       \
            fprintf(stderr, "%s:%d: CHECK_EQ failed: %s=%lld %s=%lld\n", __FILE__, __LINE__, #a, _a, #b, _b); \
        }                                                                                         \
    } while (0)
#define CHECK_STR(a, b) CHECK(strcmp((a) ? (a) : "", (b) ? (b) : "") == 0)
#define RUN(fn)                                  \
    do {                                         \
        int _before = cpt_failures;              \
        fn();                                    \
        printf("%-40s %s\n", #fn, cpt_failures == _before ? "ok" : "FAIL"); \
    } while (0)
#define DONE()                                                                  \
    do {                                                                        \
        printf("%d checks, %d failures\n", cpt_checks, cpt_failures);           \
        return cpt_failures ? 1 : 0;                                            \
    } while (0)
