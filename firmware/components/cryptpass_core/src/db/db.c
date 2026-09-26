/*
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/db.h"

#include <ctype.h>
#include <string.h>

#include "cp/crypto.h"
#include "cp/platform.h"
#include "cp/rng.h"
#include "cp/secmem.h"

#define S(x) ((x) ? (x) : "")

/* ------------------------------------------------------------ utilities */

int cp_uuid_random(uint8_t out[16])
{
    CP_TRY(cp_rng_bytes(out, 16));
    out[6] = (uint8_t)((out[6] & 0x0F) | 0x40); /* RFC 4122 v4 */
    out[8] = (uint8_t)((out[8] & 0x3F) | 0x80);
    return CP_OK;
}

bool cp_uuid_is_zero(const uint8_t u[16])
{
    uint8_t acc = 0;
    for (int i = 0; i < 16; i++) acc |= u[i];
    return acc == 0;
}

static int64_t now(void)
{
    return cp_plat_unix_time();
}

static void times_init(cp_times_t *t)
{
    int64_t n = now();
    t->created = t->modified = t->accessed = t->loc_changed = n;
    t->expiry = n;
    t->expires = false;
    t->usage = 0;
}

void cp_db_touch(cp_db_t *db, cp_times_t *t)
{
    t->modified = t->accessed = now();
    db->dirty = true;
}

/* Grow an array of fixed-size records; old storage is wiped before free. */
static int grow(void **arr, uint32_t *cap, uint32_t need, size_t rec, uint32_t limit)
{
    if (need <= *cap) return CP_OK;
    if (need > limit) return CP_ERR_LIMIT;
    uint32_t ncap = *cap ? *cap * 2 : 32;
    while (ncap < need) ncap *= 2;
    if (ncap > limit) ncap = limit;
    void *n = cp_plat_alloc_large((size_t)ncap * rec);
    if (!n) return CP_ERR_NOMEM;
    memset(n, 0, (size_t)ncap * rec);
    if (*arr) {
        memcpy(n, *arr, (size_t)(*cap) * rec);
        cp_large_free_wipe(*arr, (size_t)(*cap) * rec);
    }
    *arr = n;
    *cap = ncap;
    return CP_OK;
}

/* ------------------------------------------------------------ lifecycle */

int cp_db_init(cp_db_t *db)
{
    memset(db, 0, sizeof(*db));
    cp_arena_init(&db->arena, CP_MAX_ARENA_BYTES);
    db->session_key = (uint8_t *)cp_secure_alloc(32);
    if (!db->session_key) return CP_ERR_NOMEM;
    int rc = cp_rng_bytes(db->session_key, 32);
    if (rc) {
        cp_secure_free(db->session_key);
        db->session_key = NULL;
        return rc;
    }
    db->open = true;
    return CP_OK;
}

void cp_db_wipe(cp_db_t *db)
{
    cp_arena_wipe(&db->arena);
    cp_large_free_wipe(db->entries, (size_t)db->cap_entries * sizeof(cp_entry_t));
    cp_large_free_wipe(db->groups, (size_t)db->cap_groups * sizeof(cp_group_t));
    cp_large_free_wipe(db->deleted, (size_t)db->cap_deleted * sizeof(cp_deleted_t));
    cp_secure_free(db->session_key);
    cp_memzero(db, sizeof(*db));
}

int cp_db_create_default(cp_db_t *db, const char *name)
{
    static const char *const defaults[] = {"Personal", "Work", "Banking", "Email", "Other"};
    int root;
    CP_TRY(cp_db_group_add(db, -1, name && *name ? name : "CryptPass", &root));
    db->groups[root].icon = 49;
    for (size_t i = 0; i < CP_ARRAY_LEN(defaults); i++) CP_TRY(cp_db_group_add(db, root, defaults[i], NULL));
    CP_TRY(cp_db_set_str(db, &db->name, name && *name ? name : "CryptPass", strlen(name && *name ? name : "CryptPass")));
    db->name_changed = db->desc_changed = db->user_changed = db->key_changed = db->settings_changed = now();
    db->dirty = true;
    return CP_OK;
}

/* -------------------------------------------------------------- strings */

int cp_db_set_str(cp_db_t *db, char **dst, const char *s, size_t n)
{
    if (n > CP_MAX_FIELD_LEN) return CP_ERR_LIMIT;
    char *d = cp_arena_strndup(&db->arena, s ? s : "", s ? n : 0);
    if (!d) return CP_ERR_NOMEM;
    cp_arena_release_str(&db->arena, *dst);
    *dst = d;
    return CP_OK;
}

