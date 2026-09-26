/*
 * KDBX 4.0 streaming writer.
 *
 * model -> XML (buffered) -> gzip -> AES-256-CBC/ChaCha20 -> HMAC blocks -> writer
 *
 * Fresh master seed, encryption IV and inner-stream key are generated for
 * every write. KDF parameters (and therefore T) are supplied by the caller so
 * saving does not re-run the KDF.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/io.h"
#include "cp/platform.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "gz.h"
#include "kdbx_int.h"
#include "mbedtls/chacha20.h"

#define XBUF 4096

typedef struct {
    cp_writer_t *out;
    /* block stage */
    uint8_t *block;
    size_t block_len;
    uint64_t block_idx;
    uint8_t hmac_base[64];
    /* cipher stage */
    cp_cipher_ctx cipher;
    bool cipher_init;
    uint8_t *cbuf; /* XBUF + 32 */
    /* gzip stage */
    cp_gzip_t *gz;
    /* xml buffer */
    uint8_t *xbuf;
    size_t xlen;
    /* inner stream */
    mbedtls_chacha20_context inner;
    bool inner_init;
    /* scratch for protected values */
    char *scratch;   /* CP_MAX_FIELD_LEN + 1 */
    char *b64;       /* base64 of scratch */
    cp_db_t *db;
    int rc;
} wr_t;

/* -------------------------------------------------------------- stages */

static int emit_block(wr_t *w)
{
    uint8_t bkey[64], mac[32], ib[12];
    cp_hmac_ctx hc;
    cp_wr64(ib, w->block_idx);
    cp_wr32(ib + 8, (uint32_t)w->block_len);
    int rc = cp_kdbx_block_key(w->block_idx, w->hmac_base, bkey);
    if (!rc) rc = cp_hmac_start(&hc, bkey, 64);
    if (!rc) rc = cp_hmac_update(&hc, ib, 12);
    if (!rc && w->block_len) rc = cp_hmac_update(&hc, w->block, w->block_len);
    if (!rc) rc = cp_hmac_finish(&hc, mac);
    cp_memzero(bkey, sizeof(bkey));
    if (rc) return rc;
    CP_TRY(w->out->write(w->out->ctx, mac, 32));
    CP_TRY(w->out->write(w->out->ctx, ib + 8, 4));
    if (w->block_len) CP_TRY(w->out->write(w->out->ctx, w->block, w->block_len));
    w->block_idx++;
    w->block_len = 0;
    return CP_OK;
}

static int block_feed(wr_t *w, const uint8_t *p, size_t n)
{
    while (n) {
        size_t take = CP_MIN(n, CP_KDBX_WRITE_BLOCK - w->block_len);
        memcpy(w->block + w->block_len, p, take);
        w->block_len += take;
        p += take;
        n -= take;
        if (w->block_len == CP_KDBX_WRITE_BLOCK) CP_TRY(emit_block(w));
    }
    return CP_OK;
}

static int cipher_feed(void *ctx, const uint8_t *p, size_t n)
{
    wr_t *w = (wr_t *)ctx;
    while (n) {
        size_t take = CP_MIN(n, (size_t)XBUF);
        size_t ol = 0;
        CP_TRY(cp_cipher_update(&w->cipher, p, take, w->cbuf, &ol));
        if (ol) CP_TRY(block_feed(w, w->cbuf, ol));
        p += take;
        n -= take;
    }
    return CP_OK;
}

static int payload_feed(wr_t *w, const uint8_t *p, size_t n)
{
    if (w->gz) return cp_gzip_feed(w->gz, p, n);
    return cipher_feed(w, p, n);
}

static int xflush(wr_t *w)
{
    if (!w->xlen) return CP_OK;
    int rc = payload_feed(w, w->xbuf, w->xlen);
    cp_memzero(w->xbuf, w->xlen);
    w->xlen = 0;
    return rc;
}

