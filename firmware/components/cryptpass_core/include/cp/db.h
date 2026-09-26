/*
 * In-RAM vault model (KDBX 4 subset, see docs/DATABASE.md).
 *
 * Strings live in a PSRAM arena. Password, Notes and protected custom fields
 * are additionally encrypted in RAM with a random per-session ChaCha20 key
 * ("protected strings"); they are decrypted only into caller-provided secure
 * buffers for display/editing/serialisation and wiped by the caller.
 *
 * Ownership: only the UI task (or a worker while the UI is BUSY) may touch a
 * cp_db_t. There is no internal locking.
 * SPDX-License-Identifier: Apache-2.0
 */
#pragma once

#include "cp/arena.h"
#include "cp/cp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CP_UUID_LEN 16
#define CP_FAVORITE_TAG "Favorite"

typedef struct {
    uint8_t *ct;    /* ciphertext in arena (NULL when empty) */
    uint32_t len;
    uint32_t nonce; /* per-session unique nonce id */
} cp_pstr_t;

typedef struct {
    char *key;
    char *plain;    /* unprotected value (NULL when protected) */
    cp_pstr_t prot; /* protected value */
    bool is_protected;
} cp_field_t;

typedef struct {
    int64_t created, modified, accessed, expiry, loc_changed; /* unix seconds */
    uint32_t usage;
    bool expires;
} cp_times_t;

typedef struct {
    uint8_t uuid[CP_UUID_LEN];
    uint16_t group; /* index into groups */
    uint16_t icon;
    char *title, *user, *url, *tags;
    cp_pstr_t pass, notes;
    cp_field_t *fields;
    uint8_t n_fields;
    uint8_t cap_fields;
    cp_times_t times;
} cp_entry_t;

typedef struct {
    uint8_t uuid[CP_UUID_LEN];
    int16_t parent; /* -1 for the root group */
    uint16_t icon;
    char *name, *notes;
    cp_times_t times;
    bool expanded;
} cp_group_t;

typedef struct {
    uint8_t uuid[CP_UUID_LEN];
    int64_t when;
} cp_deleted_t;

/* What an import dropped (unsupported features) — shown to the user. */
typedef struct {
    uint32_t history_items;
    uint32_t attachments;
    uint32_t custom_icons;
    uint32_t autotype_assoc;
    uint32_t custom_data;
    uint32_t unknown_elements;
} cp_import_report_t;

typedef struct {
    cp_arena_t arena;
    cp_entry_t *entries;
    uint32_t n_entries, cap_entries;
    cp_group_t *groups;
    uint32_t n_groups, cap_groups;
    cp_deleted_t *deleted;
    uint32_t n_deleted, cap_deleted;

    /* Meta */
    char *name, *description, *default_user, *phrase;
    int64_t name_changed, desc_changed, user_changed, key_changed, settings_changed;

    uint8_t *session_key; /* 32 bytes, secure internal RAM */
    uint32_t nonce_ctr;
    cp_import_report_t report;
    bool dirty;
    bool open;
} cp_db_t;

/* Lifecycle */
int cp_db_init(cp_db_t *db);                        /* empty model + session key */
int cp_db_create_default(cp_db_t *db, const char *name); /* root + default groups */
void cp_db_wipe(cp_db_t *db);                       /* wipe everything (lock) */

/* Strings */
int cp_db_set_str(cp_db_t *db, char **dst, const char *s, size_t n);
int cp_db_pstr_set(cp_db_t *db, cp_pstr_t *p, const char *plain, size_t n);
/* Decrypt into out (cap bytes incl. NUL). Returns length or error. */
int cp_db_pstr_get(const cp_db_t *db, const cp_pstr_t *p, char *out, size_t cap);
void cp_db_pstr_clear(cp_db_t *db, cp_pstr_t *p);

/* Groups */
int cp_db_group_add(cp_db_t *db, int parent, const char *name, int *out_idx);
int cp_db_group_delete(cp_db_t *db, int idx);        /* must be empty */
int cp_db_group_depth(const cp_db_t *db, int idx);
bool cp_db_group_is_descendant(const cp_db_t *db, int idx, int ancestor);
int cp_db_group_count_entries(const cp_db_t *db, int idx, bool recursive);
int cp_db_find_group_uuid(const cp_db_t *db, const uint8_t uuid[16]);

/* Entries */
int cp_db_entry_add(cp_db_t *db, int group, int *out_idx);
int cp_db_entry_delete(cp_db_t *db, int idx);        /* records a DeletedObject */
int cp_db_entry_move(cp_db_t *db, int idx, int group);
int cp_db_field_set(cp_db_t *db, cp_entry_t *e, const char *key, const char *val, size_t n, bool prot);
int cp_db_field_remove(cp_db_t *db, cp_entry_t *e, const char *key);
bool cp_db_entry_is_favorite(const cp_entry_t *e);
int cp_db_entry_set_favorite(cp_db_t *db, cp_entry_t *e, bool fav);
void cp_db_touch(cp_db_t *db, cp_times_t *t);        /* modified = now */
int cp_db_find_entry_uuid(const cp_db_t *db, const uint8_t uuid[16]);

/* Queries */
typedef enum { CP_Q_ALL = 0, CP_Q_FAVORITES, CP_Q_GROUP, CP_Q_SEARCH } cp_query_kind_t;
/* Fill idx[] (cap entries) with matching entry indices sorted by title. Returns count. */
int cp_db_query(const cp_db_t *db, cp_query_kind_t kind, int group, const char *text, uint16_t *idx, int cap);
/* Subgroups of a group sorted by name. */
int cp_db_subgroups(const cp_db_t *db, int parent, uint16_t *idx, int cap);
/* Case-insensitive (ASCII) substring. */
bool cp_str_icontains(const char *hay, const char *needle);

/* Housekeeping */
int cp_db_compact(cp_db_t *db); /* rebuild arena when garbage is large */
void cp_db_stats(const cp_db_t *db, uint32_t *entries, uint32_t *groups, size_t *arena_bytes);

/* UUID helpers */
int cp_uuid_random(uint8_t out[16]);
bool cp_uuid_is_zero(const uint8_t u[16]);

#ifdef __cplusplus
}
#endif
