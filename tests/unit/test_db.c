/*
 * Vault model: CRUD, groups, favorites, search, protected strings, compaction.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/db.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "cptest.h"
#include "sim.h"

static int add(cp_db_t *db, int g, const char *title, const char *user, const char *pw)
{
    int i;
    cp_db_entry_add(db, g, &i);
    cp_entry_t *e = &db->entries[i];
    cp_db_set_str(db, &e->title, title, strlen(title));
    cp_db_set_str(db, &e->user, user, strlen(user));
    cp_db_pstr_set(db, &e->pass, pw, strlen(pw));
    return i;
}

static void t_create(void)
{
    cp_db_t db;
    CHECK_EQ(cp_db_init(&db), CP_OK);
    CHECK_EQ(cp_db_create_default(&db, "Vault"), CP_OK);
    CHECK_EQ(db.n_groups, 6);
    CHECK_EQ(db.groups[0].parent, -1);
    uint16_t sub[16];
    int n = cp_db_subgroups(&db, 0, sub, 16);
    CHECK_EQ(n, 5);
    CHECK_STR(db.groups[sub[0]].name, "Banking"); /* sorted */
    CHECK_STR(db.groups[sub[4]].name, "Work");
    cp_db_wipe(&db);
    CHECK(db.entries == NULL && db.session_key == NULL);
}

static void t_crud_search(void)
{
    cp_db_t db;
    cp_db_init(&db);
    cp_db_create_default(&db, "V");
    int g = 1;
    add(&db, g, "Google", "alice@gmail.com", "pw1");
    int b = add(&db, 3, "HDFC", "alice", "pw2");
    add(&db, 3, "axis bank", "al", "pw3");
    cp_db_set_str(&db, &db.entries[b].url, "https://hdfc.com", 16);
    uint16_t idx[16];
    CHECK_EQ(cp_db_query(&db, CP_Q_ALL, 0, NULL, idx, 16), 3);
    CHECK_STR(db.entries[idx[0]].title, "axis bank"); /* case-insensitive sort */
    CHECK_EQ(cp_db_query(&db, CP_Q_SEARCH, 0, "ALICE", idx, 16), 2);
    CHECK_EQ(cp_db_query(&db, CP_Q_SEARCH, 0, "hdfc.com", idx, 16), 1);
    CHECK_EQ(cp_db_query(&db, CP_Q_SEARCH, 0, "", idx, 16), 3);
    CHECK_EQ(cp_db_query(&db, CP_Q_SEARCH, 0, "zzz", idx, 16), 0);
    CHECK_EQ(cp_db_query(&db, CP_Q_GROUP, 3, NULL, idx, 16), 2);
    /* favorites */
    cp_entry_t *e = &db.entries[b];
    cp_db_set_str(&db, &e->tags, "bank, work", 10);
    CHECK_EQ(cp_db_entry_set_favorite(&db, e, true), CP_OK);
    CHECK(cp_db_entry_is_favorite(e));
    CHECK_STR(e->tags, "bank, work;Favorite");
    CHECK_EQ(cp_db_query(&db, CP_Q_FAVORITES, 0, NULL, idx, 16), 1);
    CHECK_EQ(cp_db_entry_set_favorite(&db, e, false), CP_OK);
    CHECK(!cp_db_entry_is_favorite(e));
    CHECK_STR(e->tags, "bank;work");
    /* protected strings */
    char buf[64];
    CHECK_EQ(cp_db_pstr_get(&db, &db.entries[b].pass, buf, sizeof(buf)), 3);
    CHECK_STR(buf, "pw2");
    CHECK(memcmp(db.entries[b].pass.ct, "pw2", 3) != 0); /* encrypted in RAM */
    CHECK_EQ(cp_db_pstr_get(&db, &db.entries[b].pass, buf, 3), CP_ERR_LIMIT);
    /* custom fields */
    CHECK_EQ(cp_db_field_set(&db, e, "PIN", "1234", 4, true), CP_OK);
    CHECK_EQ(cp_db_field_set(&db, e, "Branch", "Pune", 4, false), CP_OK);
    CHECK_EQ(cp_db_field_set(&db, e, "Password", "x", 1, false), CP_ERR_ARG);
    CHECK_EQ(e->n_fields, 2);
    CHECK_EQ(cp_db_field_set(&db, e, "PIN", "9999", 4, true), CP_OK);
    CHECK_EQ(e->n_fields, 2);
    cp_db_pstr_get(&db, &e->fields[0].prot, buf, sizeof(buf));
    CHECK_STR(buf, "9999");
    CHECK_EQ(cp_db_field_remove(&db, e, "PIN"), CP_OK);
    CHECK_EQ(e->n_fields, 1);
    CHECK_STR(e->fields[0].key, "Branch");
    /* delete */
    uint8_t uuid[16];
    memcpy(uuid, db.entries[b].uuid, 16);
    CHECK_EQ(cp_db_entry_delete(&db, b), CP_OK);
    CHECK_EQ(db.n_entries, 2);
    CHECK_EQ(cp_db_find_entry_uuid(&db, uuid), -1);
    CHECK_EQ(db.n_deleted, 1);
    CHECK(!memcmp(db.deleted[0].uuid, uuid, 16));
    /* move */
    CHECK_EQ(cp_db_entry_move(&db, 0, 5), CP_OK);
    CHECK_EQ(db.entries[0].group, 5);
    cp_db_wipe(&db);
}