static void pstr_nonce(uint32_t id, uint8_t nonce[12])
{
    memset(nonce, 0, 12);
    cp_wr32(nonce, id);
    nonce[4] = 'C';
    nonce[5] = 'P';
}

int cp_db_pstr_set(cp_db_t *db, cp_pstr_t *p, const char *plain, size_t n)
{
    if (n > CP_MAX_FIELD_LEN) return CP_ERR_LIMIT;
    if (!db->session_key) return CP_ERR_STATE;
    cp_pstr_t np = {0};
    if (n > 0) {
        np.ct = (uint8_t *)cp_arena_alloc(&db->arena, n);
        if (!np.ct) return CP_ERR_NOMEM;
        np.len = (uint32_t)n;
        np.nonce = ++db->nonce_ctr;
        uint8_t nonce[12];
        pstr_nonce(np.nonce, nonce);
        int rc = cp_chacha20_xor(db->session_key, nonce, 0, (const uint8_t *)plain, np.ct, n);
        if (rc) {
            cp_arena_release(&db->arena, np.ct, n);
            return rc;
        }
    }
    cp_db_pstr_clear(db, p);
    *p = np;
    return CP_OK;
}

int cp_db_pstr_get(const cp_db_t *db, const cp_pstr_t *p, char *out, size_t cap)
{
    if (cap < (size_t)p->len + 1) return CP_ERR_LIMIT;
    if (p->len == 0) {
        out[0] = 0;
        return 0;
    }
    if (!db->session_key) return CP_ERR_STATE;
    uint8_t nonce[12];
    pstr_nonce(p->nonce, nonce);
    CP_TRY(cp_chacha20_xor(db->session_key, nonce, 0, p->ct, (uint8_t *)out, p->len));
    out[p->len] = 0;
    return (int)p->len;
}

void cp_db_pstr_clear(cp_db_t *db, cp_pstr_t *p)
{
    if (p->ct) cp_arena_release(&db->arena, p->ct, p->len);
    memset(p, 0, sizeof(*p));
}

/* --------------------------------------------------------------- groups */

int cp_db_group_add(cp_db_t *db, int parent, const char *name, int *out_idx)
{
    if (parent >= (int)db->n_groups) return CP_ERR_ARG;
    if (parent < 0 && db->n_groups > 0) return CP_ERR_ARG; /* only one root */
    if (parent >= 0 && cp_db_group_depth(db, parent) + 1 >= (int)CP_MAX_GROUP_DEPTH) return CP_ERR_LIMIT;
    CP_TRY(grow((void **)&db->groups, &db->cap_groups, db->n_groups + 1, sizeof(cp_group_t), CP_MAX_GROUPS));
    cp_group_t *g = &db->groups[db->n_groups];
    memset(g, 0, sizeof(*g));
    CP_TRY(cp_uuid_random(g->uuid));
    g->parent = (int16_t)parent;
    g->icon = 48;
    g->expanded = true;
    times_init(&g->times);
    int rc = cp_db_set_str(db, &g->name, name, name ? strlen(name) : 0);
    if (rc) {
        memset(g, 0, sizeof(*g));
        return rc;
    }
    if (out_idx) *out_idx = (int)db->n_groups;
    db->n_groups++;
    db->dirty = true;
    return CP_OK;
}

int cp_db_group_depth(const cp_db_t *db, int idx)
{
    int d = 0;
    while (idx >= 0 && idx < (int)db->n_groups && d <= (int)CP_MAX_GROUP_DEPTH + 1) {
        idx = db->groups[idx].parent;
        d++;
    }
    return d - 1;
}

bool cp_db_group_is_descendant(const cp_db_t *db, int idx, int ancestor)
{
    int guard = 0;
    while (idx >= 0 && guard++ <= (int)CP_MAX_GROUP_DEPTH + 1) {
        if (idx == ancestor) return true;
        idx = db->groups[idx].parent;
    }
    return false;
}

int cp_db_group_count_entries(const cp_db_t *db, int idx, bool recursive)
{
    int n = 0;
    for (uint32_t i = 0; i < db->n_entries; i++) {
        int g = db->entries[i].group;
        if (g == idx || (recursive && cp_db_group_is_descendant(db, g, idx))) n++;
    }
    return n;
}

