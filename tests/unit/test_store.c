/*
 * Vault store + session: create/open/save, wrong password, corruption
 * fallback, power loss at every commit step and at random byte positions,
 * restore previous, export/import, device binding.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/io.h"
#include "cp/lockpolicy.h"
#include "cp/quickunlock.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "cp/session.h"
#include "cptest.h"
#include "sim.h"

#define PW "correct horse battery"

static void fresh(void)
{
    sim_power_cycle();
    cp_bdev_t *b = cp_plat_vault_bdev();
    memset(sim_flash_raw(), 0xFF, b->size);
    cp_kv_erase("fail_cnt");
    cp_lockpolicy_init(NULL);
}

/* Small KDF for tests */
static int create(cp_session_t *s)
{
    int rc = cp_session_init(s, cp_plat_vault_bdev());
    if (rc) return rc;
    return cp_session_create(s, PW, strlen(PW), "Test", CP_KDF_ARGON2D, 0);
}

static int add_entry(cp_session_t *s, const char *title, const char *pw)
{
    int i;
    CP_TRY(cp_db_entry_add(&s->db, 1, &i));
    CP_TRY(cp_db_set_str(&s->db, &s->db.entries[i].title, title, strlen(title)));
    return cp_db_pstr_set(&s->db, &s->db.entries[i].pass, pw, strlen(pw));
}

static int count_title(cp_session_t *s, const char *t)
{
    int n = 0;
    for (uint32_t i = 0; i < s->db.n_entries; i++)
        if (s->db.entries[i].title && !strcmp(s->db.entries[i].title, t)) n++;
    return n;
}

static void t_create_open(void)
{
    fresh();
    cp_session_t s;
    CHECK_EQ(create(&s), CP_OK);
    CHECK_EQ(s.state, CP_SES_UNLOCKED);
    CHECK_EQ(add_entry(&s, "Mail", "hunter2"), CP_OK);
    CHECK_EQ(cp_session_save(&s), CP_OK);
    CHECK_EQ(s.vs.slot[s.vs.active].generation, 2);
    cp_session_lock(&s);
    CHECK(s.T == NULL && !s.db.open);

    cp_session_t s2;
    CHECK_EQ(cp_session_init(&s2, cp_plat_vault_bdev()), CP_OK);
    CHECK_EQ(s2.state, CP_SES_LOCKED);
    CHECK_EQ(cp_session_unlock(&s2, "wrong", 5), CP_ERR_AUTH);
    CHECK_EQ(cp_lockpolicy_failures(), 1);
    CHECK_EQ(cp_session_unlock(&s2, PW, strlen(PW)), CP_OK);
    CHECK_EQ(cp_lockpolicy_failures(), 0);
    CHECK_EQ(count_title(&s2, "Mail"), 1);
    char buf[32];
    int e = -1;
    for (uint32_t i = 0; i < s2.db.n_entries; i++)
        if (!strcmp(s2.db.entries[i].title, "Mail")) e = (int)i;
    cp_db_pstr_get(&s2.db, &s2.db.entries[e].pass, buf, sizeof(buf));
    CHECK_STR(buf, "hunter2");
    cp_session_lock(&s2);
    CHECK_EQ(cp_secure_live_allocations(), 0);
}

static void t_binding(void)
{
    fresh();
    sim_set_device_key(true);
    cp_session_t s;
    CHECK_EQ(create(&s), CP_OK);
    CHECK_EQ(s.vs.slot[s.vs.active].binding, CP_BIND_HMAC_EFUSE);
    cp_session_lock(&s);
    /* same flash, different device (key missing) => cannot open */
    sim_set_device_key(false);
    cp_session_t s2;
    cp_session_init(&s2, cp_plat_vault_bdev());
    CHECK_EQ(cp_session_unlock(&s2, PW, strlen(PW)), CP_ERR_NOT_PROVISIONED);
    sim_set_device_key(true);
    CHECK_EQ(cp_session_unlock(&s2, PW, strlen(PW)), CP_OK);
    cp_session_lock(&s2);
    /* the raw flash contains no KDBX signature (wrapped) */
    const uint8_t sig[4] = {0x03, 0xd9, 0xa2, 0x9a};
    bool found = false;
    uint8_t *raw = sim_flash_raw();
    for (uint32_t i = 0; i + 4 < SIM_VAULT_SIZE; i++)
        if (!memcmp(raw + i, sig, 4)) found = true;
    CHECK(!found);
    sim_set_device_key(false);
}

