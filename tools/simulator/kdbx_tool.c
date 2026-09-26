/*
 * Host-only test utility for KDBX interoperability tests (tests/interop).
 * WARNING: `dump` prints secrets in clear text. Never build this for the device.
 *
 *   kdbx_tool dump <file.kdbx> <password>
 *   kdbx_tool create <file.kdbx> <password> [aes|chacha] [gzip|none] [argon2d|argon2id|aeskdf]
 *   kdbx_tool rewrite <in.kdbx> <password> <out.kdbx>
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cp/db.h"
#include "cp/kdbx.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "sim.h"

static uint8_t *slurp(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *b = malloc((size_t)n);
    if (fread(b, 1, (size_t)n, f) != (size_t)n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *len = (size_t)n;
    return b;
}

static int load(const char *path, const char *pw, cp_db_t *db, cp_kdbx_header_t *h, uint8_t T[32])
{
    size_t len;
    uint8_t *buf = slurp(path, &len);
    if (!buf) return CP_ERR_IO;
    cp_memreader_t m;
    cp_reader_t r = cp_memreader(&m, buf, len);
    int rc = cp_kdbx_read_header(&r, h);
    uint8_t comp[32];
    if (!rc) rc = cp_kdf_composite_password(pw, strlen(pw), comp);
    if (!rc) {
        /* host tool: allow any KDF memory by temporarily bypassing the device cap */
        rc = cp_kdf_derive(&h->kdf, comp, T);
    }
    if (!rc) rc = cp_db_init(db);
    if (!rc) rc = cp_kdbx_read_body(&r, h, T, db);
    free(buf);
    return rc;
}

static void print_str(const char *label, const char *s)
{
    printf("%s=%s\n", label, s ? s : "");
}

static char *gpath(const cp_db_t *db, int g, char *buf, size_t cap)
{
    if (g < 0) {
        buf[0] = 0;
        return buf;
    }
    char tmp[512];
    gpath(db, db->groups[g].parent, tmp, sizeof(tmp));
    snprintf(buf, cap, "%s/%s", tmp, db->groups[g].name ? db->groups[g].name : "");
    return buf;
}

static int cmp_entries(const void *a, const void *b, void *ctx);
static const cp_db_t *s_sort_db;
static int cmp_idx(const void *a, const void *b)
{
    return cmp_entries(a, b, (void *)s_sort_db);
}
static int cmp_entries(const void *a, const void *b, void *ctx)
{
    const cp_db_t *db = ctx;
    const cp_entry_t *x = &db->entries[*(const int *)a], *y = &db->entries[*(const int *)b];
    return strcmp(x->title ? x->title : "", y->title ? y->title : "");
}

static int dump(const char *path, const char *pw)
{
    cp_db_t db;
    cp_kdbx_header_t h;
    uint8_t T[32];
    int rc = load(path, pw, &db, &h, T);
    if (rc) {
        fprintf(stderr, "error %d %s\n", rc, cp_err_str(rc));
        return 1;
    }
    printf("version=%08x\ncipher=%d\ncompression=%u\nkdf=%d\n", h.version, h.cipher, h.compression, h.kdf.type);
    print_str("db.name", db.name);
    print_str("db.phrase", db.phrase);
    printf("report.history=%u\nreport.attachments=%u\nreport.custom_icons=%u\n", db.report.history_items,
           db.report.attachments, db.report.custom_icons);
    char gp[1024];
    for (uint32_t g = 0; g < db.n_groups; g++) printf("group=%s\n", gpath(&db, (int)g, gp, sizeof(gp)));
    int *order = malloc(sizeof(int) * (db.n_entries + 1));
    for (uint32_t i = 0; i < db.n_entries; i++) order[i] = (int)i;
    s_sort_db = &db;
    qsort(order, db.n_entries, sizeof(int), cmp_idx);
    char *buf = malloc(CP_MAX_FIELD_LEN + 1);
    for (uint32_t k = 0; k < db.n_entries; k++) {
        cp_entry_t *e = &db.entries[order[k]];
        printf("entry\n");
        printf("  group=%s\n", gpath(&db, e->group, gp, sizeof(gp)));
        printf("  title=%s\n  user=%s\n  url=%s\n  tags=%s\n", e->title ? e->title : "", e->user ? e->user : "",
               e->url ? e->url : "", e->tags ? e->tags : "");
        cp_db_pstr_get(&db, &e->pass, buf, CP_MAX_FIELD_LEN + 1);
        printf("  password=%s\n", buf);
        cp_db_pstr_get(&db, &e->notes, buf, CP_MAX_FIELD_LEN + 1);
        printf("  notes=%s\n", buf);
        printf("  favorite=%d\n", cp_db_entry_is_favorite(e));
        for (int f = 0; f < e->n_fields; f++) {
            if (e->fields[f].is_protected) {
                cp_db_pstr_get(&db, &e->fields[f].prot, buf, CP_MAX_FIELD_LEN + 1);
                printf("  field[%s]*=%s\n", e->fields[f].key, buf);
            } else {
                printf("  field[%s]=%s\n", e->fields[f].key, e->fields[f].plain ? e->fields[f].plain : "");
            }
        }
    }
    free(buf);
    free(order);
    cp_db_wipe(&db);
    cp_kdbx_header_free(&h);
    return 0;
}