static int add_deleted(cp_db_t *db, const uint8_t uuid[16])
{
    if (db->n_deleted >= 10000) return CP_OK; /* bounded; oldest info is least useful */
    CP_TRY(grow((void **)&db->deleted, &db->cap_deleted, db->n_deleted + 1, sizeof(cp_deleted_t), 10000));
    memcpy(db->deleted[db->n_deleted].uuid, uuid, 16);
    db->deleted[db->n_deleted].when = now();
    db->n_deleted++;
    return CP_OK;
}

int cp_db_group_delete(cp_db_t *db, int idx)
{
    if (idx <= 0 || idx >= (int)db->n_groups) return CP_ERR_ARG; /* root cannot be deleted */
    for (uint32_t i = 0; i < db->n_groups; i++)
        if (db->groups[i].parent == idx) return CP_ERR_STATE;
    if (cp_db_group_count_entries(db, idx, false) > 0) return CP_ERR_STATE;
    cp_group_t *g = &db->groups[idx];
    CP_TRY(add_deleted(db, g->uuid));
    cp_arena_release_str(&db->arena, g->name);
    cp_arena_release_str(&db->arena, g->notes);
    memmove(g, g + 1, (db->n_groups - (uint32_t)idx - 1) * sizeof(cp_group_t));
    db->n_groups--;
    cp_memzero(&db->groups[db->n_groups], sizeof(cp_group_t));
    for (uint32_t i = 0; i < db->n_groups; i++)
        if (db->groups[i].parent > idx) db->groups[i].parent--;
    for (uint32_t i = 0; i < db->n_entries; i++)
        if (db->entries[i].group > idx) db->entries[i].group--;
    db->dirty = true;
    return CP_OK;
}

int cp_db_find_group_uuid(const cp_db_t *db, const uint8_t uuid[16])
{
    for (uint32_t i = 0; i < db->n_groups; i++)
        if (!memcmp(db->groups[i].uuid, uuid, 16)) return (int)i;
    return -1;
}

/* -------------------------------------------------------------- entries */

int cp_db_entry_add(cp_db_t *db, int group, int *out_idx)
{
    if (group < 0 || group >= (int)db->n_groups) return CP_ERR_ARG;
    CP_TRY(grow((void **)&db->entries, &db->cap_entries, db->n_entries + 1, sizeof(cp_entry_t), CP_MAX_ENTRIES));
    cp_entry_t *e = &db->entries[db->n_entries];
    memset(e, 0, sizeof(*e));
    CP_TRY(cp_uuid_random(e->uuid));
    e->group = (uint16_t)group;
    e->icon = 0;
    times_init(&e->times);
    if (out_idx) *out_idx = (int)db->n_entries;
    db->n_entries++;
    db->dirty = true;
    return CP_OK;
}

static void entry_release(cp_db_t *db, cp_entry_t *e)
{
    cp_arena_release_str(&db->arena, e->title);
    cp_arena_release_str(&db->arena, e->user);
    cp_arena_release_str(&db->arena, e->url);
    cp_arena_release_str(&db->arena, e->tags);
    cp_db_pstr_clear(db, &e->pass);
    cp_db_pstr_clear(db, &e->notes);
    for (int i = 0; i < e->n_fields; i++) {
        cp_field_t *f = &e->fields[i];
        cp_arena_release_str(&db->arena, f->key);
        cp_arena_release_str(&db->arena, f->plain);
        cp_db_pstr_clear(db, &f->prot);
    }
    if (e->fields) cp_arena_release(&db->arena, e->fields, (size_t)e->cap_fields * sizeof(cp_field_t));
}

int cp_db_entry_delete(cp_db_t *db, int idx)
{
    if (idx < 0 || idx >= (int)db->n_entries) return CP_ERR_ARG;
    cp_entry_t *e = &db->entries[idx];
    CP_TRY(add_deleted(db, e->uuid));
    entry_release(db, e);
    memmove(e, e + 1, (db->n_entries - (uint32_t)idx - 1) * sizeof(cp_entry_t));
    db->n_entries--;
    cp_memzero(&db->entries[db->n_entries], sizeof(cp_entry_t));
    db->dirty = true;
    return CP_OK;
}

int cp_db_entry_move(cp_db_t *db, int idx, int group)
{
    if (idx < 0 || idx >= (int)db->n_entries || group < 0 || group >= (int)db->n_groups) return CP_ERR_ARG;
    cp_entry_t *e = &db->entries[idx];
    if (e->group != group) {
        e->group = (uint16_t)group;
        e->times.loc_changed = now();
        db->dirty = true;
    }
    return CP_OK;
}