static void t_corruption_fallback(void)
{
    fresh();
    cp_session_t s;
    create(&s);
    add_entry(&s, "v2", "x");
    cp_session_save(&s); /* gen 2 */
    add_entry(&s, "v3", "y");
    cp_session_save(&s); /* gen 3 */
    int newest = s.vs.active;
    uint32_t off = (uint32_t)newest * s.vs.slot_size + CP_VS_HDR_SIZE + 700;
    cp_session_lock(&s);
    sim_flash_corrupt(off, 0x10);
    cp_session_t s2;
    cp_session_init(&s2, cp_plat_vault_bdev());
    CHECK(s2.vs.recovered); /* payload SHA mismatch detected at init */
    CHECK_EQ(cp_session_unlock(&s2, PW, strlen(PW)), CP_OK);
    CHECK_EQ(count_title(&s2, "v2"), 1);
    CHECK_EQ(count_title(&s2, "v3"), 0); /* older version */
    /* saving repairs: goes into the corrupted slot */
    CHECK_EQ(cp_session_save(&s2), CP_OK);
    CHECK_EQ(s2.vs.active, newest);
    cp_session_lock(&s2);
    cp_session_t s3;
    cp_session_init(&s3, cp_plat_vault_bdev());
    CHECK(!s3.vs.recovered);
    CHECK_EQ(cp_session_unlock(&s3, PW, strlen(PW)), CP_OK);
    cp_session_lock(&s3);
}

/* Power loss at each step of the commit protocol. */
static void t_power_loss_steps(void)
{
    for (int step = 2; step <= 6; step++) {
        fresh();
        cp_session_t s;
        create(&s);
        add_entry(&s, "committed", "1");
        CHECK_EQ(cp_session_save(&s), CP_OK);
        add_entry(&s, "pending", "2");
        cp_vs_test_stop_after_step = step;
        int rc = cp_session_save(&s);
        cp_vs_test_stop_after_step = 0;
        CHECK_EQ(rc, CP_ERR_ABORTED);
        cp_session_lock(&s);
        sim_power_cycle();
        cp_session_t s2;
        cp_session_init(&s2, cp_plat_vault_bdev());
        CHECK_EQ(cp_session_unlock(&s2, PW, strlen(PW)), CP_OK);
        CHECK_EQ(count_title(&s2, "committed"), 1);
        /* step 6 = header written: the new version is committed */
        CHECK_EQ(count_title(&s2, "pending"), step >= 6 ? 1 : 0);
        cp_session_lock(&s2);
    }
}

/* Power loss after N programmed bytes, for many N (byte-level torn writes). */
static void t_power_loss_random(void)
{
    fresh();
    cp_session_t s;
    create(&s);
    for (int i = 0; i < 40; i++) {
        char t[16];
        snprintf(t, sizeof(t), "e%02d", i);
        add_entry(&s, t, "pw-pw-pw-pw");
    }
    CHECK_EQ(cp_session_save(&s), CP_OK);
    cp_session_lock(&s);
    uint32_t seed = 12345;
    int survived_old = 0, survived_new = 0;
    for (int trial = 0; trial < 200; trial++) {
        cp_session_t a;
        cp_session_init(&a, cp_plat_vault_bdev());
        if (cp_session_unlock(&a, PW, strlen(PW)) != CP_OK) {
            CHECK(!"vault lost");
            break;
        }
        int before = (int)a.db.n_entries;
        char t[16];
        snprintf(t, sizeof(t), "t%03d", trial);
        add_entry(&a, t, "x");
        seed = seed * 1103515245u + 12345u; /* test-only PRNG, not for secrets */
        long cut = (long)(seed % 20000u);
        long ecut = (trial % 7 == 0) ? (long)(seed % 5u) : -1;
        sim_flash_fail_after(cut, ecut);
        int rc = cp_session_save(&a);
        cp_session_lock(&a);
        sim_power_cycle(); /* clears fault + RTC */
        cp_session_t b;
        cp_session_init(&b, cp_plat_vault_bdev());
        int urc = cp_session_unlock(&b, PW, strlen(PW));
        CHECK_EQ(urc, CP_OK);
        if (urc == CP_OK) {
            int after = (int)b.db.n_entries;
            CHECK(after == before || after == before + 1);
            if (rc == CP_OK) CHECK_EQ(after, before + 1);
            if (after == before) survived_old++;
            else survived_new++;
        }
        cp_session_lock(&b);
    }
    CHECK(survived_old > 0 && survived_new > 0);
    printf("  power-cut trials: %d kept previous, %d committed\n", survived_old, survived_new);
}