static int xraw(wr_t *w, const char *s, size_t n)
{
    while (n) {
        size_t take = CP_MIN(n, XBUF - w->xlen);
        memcpy(w->xbuf + w->xlen, s, take);
        w->xlen += take;
        s += take;
        n -= take;
        if (w->xlen == XBUF) CP_TRY(xflush(w));
    }
    return CP_OK;
}

static int xs(wr_t *w, const char *s)
{
    return xraw(w, s, strlen(s));
}

/* XML-escape text; drops characters not allowed in XML 1.0. */
static int xesc(wr_t *w, const char *s, size_t n)
{
    size_t start = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        const char *rep = NULL;
        switch (c) {
        case '&': rep = "&amp;"; break;
        case '<': rep = "&lt;"; break;
        case '>': rep = "&gt;"; break;
        case '"': rep = "&quot;"; break;
        case '\'': rep = "&apos;"; break;
        default:
            if (c < 0x20 && c != '\t' && c != '\n' && c != '\r') rep = "";
        }
        if (rep) {
            CP_TRY(xraw(w, s + start, i - start));
            CP_TRY(xs(w, rep));
            start = i + 1;
        }
    }
    return xraw(w, s + start, n - start);
}

static int xtag(wr_t *w, const char *tag, const char *val)
{
    CP_TRY(xs(w, "<"));
    CP_TRY(xs(w, tag));
    if (!val || !*val) return xs(w, "/>");
    CP_TRY(xs(w, ">"));
    CP_TRY(xesc(w, val, strlen(val)));
    CP_TRY(xs(w, "</"));
    CP_TRY(xs(w, tag));
    return xs(w, ">");
}

static int xtag_int(wr_t *w, const char *tag, long v)
{
    char b[24];
    snprintf(b, sizeof(b), "%ld", v);
    return xtag(w, tag, b);
}

static int xtag_time(wr_t *w, const char *tag, int64_t t)
{
    char b[16];
    cp_kdbx_format_time(t, b);
    return xtag(w, tag, b);
}

static int xtag_uuid(wr_t *w, const char *tag, const uint8_t u[16])
{
    char b[32];
    cp_b64_encode(u, 16, b);
    return xtag(w, tag, b);
}

static int xtimes(wr_t *w, const cp_times_t *t)
{
    CP_TRY(xs(w, "<Times>"));
    CP_TRY(xtag_time(w, "CreationTime", t->created));
    CP_TRY(xtag_time(w, "LastModificationTime", t->modified));
    CP_TRY(xtag_time(w, "LastAccessTime", t->accessed));
    CP_TRY(xtag_time(w, "ExpiryTime", t->expiry));
    CP_TRY(xtag(w, "Expires", t->expires ? "True" : "False"));
    CP_TRY(xtag_int(w, "UsageCount", (long)t->usage));
    CP_TRY(xtag_time(w, "LocationChanged", t->loc_changed));
    return xs(w, "</Times>\n");
}

static int xstring_plain(wr_t *w, const char *key, const char *val)
{
    CP_TRY(xs(w, "<String>"));
    CP_TRY(xtag(w, "Key", key));
    CP_TRY(xtag(w, "Value", val));
    return xs(w, "</String>\n");
}

/* Protected value: decrypt from RAM protection, XOR with inner stream, base64. */
static int xstring_prot(wr_t *w, const char *key, const cp_pstr_t *p)
{
    CP_TRY(xs(w, "<String>"));
    CP_TRY(xtag(w, "Key", key));
    int n = cp_db_pstr_get(w->db, p, w->scratch, CP_MAX_FIELD_LEN + 1);
    if (n < 0) return n;
    int rc = CP_OK;
    if (n > 0) {
        rc = mbedtls_chacha20_update(&w->inner, (size_t)n, (const uint8_t *)w->scratch, (uint8_t *)w->scratch)
                 ? CP_ERR_CRYPTO
                 : CP_OK;
        if (!rc) {
            size_t bl = cp_b64_encode((const uint8_t *)w->scratch, (size_t)n, w->b64);
            rc = xs(w, "<Value Protected=\"True\">");
            if (!rc) rc = xraw(w, w->b64, bl);
            if (!rc) rc = xs(w, "</Value>");
            cp_memzero(w->b64, bl);
        }
    } else {
        rc = xs(w, "<Value Protected=\"True\"/>");
    }
    cp_memzero(w->scratch, (size_t)(n > 0 ? n : 0) + 1);
    if (rc) return rc;
    return xs(w, "</String>\n");
}