static bool is_std_key(const char *k)
{
    return !strcmp(k, "Title") || !strcmp(k, "UserName") || !strcmp(k, "Password") || !strcmp(k, "URL") ||
           !strcmp(k, "Notes");
}

int cp_db_field_set(cp_db_t *db, cp_entry_t *e, const char *key, const char *val, size_t n, bool prot)
{
    if (!key || !*key || is_std_key(key) || strlen(key) > 255) return CP_ERR_ARG;
    cp_field_t *f = NULL;
    for (int i = 0; i < e->n_fields; i++)
        if (!strcmp(e->fields[i].key, key)) f = &e->fields[i];
    if (!f) {
        if (e->n_fields >= CP_MAX_CUSTOM_FIELDS) return CP_ERR_LIMIT;
        if (e->n_fields == e->cap_fields) {
            uint8_t ncap = (uint8_t)(e->cap_fields ? CP_MIN(e->cap_fields * 2, (int)CP_MAX_CUSTOM_FIELDS) : 4);
            cp_field_t *nf = (cp_field_t *)cp_arena_alloc(&db->arena, (size_t)ncap * sizeof(cp_field_t));
            if (!nf) return CP_ERR_NOMEM;
            if (e->fields) {
                memcpy(nf, e->fields, (size_t)e->n_fields * sizeof(cp_field_t));
                cp_arena_release(&db->arena, e->fields, (size_t)e->cap_fields * sizeof(cp_field_t));
            }
            e->fields = nf;
            e->cap_fields = ncap;
        }
        f = &e->fields[e->n_fields];
        memset(f, 0, sizeof(*f));
        CP_TRY(cp_db_set_str(db, &f->key, key, strlen(key)));
        e->n_fields++;
    }
    if (prot) {
        CP_TRY(cp_db_pstr_set(db, &f->prot, val, n));
        cp_arena_release_str(&db->arena, f->plain);
        f->plain = NULL;
    } else {
        CP_TRY(cp_db_set_str(db, &f->plain, val, n));
        cp_db_pstr_clear(db, &f->prot);
    }
    f->is_protected = prot;
    db->dirty = true;
    return CP_OK;
}

int cp_db_field_remove(cp_db_t *db, cp_entry_t *e, const char *key)
{
    for (int i = 0; i < e->n_fields; i++) {
        cp_field_t *f = &e->fields[i];
        if (strcmp(f->key, key)) continue;
        cp_arena_release_str(&db->arena, f->key);
        cp_arena_release_str(&db->arena, f->plain);
        cp_db_pstr_clear(db, &f->prot);
        memmove(f, f + 1, (size_t)(e->n_fields - i - 1) * sizeof(cp_field_t));
        e->n_fields--;
        memset(&e->fields[e->n_fields], 0, sizeof(cp_field_t));
        db->dirty = true;
        return CP_OK;
    }
    return CP_ERR_NOT_FOUND;
}

/* Tags are separated by ';' or ','. */
static bool tag_present(const char *tags, const char *tag)
{
    size_t tl = strlen(tag);
    const char *p = S(tags);
    while (*p) {
        while (*p == ';' || *p == ',' || *p == ' ') p++;
        const char *s = p;
        while (*p && *p != ';' && *p != ',') p++;
        const char *e = p;
        while (e > s && e[-1] == ' ') e--;
        if ((size_t)(e - s) == tl && !strncmp(s, tag, tl)) return true;
    }
    return false;
}

bool cp_db_entry_is_favorite(const cp_entry_t *e)
{
    return tag_present(e->tags, CP_FAVORITE_TAG);
}