static void t_restore_previous(void)
{
    fresh();
    cp_session_t s;
    create(&s);
    add_entry(&s, "keep", "1");
    cp_session_save(&s);
    add_entry(&s, "oops", "2");
    cp_session_save(&s);
    CHECK_EQ(cp_session_restore_previous(&s), CP_OK);
    CHECK_EQ(s.state, CP_SES_LOCKED);
    CHECK_EQ(cp_session_unlock(&s, PW, strlen(PW)), CP_OK);
    CHECK_EQ(count_title(&s, "keep"), 1);
    CHECK_EQ(count_title(&s, "oops"), 0);
    cp_session_lock(&s);
}

static void t_export_import(void)
{
    fresh();
    cp_session_t s;
    create(&s);
    add_entry(&s, "exported", "sekrit");
    cp_session_save(&s);
    cp_memwriter_t m;
    cp_writer_t w = cp_memwriter(&m, 8u << 20);
    CHECK_EQ(cp_session_export(&s, &w), CP_OK);
    CHECK(m.len > 100 && cp_rd32(m.data) == 0x9AA2D903u); /* plain KDBX */
    /* change password, then import the old backup (old password) */
    CHECK_EQ(cp_session_change_password(&s, "new password 123", 16, 0), CP_OK);
    add_entry(&s, "after", "z");
    cp_session_save(&s);
    cp_memreader_t mr;
    cp_reader_t r = cp_memreader(&mr, m.data, m.len);
    CHECK_EQ(cp_session_import_prepare(&s, &r, "bad", 3), CP_ERR_AUTH);
    r = cp_memreader(&mr, m.data, m.len);
    CHECK_EQ(cp_session_import_prepare(&s, &r, PW, strlen(PW)), CP_OK);
    CHECK(s.import_ready);
    CHECK_EQ(cp_session_import_commit(&s), CP_OK);
    CHECK_EQ(count_title(&s, "exported"), 1);
    CHECK_EQ(count_title(&s, "after"), 0);
    cp_session_lock(&s);
    /* imported vault uses the backup's password */
    CHECK_EQ(cp_session_unlock(&s, "new password 123", 16), CP_ERR_AUTH);
    CHECK_EQ(cp_session_unlock(&s, PW, strlen(PW)), CP_OK);
    cp_session_lock(&s);
    cp_memwriter_free(&m);
    cp_lockpolicy_success();
}