/* ----------------------------------------------------------------- model */

static int write_entry(wr_t *w, const cp_entry_t *e)
{
    CP_TRY(xs(w, "<Entry>"));
    CP_TRY(xtag_uuid(w, "UUID", e->uuid));
    CP_TRY(xtag_int(w, "IconID", e->icon));
    CP_TRY(xtag(w, "ForegroundColor", NULL));
    CP_TRY(xtag(w, "BackgroundColor", NULL));
    CP_TRY(xtag(w, "OverrideURL", NULL));
    CP_TRY(xtag(w, "Tags", e->tags));
    CP_TRY(xtimes(w, &e->times));
    for (int i = 0; i < e->n_fields; i++) {
        const cp_field_t *f = &e->fields[i];
        if (f->is_protected) CP_TRY(xstring_prot(w, f->key, &f->prot));
        else CP_TRY(xstring_plain(w, f->key, f->plain));
    }
    CP_TRY(xstring_prot(w, "Notes", &e->notes));
    CP_TRY(xstring_prot(w, "Password", &e->pass));
    CP_TRY(xstring_plain(w, "Title", e->title));
    CP_TRY(xstring_plain(w, "URL", e->url));
    CP_TRY(xstring_plain(w, "UserName", e->user));
    CP_TRY(xs(w, "<AutoType><Enabled>True</Enabled><DataTransferObfuscation>0</DataTransferObfuscation></AutoType>"));
    CP_TRY(xs(w, "<History/>"));
    return xs(w, "</Entry>\n");
}

typedef struct {
    uint16_t *entry_order; /* entries grouped by group index */
    uint32_t *entry_start; /* n_groups + 1 */
} order_t;

static int write_group(wr_t *w, const order_t *o, int gi, int depth)
{
    if (depth > (int)CP_MAX_GROUP_DEPTH) return CP_ERR_LIMIT;
    const cp_group_t *g = &w->db->groups[gi];
    static const uint8_t zero[16] = {0};
    CP_TRY(xs(w, "<Group>"));
    CP_TRY(xtag_uuid(w, "UUID", g->uuid));
    CP_TRY(xtag(w, "Name", g->name));
    CP_TRY(xtag(w, "Notes", g->notes));
    CP_TRY(xtag_int(w, "IconID", g->icon));
    CP_TRY(xtimes(w, &g->times));
    CP_TRY(xtag(w, "IsExpanded", g->expanded ? "True" : "False"));
    CP_TRY(xtag(w, "DefaultAutoTypeSequence", NULL));
    CP_TRY(xtag(w, "EnableAutoType", "null"));
    CP_TRY(xtag(w, "EnableSearching", "null"));
    CP_TRY(xtag_uuid(w, "LastTopVisibleEntry", zero));
    CP_TRY(xs(w, "\n"));
    for (uint32_t k = o->entry_start[gi]; k < o->entry_start[gi + 1]; k++)
        CP_TRY(write_entry(w, &w->db->entries[o->entry_order[k]]));
    for (uint32_t c = 0; c < w->db->n_groups; c++)
        if (w->db->groups[c].parent == gi) CP_TRY(write_group(w, o, (int)c, depth + 1));
    return xs(w, "</Group>\n");
}