int cp_db_entry_set_favorite(cp_db_t *db, cp_entry_t *e, bool fav)
{
    bool has = cp_db_entry_is_favorite(e);
    if (has == fav) return CP_OK;
    const char *old = S(e->tags);
    size_t ol = strlen(old);
    char *buf = (char *)cp_plat_alloc_large(ol + sizeof(CP_FAVORITE_TAG) + 2);
    if (!buf) return CP_ERR_NOMEM;
    size_t o = 0;
    if (fav) {
        memcpy(buf, old, ol);
        o = ol;
        if (o) buf[o++] = ';';
        memcpy(buf + o, CP_FAVORITE_TAG, sizeof(CP_FAVORITE_TAG) - 1);
        o += sizeof(CP_FAVORITE_TAG) - 1;
    } else {
        const char *p = old;
        while (*p) {
            while (*p == ';' || *p == ',' || *p == ' ') p++;
            const char *s = p;
            while (*p && *p != ';' && *p != ',') p++;
            const char *en = p;
            while (en > s && en[-1] == ' ') en--;
            if (en == s) continue;
            if ((size_t)(en - s) == sizeof(CP_FAVORITE_TAG) - 1 && !strncmp(s, CP_FAVORITE_TAG, (size_t)(en - s)))
                continue;
            if (o) buf[o++] = ';';
            memcpy(buf + o, s, (size_t)(en - s));
            o += (size_t)(en - s);
        }
    }
    buf[o] = 0;
    int rc = cp_db_set_str(db, &e->tags, buf, o);
    cp_large_free_wipe(buf, ol + sizeof(CP_FAVORITE_TAG) + 2);
    if (!rc) cp_db_touch(db, &e->times);
    return rc;
}

int cp_db_find_entry_uuid(const cp_db_t *db, const uint8_t uuid[16])
{
    for (uint32_t i = 0; i < db->n_entries; i++)
        if (!memcmp(db->entries[i].uuid, uuid, 16)) return (int)i;
    return -1;
}

/* -------------------------------------------------------------- queries */

