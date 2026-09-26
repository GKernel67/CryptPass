/*
 * Bump allocator for vault strings/records in PSRAM. Everything is wiped when
 * the arena is released (lock). Individual frees zero the memory and count it
 * as garbage; cp_db_compact() rebuilds when garbage grows.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cp_arena_block {
    struct cp_arena_block *next;
    size_t cap;
    size_t used;
    uint8_t data[];
} cp_arena_block_t;

typedef struct {
    cp_arena_block_t *head;
    size_t total;    /* bytes reserved in blocks */
    size_t used;     /* bytes handed out */
    size_t garbage;  /* bytes released */
    size_t limit;    /* max total */
} cp_arena_t;

void cp_arena_init(cp_arena_t *a, size_t limit);
void *cp_arena_alloc(cp_arena_t *a, size_t n);                     /* zeroed, 8-aligned */
char *cp_arena_strndup(cp_arena_t *a, const char *s, size_t n);    /* NUL-terminated */
char *cp_arena_strdup(cp_arena_t *a, const char *s);
void cp_arena_release(cp_arena_t *a, void *p, size_t n);           /* zero + garbage count */
void cp_arena_release_str(cp_arena_t *a, char *s);
void cp_arena_wipe(cp_arena_t *a);                                 /* zero + free all */

#ifdef __cplusplus
}
#endif