static int write_xml(wr_t *w)
{
    cp_db_t *db = w->db;
    static const uint8_t zero[16] = {0};
    int64_t now = cp_plat_unix_time();
    CP_TRY(xs(w, "<?xml version=\"1.0\" encoding=\"utf-8\" standalone=\"yes\"?>\n<KeePassFile>\n<Meta>"));
    CP_TRY(xtag(w, "Generator", "CryptPass"));
    CP_TRY(xtag(w, "DatabaseName", db->name));
    CP_TRY(xtag_time(w, "DatabaseNameChanged", db->name_changed));
    CP_TRY(xtag(w, "DatabaseDescription", db->description));
    CP_TRY(xtag_time(w, "DatabaseDescriptionChanged", db->desc_changed));
    CP_TRY(xtag(w, "DefaultUserName", db->default_user));
    CP_TRY(xtag_time(w, "DefaultUserNameChanged", db->user_changed));
    CP_TRY(xtag_int(w, "MaintenanceHistoryDays", 365));
    CP_TRY(xtag(w, "Color", NULL));
    CP_TRY(xtag_time(w, "MasterKeyChanged", db->key_changed));
    CP_TRY(xtag_int(w, "MasterKeyChangeRec", -1));
    CP_TRY(xtag_int(w, "MasterKeyChangeForce", -1));
    CP_TRY(xs(w, "<MemoryProtection><ProtectTitle>False</ProtectTitle><ProtectUserName>False</ProtectUserName>"
                 "<ProtectPassword>True</ProtectPassword><ProtectURL>False</ProtectURL>"
                 "<ProtectNotes>True</ProtectNotes></MemoryProtection>"));
    CP_TRY(xtag(w, "RecycleBinEnabled", "False"));
    CP_TRY(xtag_uuid(w, "RecycleBinUUID", zero));
    CP_TRY(xtag_time(w, "RecycleBinChanged", now));
    CP_TRY(xtag_uuid(w, "EntryTemplatesGroup", zero));
    CP_TRY(xtag_time(w, "EntryTemplatesGroupChanged", now));
    CP_TRY(xtag_int(w, "HistoryMaxItems", 10));
    CP_TRY(xtag_int(w, "HistoryMaxSize", 6291456));
    CP_TRY(xtag_uuid(w, "LastSelectedGroup", zero));
    CP_TRY(xtag_uuid(w, "LastTopVisibleGroup", zero));
    if (db->phrase && *db->phrase) {
        CP_TRY(xs(w, "<CustomData><Item>"));
        CP_TRY(xtag(w, "Key", "cryptpass.phrase"));
        CP_TRY(xtag(w, "Value", db->phrase));
        CP_TRY(xs(w, "</Item></CustomData>"));
    }
    CP_TRY(xs(w, "</Meta>\n<Root>\n"));

    /* Counting sort of entries by group. */
    order_t o = {0};
    o.entry_order = (uint16_t *)cp_plat_alloc_large((db->n_entries + 1) * sizeof(uint16_t));
    o.entry_start = (uint32_t *)cp_plat_alloc_large((db->n_groups + 2) * sizeof(uint32_t));
    int rc = (o.entry_order && o.entry_start) ? CP_OK : CP_ERR_NOMEM;
    if (!rc) {
        memset(o.entry_start, 0, (db->n_groups + 2) * sizeof(uint32_t));
        for (uint32_t i = 0; i < db->n_entries; i++) o.entry_start[db->entries[i].group + 1]++;
        for (uint32_t g = 0; g < db->n_groups; g++) o.entry_start[g + 1] += o.entry_start[g];
        uint32_t *fill = (uint32_t *)cp_plat_alloc_large((db->n_groups + 1) * sizeof(uint32_t));
        if (!fill) rc = CP_ERR_NOMEM;
        else {
            memcpy(fill, o.entry_start, (db->n_groups + 1) * sizeof(uint32_t));
            for (uint32_t i = 0; i < db->n_entries; i++) o.entry_order[fill[db->entries[i].group]++] = (uint16_t)i;
            cp_plat_free_large(fill);
        }
    }
    if (!rc) {
        /* Exactly one root group (index 0 by construction). */
        if (db->n_groups == 0 || db->groups[0].parent != -1) rc = CP_ERR_STATE;
        else rc = write_group(w, &o, 0, 0);
    }
    cp_plat_free_large(o.entry_order);
    cp_plat_free_large(o.entry_start);
    if (rc) return rc;

    CP_TRY(xs(w, "<DeletedObjects>"));
    for (uint32_t i = 0; i < db->n_deleted; i++) {
        CP_TRY(xs(w, "<DeletedObject>"));
        CP_TRY(xtag_uuid(w, "UUID", db->deleted[i].uuid));
        CP_TRY(xtag_time(w, "DeletionTime", db->deleted[i].when));
        CP_TRY(xs(w, "</DeletedObject>"));
    }
    CP_TRY(xs(w, "</DeletedObjects>\n</Root>\n</KeePassFile>\n"));
    return xflush(w);
}

