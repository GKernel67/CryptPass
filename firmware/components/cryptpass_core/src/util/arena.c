/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/arena.h"

#include <string.h>

#include "cp/platform.h"
#include "cp/secmem.h"

#define ARENA_BLOCK (64u * 1024u)

void cp_arena_init(cp_arena_t *a, size_t limit)
{
    memset(a, 0, sizeof(*a));
    a->limit = limit;
}

void *cp_arena_alloc(cp_arena_t *a, size_t n)
{
    if (n == 0) n = 1;
    size_t need = (n + 7u) & ~(size_t)7u;
    if (need < n) return NULL; /* overflow */
    cp_arena_block_t *b = a->head;
    if (!b || b->cap - b->used < need) {
        size_t cap = need > ARENA_BLOCK ? need : ARENA_BLOCK;
        if (a->total + cap > a->limit) return NULL;
        b = (cp_arena_block_t *)cp_plat_alloc_large(sizeof(cp_arena_block_t) + cap);
        if (!b) return NULL;
        memset(b, 0, sizeof(cp_arena_block_t) + cap);
        b->cap = cap;
        b->used = 0;
        b->next = a->head;
        a->head = b;
        a->total += cap;
    }
    void *p = b->data + b->used;
    b->used += need;
    a->used += need;
    return p;
}

char *cp_arena_strndup(cp_arena_t *a, const char *s, size_t n)
{
    char *d = (char *)cp_arena_alloc(a, n + 1);
    if (!d) return NULL;
    if (n) memcpy(d, s, n);
    d[n] = 0;
    return d;
}

char *cp_arena_strdup(cp_arena_t *a, const char *s)
{
    return cp_arena_strndup(a, s ? s : "", s ? strlen(s) : 0);
}

void cp_arena_release(cp_arena_t *a, void *p, size_t n)
{
    if (!p) return;
    cp_memzero(p, n);
    a->garbage += (n + 7u) & ~(size_t)7u;
}

void cp_arena_release_str(cp_arena_t *a, char *s)
{
    if (!s) return;
    cp_arena_release(a, s, strlen(s) + 1);
}

void cp_arena_wipe(cp_arena_t *a)
{
    cp_arena_block_t *b = a->head;
    while (b) {
        cp_arena_block_t *n = b->next;
        cp_memzero(b->data, b->cap);
        cp_plat_free_large(b);
        b = n;
    }
    size_t lim = a->limit;
    memset(a, 0, sizeof(*a));
    a->limit = lim;
}