bool cp_str_icontains(const char *hay, const char *needle)
{
    hay = S(hay);
    needle = S(needle);
    size_t nl = strlen(needle);
    if (nl == 0) return true;
    for (const char *h = hay; *h; h++) {
        size_t i = 0;
        while (i < nl && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return true;
    }
    return false;
}

static int icmp(const char *a, const char *b)
{
    a = S(a);
    b = S(b);
    for (;; a++, b++) {
        int ca = tolower((unsigned char)*a), cb = tolower((unsigned char)*b);
        if (ca != cb || !ca) return ca - cb;
    }
}

typedef int (*cmp_fn)(const cp_db_t *db, uint16_t a, uint16_t b);

static void merge_sort(const cp_db_t *db, uint16_t *v, uint16_t *tmp, int n, cmp_fn cmp)
{
    if (n < 2) return;
    int m = n / 2;
    merge_sort(db, v, tmp, m, cmp);
    merge_sort(db, v + m, tmp, n - m, cmp);
    int i = 0, j = m, k = 0;
    while (i < m && j < n) tmp[k++] = cmp(db, v[i], v[j]) <= 0 ? v[i++] : v[j++];
    while (i < m) tmp[k++] = v[i++];
    while (j < n) tmp[k++] = v[j++];
    memcpy(v, tmp, (size_t)n * sizeof(uint16_t));
}

static int cmp_entry(const cp_db_t *db, uint16_t a, uint16_t b)
{
    int r = icmp(db->entries[a].title, db->entries[b].title);
    return r ? r : icmp(db->entries[a].user, db->entries[b].user);
}

static int cmp_group(const cp_db_t *db, uint16_t a, uint16_t b)
{
    return icmp(db->groups[a].name, db->groups[b].name);
}

static void sort_idx(const cp_db_t *db, uint16_t *idx, int n, cmp_fn cmp)
{
    if (n < 2) return;
    uint16_t *tmp = (uint16_t *)cp_plat_alloc_large((size_t)n * sizeof(uint16_t));
    if (!tmp) return; /* unsorted but valid */
    merge_sort(db, idx, tmp, n, cmp);
    cp_plat_free_large(tmp);
}

int cp_db_query(const cp_db_t *db, cp_query_kind_t kind, int group, const char *text, uint16_t *idx, int cap)
{
    int n = 0;
    for (uint32_t i = 0; i < db->n_entries && n < cap; i++) {
        const cp_entry_t *e = &db->entries[i];
        bool m = false;
        switch (kind) {
        case CP_Q_ALL: m = true; break;
        case CP_Q_FAVORITES: m = cp_db_entry_is_favorite(e); break;
        case CP_Q_GROUP: m = e->group == group; break;
        case CP_Q_SEARCH:
            m = cp_str_icontains(e->title, text) || cp_str_icontains(e->user, text) ||
                cp_str_icontains(e->url, text) || cp_str_icontains(e->tags, text);
            break;
        }
        if (m) idx[n++] = (uint16_t)i;
    }
    sort_idx(db, idx, n, cmp_entry);
    return n;
}

int cp_db_subgroups(const cp_db_t *db, int parent, uint16_t *idx, int cap)
{
    int n = 0;
    for (uint32_t i = 0; i < db->n_groups && n < cap; i++)
        if (db->groups[i].parent == parent) idx[n++] = (uint16_t)i;
    sort_idx(db, idx, n, cmp_group);
    return n;
}

void cp_db_stats(const cp_db_t *db, uint32_t *entries, uint32_t *groups, size_t *arena_bytes)
{
    if (entries) *entries = db->n_entries;
    if (groups) *groups = db->n_groups;
    if (arena_bytes) *arena_bytes = db->arena.used - db->arena.garbage;
}

/* ------------------------------------------------------------- compaction */

static int mv_str(cp_arena_t *na, char **s)
{
    if (!*s) return CP_OK;
    char *d = cp_arena_strdup(na, *s);
    if (!d) return CP_ERR_NOMEM;
    *s = d;
    return CP_OK;
}

static int mv_pstr(cp_arena_t *na, cp_pstr_t *p)
{
    if (!p->ct) return CP_OK;
    uint8_t *d = (uint8_t *)cp_arena_alloc(na, p->len);
    if (!d) return CP_ERR_NOMEM;
    memcpy(d, p->ct, p->len);
    p->ct = d;
    return CP_OK;
}

int cp_db_compact(cp_db_t *db)
{
    if (db->arena.garbage < db->arena.used / 2 || db->arena.garbage < 64 * 1024) return CP_OK;
    cp_arena_t na;
    cp_arena_init(&na, CP_MAX_ARENA_BYTES);
    /* Pointers are rewritten in place; on failure the model would be half-moved,
     * so work on copies of the records and commit only on success. */
    size_t esz = (size_t)db->n_entries * sizeof(cp_entry_t), gsz = (size_t)db->n_groups * sizeof(cp_group_t);
    cp_entry_t *ecopy = (cp_entry_t *)cp_plat_alloc_large(esz ? esz : 1);
    cp_group_t *gcopy = (cp_group_t *)cp_plat_alloc_large(gsz ? gsz : 1);
    int rc = (ecopy && gcopy) ? CP_OK : CP_ERR_NOMEM;
    if (!rc) {
        memcpy(ecopy, db->entries, esz);
        memcpy(gcopy, db->groups, gsz);
    }
    char *name = db->name, *desc = db->description, *user = db->default_user, *phrase = db->phrase;
    for (uint32_t i = 0; !rc && i < db->n_groups; i++) {
        rc = mv_str(&na, &gcopy[i].name);
        if (!rc) rc = mv_str(&na, &gcopy[i].notes);
    }
    for (uint32_t i = 0; !rc && i < db->n_entries; i++) {
        cp_entry_t *e = &ecopy[i];
        rc = mv_str(&na, &e->title);
        if (!rc) rc = mv_str(&na, &e->user);
        if (!rc) rc = mv_str(&na, &e->url);
        if (!rc) rc = mv_str(&na, &e->tags);
        if (!rc) rc = mv_pstr(&na, &e->pass);
        if (!rc) rc = mv_pstr(&na, &e->notes);
        if (!rc && e->fields) {
            cp_field_t *nf = (cp_field_t *)cp_arena_alloc(&na, (size_t)e->cap_fields * sizeof(cp_field_t));
            if (!nf) rc = CP_ERR_NOMEM;
            else {
                memcpy(nf, e->fields, (size_t)e->n_fields * sizeof(cp_field_t));
                e->fields = nf;
                for (int f = 0; !rc && f < e->n_fields; f++) {
                    rc = mv_str(&na, &nf[f].key);
                    if (!rc) rc = mv_str(&na, &nf[f].plain);
                    if (!rc) rc = mv_pstr(&na, &nf[f].prot);
                }
            }
        }
    }
    if (!rc) rc = mv_str(&na, &name);
    if (!rc) rc = mv_str(&na, &desc);
    if (!rc) rc = mv_str(&na, &user);
    if (!rc) rc = mv_str(&na, &phrase);
    if (rc) {
        cp_arena_wipe(&na);
    } else {
        memcpy(db->entries, ecopy, esz);
        memcpy(db->groups, gcopy, gsz);
        db->name = name;
        db->description = desc;
        db->default_user = user;
        db->phrase = phrase;
        cp_arena_wipe(&db->arena);
        db->arena = na;
    }
    cp_large_free_wipe(ecopy, esz ? esz : 1);
    cp_large_free_wipe(gcopy, gsz ? gsz : 1);
    return rc;
}