static int write_file(const char *path, cp_db_t *db, const cp_kdf_params_t *k, const uint8_t T[32],
                      const cp_kdbx_write_opts_t *o)
{
    cp_memwriter_t m;
    cp_writer_t w = cp_memwriter(&m, 64u << 20);
    int rc = cp_kdbx_write(&w, db, k, T, o);
    if (!rc) {
        FILE *f = fopen(path, "wb");
        if (!f || fwrite(m.data, 1, m.len, f) != m.len) rc = CP_ERR_IO;
        if (f) fclose(f);
    }
    cp_memwriter_free(&m);
    return rc;
}

static int create(const char *path, const char *pw, int argc, char **argv)
{
    cp_kdbx_write_opts_t o = {CP_CIPHER_AES256_CBC, true};
    cp_kdf_type_t kt = CP_KDF_ARGON2D;
    for (int i = 0; i < argc; i++) {
        if (!strcmp(argv[i], "chacha")) o.cipher = CP_CIPHER_CHACHA20;
        if (!strcmp(argv[i], "none")) o.compress = false;
        if (!strcmp(argv[i], "argon2id")) kt = CP_KDF_ARGON2ID;
        if (!strcmp(argv[i], "aeskdf")) kt = CP_KDF_AES;
    }
    cp_db_t db;
    cp_kdf_params_t k;
    uint8_t comp[32], T[32];
    int rc = cp_db_init(&db);
    if (!rc) rc = cp_db_create_default(&db, "Interop <Test> & \"DB\"");
    if (!rc) rc = cp_db_set_str(&db, &db.phrase, "blue falcon", 11);
    /* groups: 0 root, 1 Personal, 2 Work, 3 Banking, 4 Email, 5 Other */
    int sub;
    if (!rc) rc = cp_db_group_add(&db, 2, "Servers", &sub);
    struct {
        int g;
        const char *title, *user, *pass, *url, *notes, *tags;
    } E[] = {
        {1, "Google", "alice@example.com", "Xk7p-Q2#m!9zL", "https://google.com", "Recovery codes:\n1234 5678", "Favorite"},
        {3, "HDFC Bank", "alice1990", "p@$$w0rd<&>\"'", "https://hdfcbank.com", "", "bank;Favorite"},
        {4, "Mail – ünïcödé ✓", "ålice", "パスワード🔑", "", "multi\nline\nnotes", ""},
        {sub, "db01 root", "root", "", "ssh://db01", "", "ops"},
        {0, "Root entry", "", "rootpw", "", "", ""},
    };
    for (size_t i = 0; !rc && i < sizeof(E) / sizeof(E[0]); i++) {
        int idx;
        rc = cp_db_entry_add(&db, E[i].g, &idx);
        cp_entry_t *e = &db.entries[idx];
        if (!rc) rc = cp_db_set_str(&db, &e->title, E[i].title, strlen(E[i].title));
        if (!rc) rc = cp_db_set_str(&db, &e->user, E[i].user, strlen(E[i].user));
        if (!rc) rc = cp_db_set_str(&db, &e->url, E[i].url, strlen(E[i].url));
        if (!rc) rc = cp_db_set_str(&db, &e->tags, E[i].tags, strlen(E[i].tags));
        if (!rc) rc = cp_db_pstr_set(&db, &e->pass, E[i].pass, strlen(E[i].pass));
        if (!rc) rc = cp_db_pstr_set(&db, &e->notes, E[i].notes, strlen(E[i].notes));
        if (!rc && i == 0) rc = cp_db_field_set(&db, e, "otp", "otpauth://totp/x?secret=JBSWY3DPEHPK3PXP", 40, true);
        if (!rc && i == 0) rc = cp_db_field_set(&db, e, "Recovery email", "bob@example.com", 15, false);
    }
    if (!rc) rc = cp_kdf_default_params(&k, kt);
    if (!rc && kt != CP_KDF_AES) {
        k.memory = 1024 * 1024;
        k.iterations = 2;
    } else if (!rc) {
        k.aes_rounds = 1000;
    }
    if (!rc) rc = cp_kdf_composite_password(pw, strlen(pw), comp);
    if (!rc) rc = cp_kdf_derive(&k, comp, T);
    if (!rc) rc = write_file(path, &db, &k, T, &o);
    cp_db_wipe(&db);
    if (rc) fprintf(stderr, "error %d %s\n", rc, cp_err_str(rc));
    return rc ? 1 : 0;
}

static int rewrite(const char *in, const char *pw, const char *out)
{
    cp_db_t db;
    cp_kdbx_header_t h;
    uint8_t T[32];
    int rc = load(in, pw, &db, &h, T);
    if (!rc) rc = write_file(out, &db, &h.kdf, T, NULL);
    if (rc) fprintf(stderr, "error %d %s\n", rc, cp_err_str(rc));
    if (db.open) cp_db_wipe(&db);
    cp_kdbx_header_free(&h);
    return rc ? 1 : 0;
}

int main(int argc, char **argv)
{
    sim_init(NULL);
    cp_rng_init();
    if (argc >= 4 && !strcmp(argv[1], "dump")) return dump(argv[2], argv[3]);
    if (argc >= 4 && !strcmp(argv[1], "create")) return create(argv[2], argv[3], argc - 4, argv + 4);
    if (argc >= 5 && !strcmp(argv[1], "rewrite")) return rewrite(argv[2], argv[3], argv[4]);
    fprintf(stderr, "usage: kdbx_tool dump|create|rewrite ...\n");
    return 2;
}