static void t_lockpolicy(void)
{
    fresh();
    sim_use_virtual_time(true);
    cp_session_t s;
    create(&s);
    cp_session_lock(&s);
    for (int i = 0; i < 4; i++) CHECK_EQ(cp_session_unlock(&s, "bad", 3), CP_ERR_AUTH);
    CHECK_EQ(cp_lockpolicy_wait_s(), 0);
    CHECK_EQ(cp_session_unlock(&s, "bad", 3), CP_ERR_AUTH); /* 5th */
    CHECK_EQ(cp_lockpolicy_wait_s(), 30);
    CHECK_EQ(cp_session_unlock(&s, PW, strlen(PW)), CP_ERR_LOCKED_OUT);
    CHECK_EQ(cp_lockpolicy_failures(), 5); /* refused attempt not counted */
    /* reboot does not shorten the delay */
    sim_advance_ms(20000);
    cp_lockpolicy_init(NULL);
    CHECK_EQ(cp_lockpolicy_wait_s(), 30);
    sim_advance_ms(30000);
    CHECK_EQ(cp_lockpolicy_wait_s(), 0);
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(cp_session_unlock(&s, "bad", 3), CP_ERR_AUTH);
        sim_advance_ms(3600u * 1000u);
    }
    CHECK_EQ(cp_lockpolicy_failures(), 10);
    CHECK_EQ(cp_lockpolicy_delay_for(10), 300);
    CHECK_EQ(cp_lockpolicy_delay_for(15), 1800);
    CHECK_EQ(cp_lockpolicy_delay_for(25), 3600);
    /* counter survives power loss (persisted before KDF) */
    sim_power_cycle();
    cp_lockpolicy_init(NULL);
    CHECK_EQ(cp_lockpolicy_failures(), 10);
    sim_advance_ms(3600u * 1000u);
    CHECK_EQ(cp_session_unlock(&s, PW, strlen(PW)), CP_OK);
    CHECK_EQ(cp_lockpolicy_failures(), 0);
    cp_session_lock(&s);
    sim_use_virtual_time(false);
}

static void t_quickunlock(void)
{
    fresh();
    sim_set_device_key(false);
    cp_session_t s;
    create(&s);
    CHECK_EQ(cp_session_set_pin(&s, "1234", 4), CP_ERR_NOT_PROVISIONED); /* never emulated */
    cp_session_lock(&s);
    sim_set_device_key(true);
    fresh();
    create(&s);
    CHECK_EQ(cp_session_set_pin(&s, "12", 2), CP_ERR_ARG);
    CHECK_EQ(cp_session_set_pin(&s, "4821", 4), CP_OK);
    cp_session_lock(&s);
    CHECK(cp_qu_armed());
    CHECK_EQ(cp_session_unlock_pin(&s, "4821", 4), CP_OK);
    cp_session_lock(&s);
    for (int i = 0; i < CP_QU_MAX_ATTEMPTS - 1; i++) CHECK_EQ(cp_session_unlock_pin(&s, "0000", 4), CP_ERR_AUTH);
    CHECK_EQ(cp_session_unlock_pin(&s, "4821", 4), CP_OK); /* counter reset on success */
    cp_session_lock(&s);
    for (int i = 0; i < CP_QU_MAX_ATTEMPTS; i++) cp_session_unlock_pin(&s, "0000", 4);
    CHECK(!cp_qu_armed()); /* blob erased after 5 failures */
    CHECK_EQ(cp_session_unlock_pin(&s, "4821", 4), CP_ERR_STATE);
    CHECK_EQ(cp_session_unlock(&s, PW, strlen(PW)), CP_OK); /* master password still works */
    cp_session_set_pin(&s, "4821", 4);
    cp_session_lock(&s);
    sim_power_cycle(); /* battery removed: PIN gone */
    CHECK(!cp_qu_armed());
    sim_set_device_key(false);
}

static void t_factory_reset(void)
{
    fresh();
    cp_session_t s;
    create(&s);
    CHECK_EQ(cp_session_factory_reset(&s), CP_OK);
    CHECK_EQ(s.state, CP_SES_NO_VAULT);
    cp_session_t s2;
    cp_session_init(&s2, cp_plat_vault_bdev());
    CHECK_EQ(s2.state, CP_SES_NO_VAULT);
}

int main(void)
{
    sim_init(NULL);
    cp_rng_init();
    RUN(t_create_open);
    RUN(t_binding);
    RUN(t_corruption_fallback);
    RUN(t_power_loss_steps);
    RUN(t_power_loss_random);
    RUN(t_restore_previous);
    RUN(t_export_import);
    RUN(t_lockpolicy);
    RUN(t_quickunlock);
    RUN(t_factory_reset);
    CHECK_EQ(cp_secure_live_allocations(), 0);
    DONE();
}