static void t_groups(void)
{
    cp_db_t db;
    cp_db_init(&db);
    cp_db_create_default(&db, "V");
    int a, b;
    CHECK_EQ(cp_db_group_add(&db, 1, "Sub", &a), CP_OK);
    CHECK_EQ(cp_db_group_add(&db, a, "SubSub", &b), CP_OK);
    CHECK_EQ(cp_db_group_depth(&db, b), 3);
    CHECK(cp_db_group_is_descendant(&db, b, 1));
    CHECK(!cp_db_group_is_descendant(&db, b, 2));
    add(&db, b, "deep", "u", "p");
    CHECK_EQ(cp_db_group_count_entries(&db, 1, true), 1);
    CHECK_EQ(cp_db_group_count_entries(&db, 1, false), 0);
    CHECK_EQ(cp_db_group_delete(&db, a), CP_ERR_STATE); /* has subgroup */
    CHECK_EQ(cp_db_group_delete(&db, b), CP_ERR_STATE); /* has entry */
    CHECK_EQ(cp_db_group_delete(&db, 0), CP_ERR_ARG);   /* root */
    cp_db_entry_delete(&db, 0);
    int n_before = (int)db.n_groups;
    CHECK_EQ(cp_db_group_delete(&db, b), CP_OK);
    CHECK_EQ((int)db.n_groups, n_before - 1);
    /* depth limit */
    int parent = a, last = a, rc = CP_OK;
    for (int i = 0; i < 10 && rc == CP_OK; i++) {
        rc = cp_db_group_add(&db, parent, "x", &last);
        parent = last;
    }
    CHECK_EQ(rc, CP_ERR_LIMIT);
    CHECK(cp_db_group_depth(&db, last) < (int)CP_MAX_GROUP_DEPTH);
    cp_db_wipe(&db);
}

static void t_limits_compact(void)
{
    cp_db_t db;
    cp_db_init(&db);
    cp_db_create_default(&db, "V");
    char t[32];
    for (int i = 0; i < 1500; i++) {
        snprintf(t, sizeof(t), "entry %04d", i);
        add(&db, 1 + i % 5, t, "user", "a-reasonably-long-password-value");
    }
    CHECK_EQ(db.n_entries, 1500);
    /* rewrite passwords many times to create garbage */
    for (int r = 0; r < 4; r++)
        for (int i = 0; i < 1500; i++) cp_db_pstr_set(&db, &db.entries[i].pass, "another-long-password-xyz", 25);
    size_t before = db.arena.total;
    CHECK(db.arena.garbage > 64 * 1024);
    CHECK_EQ(cp_db_compact(&db), CP_OK);
    CHECK(db.arena.total < before);
    CHECK_EQ(db.arena.garbage, 0);
    char buf[64];
    cp_db_pstr_get(&db, &db.entries[1234].pass, buf, sizeof(buf));
    CHECK_STR(buf, "another-long-password-xyz");
    CHECK_STR(db.entries[1234].title, "entry 1234");
    uint16_t *idx = malloc(4000 * sizeof(uint16_t));
    CHECK_EQ(cp_db_query(&db, CP_Q_SEARCH, 0, "entry 01", idx, 4000), 100);
    free(idx);
    cp_db_wipe(&db);
    /* entry limit */
    cp_db_init(&db);
    cp_db_create_default(&db, "V");
    int rc = CP_OK, i = 0;
    while (rc == CP_OK) rc = cp_db_entry_add(&db, 1, NULL), i++;
    CHECK_EQ(rc, CP_ERR_LIMIT);
    CHECK_EQ(db.n_entries, CP_MAX_ENTRIES);
    cp_db_wipe(&db);
}

int main(void)
{
    sim_init(NULL);
    cp_rng_init();
    RUN(t_create);
    RUN(t_crud_search);
    RUN(t_groups);
    RUN(t_limits_compact);
    CHECK_EQ(cp_secure_live_allocations(), 0);
    DONE();
}
