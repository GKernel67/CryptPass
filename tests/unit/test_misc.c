/*
 * USB framing (incl. fuzz), power/thermal policy, KDBX parser robustness.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/io.h"
#include "cp/kdbx.h"
#include "cp/policy.h"
#include "cp/rng.h"
#include "cp/xfer.h"
#include "cptest.h"
#include "sim.h"

static void t_xfer(void)
{
    uint8_t buf[CP_XFER_MAX_PAYLOAD + CP_XFER_OVERHEAD];
    uint8_t pl[100];
    for (int i = 0; i < 100; i++) pl[i] = (uint8_t)i;
    int n = cp_xfer_encode(CP_X_IMPORT_CHUNK, 7, pl, 100, buf, sizeof(buf));
    CHECK_EQ(n, 110);
    /* known answer shared with tools/cryptpass_cli.py --selftest */
    uint8_t kat[16];
    CHECK_EQ(cp_xfer_encode(0x21, 7, (const uint8_t *)"abc", 3, kat, sizeof(kat)), 13);
    static const uint8_t KAT[13] = {0x43, 0x50, 0x21, 0x07, 0x03, 0x00, 0x61, 0x62, 0x63, 0xee, 0x3f, 0x66, 0x64};
    CHECK(!memcmp(kat, KAT, 13));
    cp_xfer_parser_t *p = malloc(sizeof(*p));
    cp_xfer_parser_init(p);
    int got = 0;
    /* garbage before frame, then frame */
    const uint8_t noise[] = {'C', 'x', 'C', 'C', 'P', 0xFF, 0xFF, 0xFF, 0xFF};
    for (size_t i = 0; i < sizeof(noise); i++) got += cp_xfer_parse_byte(p, noise[i]);
    for (int i = 0; i < n; i++) got += cp_xfer_parse_byte(p, buf[i]);
    CHECK_EQ(got, 1);
    CHECK_EQ(p->f.type, CP_X_IMPORT_CHUNK);
    CHECK_EQ(p->f.seq, 7);
    CHECK_EQ(p->f.len, 100);
    CHECK(!memcmp(p->f.payload, pl, 100));
    /* corrupted CRC dropped */
    buf[20] ^= 1;
    got = 0;
    for (int i = 0; i < n; i++) got += cp_xfer_parse_byte(p, buf[i]);
    CHECK_EQ(got, 0);
    CHECK(p->bad_frames >= 1);
    /* oversize length rejected */
    CHECK_EQ(cp_xfer_encode(1, 0, pl, CP_XFER_MAX_PAYLOAD + 1, buf, sizeof(buf)), CP_ERR_ARG);
    uint8_t hdr[] = {'C', 'P', 0x21, 0, 0xFF, 0xFF};
    for (size_t i = 0; i < sizeof(hdr); i++) cp_xfer_parse_byte(p, hdr[i]);
    CHECK_EQ(p->state, 0);
    /* fuzz: random bytes never crash, rarely produce frames */
    int frames = 0;
    for (int i = 0; i < 2000000; i++) {
        uint8_t b;
        cp_rng_bytes(&b, 1);
        frames += cp_xfer_parse_byte(p, (i % 97 == 0) ? 'C' : (i % 97 == 1) ? 'P' : b);
    }
    CHECK(frames < 5);
    free(p);
}

static void t_policy(void)
{
    cp_power_info_t pi = {.valid = true, .soc_pct = 50, .vbat_mv = 3800, .batt_temp_c10 = 250, .die_temp_c10 = 400};
    cp_policy_state_t st = {0};
    cp_policy_actions_t a;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.charge_enable && a.backlight_cap == 100 && !a.lock_now && a.allow_update);
    pi.soc_pct = 15;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.warn_low && !a.allow_update);
    cp_policy_eval(&pi, &st, &a);
    CHECK(!a.warn_low); /* edge-triggered */
    pi.soc_pct = 5;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.warn_critical);
    pi.soc_pct = 3;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.shutdown_now && a.lock_now);
    pi.usb_present = true;
    cp_policy_eval(&pi, &st, &a);
    CHECK(!a.shutdown_now && a.allow_update);
    /* thermal hysteresis */
    pi.batt_temp_c10 = 510;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.backlight_cap == 30 && a.charge_enable);
    pi.batt_temp_c10 = 560;
    cp_policy_eval(&pi, &st, &a);
    CHECK(!a.charge_enable);
    pi.batt_temp_c10 = 480;
    cp_policy_eval(&pi, &st, &a);
    CHECK(!a.charge_enable && a.backlight_cap == 30); /* hysteresis holds */
    pi.batt_temp_c10 = 440;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.charge_enable && a.backlight_cap == 100);
    pi.usb_present = false;
    pi.soc_pct = 60;
    pi.batt_temp_c10 = 660;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.shutdown_now);
    pi.batt_temp_c10 = 250;
    pi.die_temp_c10 = 860;
    cp_policy_eval(&pi, &st, &a);
    CHECK(a.shutdown_now);
}

/* Feed random mutations of a valid KDBX header/body into the parser: must never
 * crash or leak and must reject with an error (ASan/UBSan catch memory bugs). */
static void t_kdbx_fuzz(void)
{
    FILE *f = popen("./kdbx_tool create /tmp/cp_fuzz.kdbx fuzz none 2>&1", "r");
    if (f) pclose(f);
    f = fopen("/tmp/cp_fuzz.kdbx", "rb");
    CHECK(f != NULL);
    if (!f) return;
    uint8_t *data = malloc(1 << 20);
    size_t len = fread(data, 1, 1 << 20, f);
    fclose(f);
    uint8_t *mut = malloc(len);
    int accepted = 0;
    for (int iter = 0; iter < 3000; iter++) {
        memcpy(mut, data, len);
        uint32_t r;
        int flips = 1 + iter % 4;
        for (int k = 0; k < flips; k++) {
            cp_rng_uniform((uint32_t)(iter < 1500 ? 300 : len), &r); /* header-heavy first */
            uint32_t b;
            cp_rng_uniform(256, &b);
            mut[r] ^= (uint8_t)(b | 1);
        }
        size_t tl = len;
        if (iter % 10 == 0) {
            cp_rng_uniform((uint32_t)len, &r);
            tl = r;
        }
        cp_memreader_t m;
        cp_reader_t rd = cp_memreader(&m, mut, tl);
        cp_kdbx_header_t h;
        if (cp_kdbx_read_header(&rd, &h) == CP_OK) {
            /* Header parsed: the body must still be rejected without the right key */
            uint8_t T[32] = {0};
            if (cp_kdbx_read_body(&rd, &h, T, NULL) == CP_OK) accepted++;
            cp_kdbx_header_free(&h);
        }
    }
    CHECK_EQ(accepted, 0);
    free(mut);
    free(data);
    remove("/tmp/cp_fuzz.kdbx");
}

int main(void)
{
    sim_init(NULL);
    cp_rng_init();
    RUN(t_xfer);
    RUN(t_policy);
    RUN(t_kdbx_fuzz);
    DONE();
}