/* ------------------------------------------------------------------ main */

static int hdr_field(uint8_t *b, size_t *o, size_t cap, uint8_t id, const void *v, uint32_t n)
{
    if (*o + 5 + n > cap) return CP_ERR_LIMIT;
    b[(*o)++] = id;
    cp_wr32(b + *o, n);
    *o += 4;
    if (n) memcpy(b + *o, v, n);
    *o += n;
    return CP_OK;
}

int cp_kdbx_write(cp_writer_t *out, cp_db_t *db, const cp_kdf_params_t *kdf, const uint8_t T[32],
                  const cp_kdbx_write_opts_t *opts)
{
    cp_kdbx_write_opts_t def = {CP_CIPHER_AES256_CBC, true};
    if (!opts) opts = &def;
    wr_t *w = (wr_t *)cp_plat_alloc_internal(sizeof(wr_t));
    if (!w) return CP_ERR_NOMEM;
    memset(w, 0, sizeof(*w));
    w->out = out;
    w->db = db;
    uint8_t hdr[512];
    uint8_t master_seed[32], iv[16], cipher_key[32], inner_key[64], bkey[64], hash[32], mac[32], ih[64];
    uint32_t iv_len = opts->cipher == CP_CIPHER_CHACHA20 ? 12 : 16;
    size_t o = 0;
    int rc;

    w->block = (uint8_t *)cp_plat_alloc_large(CP_KDBX_WRITE_BLOCK);
    w->cbuf = (uint8_t *)cp_plat_alloc_large(XBUF + 32);
    w->xbuf = (uint8_t *)cp_plat_alloc_large(XBUF);
    w->scratch = (char *)cp_plat_alloc_large(CP_MAX_FIELD_LEN + 1);
    w->b64 = (char *)cp_plat_alloc_large(cp_b64_enc_len(CP_MAX_FIELD_LEN) + 1);
    if (!w->block || !w->cbuf || !w->xbuf || !w->scratch || !w->b64) {
        rc = CP_ERR_NOMEM;
        goto out;
    }
    rc = cp_rng_bytes(master_seed, 32);
    if (!rc) rc = cp_rng_bytes(iv, iv_len);
    if (!rc) rc = cp_rng_bytes(inner_key, 64);
    if (rc) goto out;

    /* ---- outer header ---- */
    uint32_t comp = opts->compress ? 1 : 0;
    uint8_t c4[4];
    cp_wr32(hdr, CP_KDBX_SIG1);
    cp_wr32(hdr + 4, CP_KDBX_SIG2);
    cp_wr32(hdr + 8, CP_KDBX_VERSION_40);
    o = 12;
    cp_wr32(c4, comp);
    uint8_t vd[256];
    int vdl = cp_vardict_write_kdf(kdf, vd, sizeof(vd));
    if (vdl < 0) {
        rc = vdl;
        goto out;
    }
    rc = hdr_field(hdr, &o, sizeof(hdr), HF_CIPHER_ID,
                   opts->cipher == CP_CIPHER_CHACHA20 ? CP_UUID_CHACHA20 : CP_UUID_AES256, 16);
    if (!rc) rc = hdr_field(hdr, &o, sizeof(hdr), HF_COMPRESSION, c4, 4);
    if (!rc) rc = hdr_field(hdr, &o, sizeof(hdr), HF_MASTER_SEED, master_seed, 32);
    if (!rc) rc = hdr_field(hdr, &o, sizeof(hdr), HF_ENCRYPTION_IV, iv, iv_len);
    if (!rc) rc = hdr_field(hdr, &o, sizeof(hdr), HF_KDF_PARAMS, vd, (uint32_t)vdl);
    if (!rc) rc = hdr_field(hdr, &o, sizeof(hdr), HF_END, "\r\n\r\n", 4);
    if (rc) goto out;

    rc = cp_kdbx_keys(master_seed, T, cipher_key, w->hmac_base);
    if (!rc) rc = cp_sha256(hdr, o, hash);
    if (!rc) rc = cp_kdbx_block_key(UINT64_MAX, w->hmac_base, bkey);
    if (!rc) rc = cp_hmac_sha256(bkey, 64, hdr, o, mac);
    if (!rc) rc = out->write(out->ctx, hdr, o);
    if (!rc) rc = out->write(out->ctx, hash, 32);
    if (!rc) rc = out->write(out->ctx, mac, 32);
    if (rc) goto out;

    /* ---- payload pipeline ---- */
    rc = cp_cipher_start(&w->cipher, opts->cipher, true, cipher_key, iv, iv_len);
    if (rc) goto out;
    w->cipher_init = true;
    if (opts->compress) {
        w->gz = cp_gzip_new(cipher_feed, w);
        if (!w->gz) {
            rc = CP_ERR_NOMEM;
            goto out;
        }
    }
    /* inner stream: ChaCha20 keyed by SHA-512(inner_key) */
    rc = cp_sha512(inner_key, 64, ih);
    if (rc) goto out;
    mbedtls_chacha20_init(&w->inner);
    w->inner_init = true;
    if (mbedtls_chacha20_setkey(&w->inner, ih) || mbedtls_chacha20_starts(&w->inner, ih + 32, 0)) {
        rc = CP_ERR_CRYPTO;
        goto out;
    }
    /* inner header */
    {
        uint8_t ihdr[5 + 4 + 5 + 64 + 5];
        size_t io = 0;
        uint8_t sid[4];
        cp_wr32(sid, INNER_STREAM_CHACHA20);
        hdr_field(ihdr, &io, sizeof(ihdr), IH_STREAM_ID, sid, 4);
        hdr_field(ihdr, &io, sizeof(ihdr), IH_STREAM_KEY, inner_key, 64);
        hdr_field(ihdr, &io, sizeof(ihdr), IH_END, NULL, 0);
        rc = payload_feed(w, ihdr, io);
        cp_memzero(ihdr, sizeof(ihdr));
        if (rc) goto out;
    }
    rc = write_xml(w);
    if (rc) goto out;
    if (w->gz) {
        rc = cp_gzip_finish(w->gz);
        if (rc) goto out;
    }
    {
        size_t fl = 0;
        rc = cp_cipher_finish(&w->cipher, w->cbuf, &fl);
        if (!rc && fl) rc = block_feed(w, w->cbuf, fl);
        if (rc) goto out;
    }
    if (w->block_len) {
        rc = emit_block(w);
        if (rc) goto out;
    }
    rc = emit_block(w); /* terminating empty block */
out:
    cp_memzero(master_seed, sizeof(master_seed));
    cp_memzero(cipher_key, sizeof(cipher_key));
    cp_memzero(inner_key, sizeof(inner_key));
    cp_memzero(ih, sizeof(ih));
    cp_memzero(bkey, sizeof(bkey));
    if (w->cipher_init) cp_cipher_free(&w->cipher);
    if (w->inner_init) mbedtls_chacha20_free(&w->inner);
    if (w->gz) cp_gzip_free(w->gz);
    cp_large_free_wipe(w->block, CP_KDBX_WRITE_BLOCK);
    cp_large_free_wipe(w->cbuf, XBUF + 32);
    cp_large_free_wipe(w->xbuf, XBUF);
    cp_large_free_wipe(w->scratch, CP_MAX_FIELD_LEN + 1);
    cp_large_free_wipe(w->b64, cp_b64_enc_len(CP_MAX_FIELD_LEN) + 1);
    cp_memzero(w, sizeof(*w));
    cp_plat_free_internal(w);
    return rc;
}
