/*
 * KDBX 4 streaming reader.
 *
 * Pipeline (push based, no full plaintext buffer):
 *   HMAC block stream (verify each block BEFORE use)
 *     -> payload cipher (AES-256-CBC / ChaCha20)
 *     -> gunzip (optional)
 *     -> inner header (ChaCha20 inner-stream key, binaries skipped)
 *     -> yxml tokenizer -> model builder (or verify-only)
 *
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdlib.h>
#include <string.h>

#include "cp/io.h"
#include "cp/platform.h"
#include "cp/secmem.h"
#include "gz.h"
#include "kdbx_int.h"
#include "mbedtls/chacha20.h"
#include "yxml.h"

/* ================================================================ header */

void cp_kdbx_header_free(cp_kdbx_header_t *h)
{
    if (h->raw) cp_large_free_wipe(h->raw, h->raw_len);
    cp_memzero(h, sizeof(*h));
}

typedef struct {
    uint8_t *buf;
    size_t len;
    size_t cap;
} rawbuf_t;

static int raw_append(rawbuf_t *rb, const void *p, size_t n)
{
    if (rb->len + n > CP_KDBX_MAX_HEADER) return CP_ERR_LIMIT;
    if (rb->len + n > rb->cap) {
        size_t ncap = rb->cap ? rb->cap * 2 : 1024;
        while (ncap < rb->len + n) ncap *= 2;
        uint8_t *nb = (uint8_t *)cp_plat_alloc_large(ncap);
        if (!nb) return CP_ERR_NOMEM;
        if (rb->len) memcpy(nb, rb->buf, rb->len);
        cp_large_free_wipe(rb->buf, rb->cap);
        rb->buf = nb;
        rb->cap = ncap;
    }
    memcpy(rb->buf + rb->len, p, n);
    rb->len += n;
    return CP_OK;
}

static int read_raw(cp_reader_t *r, rawbuf_t *rb, void *out, size_t n)
{
    CP_TRY(cp_read_exact(r, out, n));
    return raw_append(rb, out, n);
}

int cp_kdbx_read_header(cp_reader_t *r, cp_kdbx_header_t *h)
{
    memset(h, 0, sizeof(*h));
    rawbuf_t rb = {0};
    uint8_t b[12];
    int rc = read_raw(r, &rb, b, 12);
    if (rc) goto fail;
    if (cp_rd32(b) != CP_KDBX_SIG1 || cp_rd32(b + 4) != CP_KDBX_SIG2) {
        rc = CP_ERR_FORMAT;
        goto fail;
    }
    h->version = cp_rd32(b + 8);
    if ((h->version >> 16) == 3) {
        rc = CP_ERR_KDBX3; /* KDBX 3.1 (e.g. keepassxc-cli with AES-KDF): convert to KDBX 4 */
        goto fail;
    }
    if ((h->version >> 16) != 4) {
        rc = CP_ERR_UNSUPPORTED;
        goto fail;
    }
    bool have_cipher = false, have_seed = false, have_iv = false, have_kdf = false;
    h->compression = 0;
    for (;;) {
        uint8_t fh[5];
        rc = read_raw(r, &rb, fh, 5);
        if (rc) goto fail;
        uint8_t id = fh[0];
        uint32_t len = cp_rd32(fh + 1);
        if (len > CP_KDBX_MAX_HEADER) {
            rc = CP_ERR_LIMIT;
            goto fail;
        }
        size_t start = rb.len;
        if (len) {
            uint8_t tmp[256];
            uint32_t left = len;
            while (left) {
                uint32_t take = CP_MIN(left, (uint32_t)sizeof(tmp));
                rc = read_raw(r, &rb, tmp, take);
                if (rc) goto fail;
                left -= take;
            }
        }
        const uint8_t *v = rb.buf + start;
        switch (id) {
        case HF_END: goto header_done;
        case HF_CIPHER_ID:
            if (len != 16) { rc = CP_ERR_FORMAT; goto fail; }
            if (!memcmp(v, CP_UUID_AES256, 16)) h->cipher = CP_CIPHER_AES256_CBC;
            else if (!memcmp(v, CP_UUID_CHACHA20, 16)) h->cipher = CP_CIPHER_CHACHA20;
            else { rc = CP_ERR_UNSUPPORTED; goto fail; } /* e.g. Twofish */
            have_cipher = true;
            break;
        case HF_COMPRESSION:
            if (len != 4) { rc = CP_ERR_FORMAT; goto fail; }
            h->compression = cp_rd32(v);
            if (h->compression > 1) { rc = CP_ERR_UNSUPPORTED; goto fail; }
            break;
        case HF_MASTER_SEED:
            if (len != 32) { rc = CP_ERR_FORMAT; goto fail; }
            memcpy(h->master_seed, v, 32);
            have_seed = true;
            break;
        case HF_ENCRYPTION_IV:
            if (len != 12 && len != 16) { rc = CP_ERR_FORMAT; goto fail; }
            memcpy(h->iv, v, len);
            h->iv_len = len;
            have_iv = true;
            break;
        case HF_KDF_PARAMS:
            rc = cp_vardict_parse_kdf(v, len, &h->kdf);
            if (rc) goto fail;
            have_kdf = true;
            break;
        case HF_PUBLIC_CUSTOM:
        case HF_COMMENT:
            break; /* ignored */
        default:
            rc = CP_ERR_FORMAT; /* KDBX 3 fields or unknown */
            goto fail;
        }
    }
header_done:
    if (!have_cipher || !have_seed || !have_iv || !have_kdf) {
        rc = CP_ERR_FORMAT;
        goto fail;
    }
    if ((h->cipher == CP_CIPHER_AES256_CBC && h->iv_len != 16) || (h->cipher == CP_CIPHER_CHACHA20 && h->iv_len != 12)) {
        rc = CP_ERR_FORMAT;
        goto fail;
    }
    uint8_t sha_file[32], sha_calc[32];
    rc = cp_read_exact(r, sha_file, 32);
    if (!rc) rc = cp_read_exact(r, h->header_hmac, 32);
    if (!rc) rc = cp_sha256(rb.buf, rb.len, sha_calc);
    if (rc) goto fail;
    if (!cp_ct_equal(sha_file, sha_calc, 32)) {
        rc = CP_ERR_INTEGRITY;
        goto fail;
    }
    /* Keep an exact-size copy so cp_kdbx_header_free() can wipe raw_len bytes. */
    h->raw = rb.buf;
    h->raw_len = rb.len;
    if (rb.cap != rb.len) {
        uint8_t *exact = (uint8_t *)cp_plat_alloc_large(rb.len);
        if (!exact) {
            rc = CP_ERR_NOMEM;
            h->raw = NULL;
            goto fail;
        }
        memcpy(exact, rb.buf, rb.len);
        cp_large_free_wipe(rb.buf, rb.cap);
        h->raw = exact;
    }
    return CP_OK;
fail:
    cp_large_free_wipe(rb.buf, rb.cap);
    cp_memzero(h, sizeof(*h));
    return rc;
}

/* =================================================================== XML */

enum {
    E_UNKNOWN = 0, E_KeePassFile, E_Meta, E_Root, E_Group, E_Entry, E_UUID, E_Name, E_Notes, E_IconID, E_Times,
    E_CreationTime, E_LastModificationTime, E_LastAccessTime, E_ExpiryTime, E_Expires, E_UsageCount,
    E_LocationChanged, E_IsExpanded, E_String, E_Key, E_Value, E_Tags, E_History, E_Binary, E_AutoType,
    E_Association, E_CustomIcons, E_Icon, E_CustomData, E_Item, E_DeletedObjects, E_DeletedObject, E_DeletionTime,
    E_DatabaseName, E_DatabaseDescription, E_DefaultUserName, E_DatabaseNameChanged, E_DatabaseDescriptionChanged,
    E_DefaultUserNameChanged, E_MasterKeyChanged, E_SettingsChanged, E_IGNORED
};

static const struct {
    const char *name;
    uint8_t id;
} ELEMS[] = {
    {"KeePassFile", E_KeePassFile}, {"Meta", E_Meta}, {"Root", E_Root}, {"Group", E_Group}, {"Entry", E_Entry},
    {"UUID", E_UUID}, {"Name", E_Name}, {"Notes", E_Notes}, {"IconID", E_IconID}, {"Times", E_Times},
    {"CreationTime", E_CreationTime}, {"LastModificationTime", E_LastModificationTime},
    {"LastAccessTime", E_LastAccessTime}, {"ExpiryTime", E_ExpiryTime}, {"Expires", E_Expires},
    {"UsageCount", E_UsageCount}, {"LocationChanged", E_LocationChanged}, {"IsExpanded", E_IsExpanded},
    {"String", E_String}, {"Key", E_Key}, {"Value", E_Value}, {"Tags", E_Tags}, {"History", E_History},
    {"Binary", E_Binary}, {"AutoType", E_AutoType}, {"Association", E_Association}, {"CustomIcons", E_CustomIcons},
    {"Icon", E_Icon}, {"CustomData", E_CustomData}, {"Item", E_Item}, {"DeletedObjects", E_DeletedObjects},
    {"DeletedObject", E_DeletedObject}, {"DeletionTime", E_DeletionTime}, {"DatabaseName", E_DatabaseName},
    {"DatabaseDescription", E_DatabaseDescription}, {"DefaultUserName", E_DefaultUserName},
    {"DatabaseNameChanged", E_DatabaseNameChanged}, {"DatabaseDescriptionChanged", E_DatabaseDescriptionChanged},
    {"DefaultUserNameChanged", E_DefaultUserNameChanged}, {"MasterKeyChanged", E_MasterKeyChanged},
    {"SettingsChanged", E_SettingsChanged},
    /* Known elements that are intentionally ignored (not user data or regenerated on write). */
    {"Generator", E_IGNORED}, {"HeaderHash", E_IGNORED}, {"MaintenanceHistoryDays", E_IGNORED},
    {"Color", E_IGNORED}, {"MasterKeyChangeRec", E_IGNORED}, {"MasterKeyChangeForce", E_IGNORED},
    {"MemoryProtection", E_IGNORED}, {"ProtectTitle", E_IGNORED}, {"ProtectUserName", E_IGNORED},
    {"ProtectPassword", E_IGNORED}, {"ProtectURL", E_IGNORED}, {"ProtectNotes", E_IGNORED},
    {"RecycleBinEnabled", E_IGNORED}, {"RecycleBinUUID", E_IGNORED}, {"RecycleBinChanged", E_IGNORED},
    {"EntryTemplatesGroup", E_IGNORED}, {"EntryTemplatesGroupChanged", E_IGNORED}, {"HistoryMaxItems", E_IGNORED},
    {"HistoryMaxSize", E_IGNORED}, {"LastSelectedGroup", E_IGNORED}, {"LastTopVisibleGroup", E_IGNORED},
    {"DefaultAutoTypeSequence", E_IGNORED}, {"EnableAutoType", E_IGNORED}, {"EnableSearching", E_IGNORED},
    {"LastTopVisibleEntry", E_IGNORED}, {"ForegroundColor", E_IGNORED}, {"BackgroundColor", E_IGNORED},
    {"OverrideURL", E_IGNORED}, {"CustomIconUUID", E_IGNORED}, {"QualityCheck", E_IGNORED},
    {"PreviousParentGroup", E_IGNORED}, {"Enabled", E_IGNORED}, {"DataTransferObfuscation", E_IGNORED},
    {"DefaultSequence", E_IGNORED}, {"Window", E_IGNORED}, {"KeystrokeSequence", E_IGNORED},
    {"Data", E_IGNORED}, {"LastModificationTime", E_LastModificationTime}, {"Binaries", E_IGNORED},
};

static uint8_t elem_id(const char *name)
{
    for (size_t i = 0; i < CP_ARRAY_LEN(ELEMS); i++)
        if (!strcmp(ELEMS[i].name, name)) return ELEMS[i].id;
    return E_UNKNOWN;
}

#define XML_STACK 48
#define GROUP_STACK (CP_MAX_GROUP_DEPTH + 2)
#define CONTENT_CAP (CP_MAX_FIELD_LEN * 4 / 3 + 16) /* base64 of max field */

typedef struct {
    /* pipeline */
    cp_cipher_ctx cipher;
    bool cipher_init;
    cp_gunzip_t *gz;
    /* inner header */
    int inner_state; /* 0 = header, 1 = XML */
    uint8_t ih_hdr[5];
    uint32_t ih_have;
    uint8_t ih_id;
    uint32_t ih_left;
    uint8_t ih_data[64];
    uint32_t ih_data_len;
    uint32_t stream_id;
    bool have_stream_key;
    mbedtls_chacha20_context inner;
    bool inner_init;
    /* xml */
    yxml_t x;
    uint8_t *xstack;
    uint8_t stack[XML_STACK];
    int depth;
    bool in_protected_attr;
    char attrval[8];
    uint32_t attrlen;
    bool value_protected;
    char *content; /* PSRAM scratch, wiped */
    uint32_t content_len;
    bool content_overflow;
    /* model building */
    cp_db_t *db;
    int group_stack[GROUP_STACK];
    int group_depth;
    int cur_entry;   /* -1 when none */
    int history_depth; /* >0 while inside <History> */
    char str_key[256];
    uint8_t *str_val; /* decoded value (PSRAM scratch, wiped) */
    uint32_t str_val_len;
    bool str_val_set;
    bool str_val_prot;
    char item_key[64];
    bool item_is_phrase;
    uint8_t del_uuid[16];
    int64_t del_time;
    bool seen_root_group;
    uint8_t bom_state;
} rd_t;

static uint8_t parent_of(const rd_t *s, int up)
{
    int i = s->depth - 1 - up;
    return i >= 0 ? s->stack[i] : E_UNKNOWN;
}

static int parse_int(const char *s, long *out)
{
    char *end;
    long v = strtol(s, &end, 10);
    if (end == s) return CP_ERR_FORMAT;
    *out = v;
    return CP_OK;
}

static cp_times_t *times_target(rd_t *s)
{
    /* stack: ... Group|Entry, Times, <leaf> */
    uint8_t owner = parent_of(s, 2);
    if (!s->db || s->history_depth) return NULL;
    if (owner == E_Group && s->group_depth > 0) return &s->db->groups[s->group_stack[s->group_depth - 1]].times;
    if (owner == E_Entry && s->cur_entry >= 0) return &s->db->entries[s->cur_entry].times;
    return NULL;
}

/* Decode a protected value in place: base64 -> XOR with inner stream. */
static int decode_protected(rd_t *s, const char *b64, size_t n, uint8_t *out, size_t cap, size_t *out_len)
{
    CP_TRY(cp_b64_decode(b64, n, out, cap, out_len));
    if (*out_len == 0) return CP_OK;
    if (!s->inner_init) return CP_ERR_FORMAT;
    if (mbedtls_chacha20_update(&s->inner, *out_len, out, out)) return CP_ERR_CRYPTO;
    return CP_OK;
}

static int finish_string(rd_t *s)
{
    int rc = CP_OK;
    if (s->db && !s->history_depth && s->cur_entry >= 0 && s->str_val_set) {
        cp_db_t *db = s->db;
        cp_entry_t *e = &db->entries[s->cur_entry];
        const char *v = (const char *)s->str_val;
        size_t n = s->str_val_len;
        if (!strcmp(s->str_key, "Title")) rc = cp_db_set_str(db, &e->title, v, n);
        else if (!strcmp(s->str_key, "UserName")) rc = cp_db_set_str(db, &e->user, v, n);
        else if (!strcmp(s->str_key, "URL")) rc = cp_db_set_str(db, &e->url, v, n);
        else if (!strcmp(s->str_key, "Password")) rc = cp_db_pstr_set(db, &e->pass, v, n);
        else if (!strcmp(s->str_key, "Notes")) rc = cp_db_pstr_set(db, &e->notes, v, n);
        else if (s->str_key[0]) rc = cp_db_field_set(db, e, s->str_key, v, n, s->str_val_prot);
    }
    if (s->str_val_len) cp_memzero(s->str_val, s->str_val_len);
    s->str_val_len = 0;
    s->str_val_set = false;
    s->str_val_prot = false;
    s->str_key[0] = 0;
    return rc;
}

static int on_elem_start(rd_t *s, const char *name)
{
    if (s->depth >= XML_STACK) return CP_ERR_LIMIT;
    uint8_t id = elem_id(name);
    uint8_t parent = s->depth ? s->stack[s->depth - 1] : E_UNKNOWN;
    s->stack[s->depth++] = id;
    s->content_len = 0;
    s->content_overflow = false;
    s->value_protected = false;
    cp_db_t *db = s->db;

    switch (id) {
    case E_UNKNOWN:
        if (db) db->report.unknown_elements++;
        break;
    case E_Group:
        if (parent != E_Root && parent != E_Group) return CP_ERR_FORMAT;
        if (parent == E_Root && s->seen_root_group) return CP_ERR_FORMAT;
        if (s->group_depth >= (int)CP_MAX_GROUP_DEPTH) return CP_ERR_LIMIT;
        s->seen_root_group = true;
        if (db) {
            int idx;
            int par = s->group_depth ? s->group_stack[s->group_depth - 1] : -1;
            CP_TRY(cp_db_group_add(db, par, "", &idx));
            s->group_stack[s->group_depth] = idx;
        }
        s->group_depth++;
        break;
    case E_Entry:
        if (parent == E_History) {
            if (db) db->report.history_items++;
            break;
        }
        if (parent != E_Group) return CP_ERR_FORMAT;
        if (db && !s->history_depth) CP_TRY(cp_db_entry_add(db, s->group_stack[s->group_depth - 1], &s->cur_entry));
        break;
    case E_History:
        s->history_depth++;
        break;
    case E_String:
        s->str_key[0] = 0;
        s->str_val_set = false;
        break;
    case E_Binary:
        if (parent == E_Entry && db && !s->history_depth) db->report.attachments++;
        break;
    case E_Association:
        if (db && !s->history_depth) db->report.autotype_assoc++;
        break;
    case E_Icon:
        if (parent == E_CustomIcons && db) db->report.custom_icons++;
        break;
    case E_Item:
        s->item_key[0] = 0;
        s->item_is_phrase = false;
        break;
    case E_DeletedObject:
        memset(s->del_uuid, 0, 16);
        s->del_time = 0;
        break;
    default:
        break;
    }
    return CP_OK;
}

static int on_elem_end(rd_t *s)
{
    if (s->depth == 0) return CP_ERR_FORMAT;
    uint8_t id = s->stack[s->depth - 1];
    uint8_t parent = parent_of(s, 1);
    cp_db_t *db = s->db;
    const char *c = s->content;
    size_t cl = s->content_len;
    int rc = CP_OK;
    if (s->content_overflow && id != E_UNKNOWN && id != E_IGNORED) return CP_ERR_LIMIT;
    s->content[cl] = 0;

    int gi = s->group_depth ? s->group_stack[s->group_depth - 1] : -1;
    bool in_entry = (s->cur_entry >= 0) && !s->history_depth;

    switch (id) {
    case E_Group:
        s->group_depth--;
        break;
    case E_Entry:
        if (parent != E_History) s->cur_entry = -1;
        break;
    case E_History:
        s->history_depth--;
        break;
    case E_UUID: {
        uint8_t u[18];
        size_t ul = 0;
        if (cp_b64_decode(c, cl, u, sizeof(u), &ul) || ul != 16) {
            if (parent == E_Group || parent == E_Entry || parent == E_DeletedObject) return CP_ERR_FORMAT;
            break;
        }
        if (parent == E_DeletedObject) memcpy(s->del_uuid, u, 16);
        else if (db && parent == E_Group && gi >= 0) memcpy(db->groups[gi].uuid, u, 16);
        else if (db && parent == E_Entry && in_entry) memcpy(db->entries[s->cur_entry].uuid, u, 16);
        break;
    }
    case E_Name:
        if (db && parent == E_Group && gi >= 0) rc = cp_db_set_str(db, &db->groups[gi].name, c, cl);
        break;
    case E_Notes:
        if (db && parent == E_Group && gi >= 0) rc = cp_db_set_str(db, &db->groups[gi].notes, c, cl);
        break;
    case E_IconID: {
        long v;
        if (parse_int(c, &v) || v < 0 || v > 1000) break;
        if (db && parent == E_Group && gi >= 0) db->groups[gi].icon = (uint16_t)v;
        else if (db && parent == E_Entry && in_entry) db->entries[s->cur_entry].icon = (uint16_t)v;
        break;
    }
    case E_IsExpanded:
        if (db && parent == E_Group && gi >= 0) db->groups[gi].expanded = !strcmp(c, "True");
        break;
    case E_Tags:
        if (db && parent == E_Entry && in_entry) rc = cp_db_set_str(db, &db->entries[s->cur_entry].tags, c, cl);
        break;
    case E_CreationTime:
    case E_LastModificationTime:
    case E_LastAccessTime:
    case E_ExpiryTime:
    case E_LocationChanged: {
        if (parent != E_Times) break;
        cp_times_t *t = times_target(s);
        bool ok;
        int64_t v = cp_kdbx_parse_time(c, cl, &ok);
        if (!t || !ok) break;
        if (id == E_CreationTime) t->created = v;
        else if (id == E_LastModificationTime) t->modified = v;
        else if (id == E_LastAccessTime) t->accessed = v;
        else if (id == E_ExpiryTime) t->expiry = v;
        else t->loc_changed = v;
        break;
    }
    case E_Expires: {
        cp_times_t *t = parent == E_Times ? times_target(s) : NULL;
        if (t) t->expires = !strcmp(c, "True");
        break;
    }
    case E_UsageCount: {
        cp_times_t *t = parent == E_Times ? times_target(s) : NULL;
        long v;
        if (t && !parse_int(c, &v) && v >= 0) t->usage = (uint32_t)v;
        break;
    }
    case E_Key:
        if (parent == E_String) {
            if (cl >= sizeof(s->str_key)) return CP_ERR_LIMIT;
            memcpy(s->str_key, c, cl + 1);
        } else if (parent == E_Item) {
            size_t n = CP_MIN(cl, sizeof(s->item_key) - 1);
            memcpy(s->item_key, c, n);
            s->item_key[n] = 0;
            s->item_is_phrase = !strcmp(s->item_key, "cryptpass.phrase");
        }
        break;
    case E_Value:
        if (parent == E_String) {
            size_t n = 0;
            if (s->value_protected) {
                /* Always decode (even in History) to keep the inner stream in sync. */
                rc = decode_protected(s, c, cl, s->str_val, CP_MAX_FIELD_LEN, &n);
            } else {
                if (cl > CP_MAX_FIELD_LEN) return CP_ERR_LIMIT;
                memcpy(s->str_val, c, cl);
                n = cl;
            }
            s->str_val_len = (uint32_t)n;
            s->str_val_set = true;
            s->str_val_prot = s->value_protected;
        } else if (parent == E_Item && db && s->item_is_phrase && parent_of(s, 3) == E_Meta) {
            rc = cp_db_set_str(db, &db->phrase, c, cl);
        }
        break;
    case E_String:
        rc = finish_string(s);
        break;
    case E_Item:
        /* Stack: ... owner, CustomData, Item. Only the Meta anti-phishing phrase is kept. */
        if (db && parent == E_CustomData && !s->history_depth &&
            !(parent_of(s, 2) == E_Meta && s->item_is_phrase))
            db->report.custom_data++;
        break;
    case E_DeletionTime: {
        bool ok;
        s->del_time = cp_kdbx_parse_time(c, cl, &ok);
        break;
    }
    case E_DeletedObject:
        if (db && db->n_deleted < 10000) {
            if (db->n_deleted == db->cap_deleted) {
                uint32_t ncap = db->cap_deleted ? db->cap_deleted * 2 : 32;
                cp_deleted_t *nd = (cp_deleted_t *)cp_plat_alloc_large(ncap * sizeof(cp_deleted_t));
                if (!nd) return CP_ERR_NOMEM;
                if (db->deleted) {
                    memcpy(nd, db->deleted, db->n_deleted * sizeof(cp_deleted_t));
                    cp_large_free_wipe(db->deleted, db->cap_deleted * sizeof(cp_deleted_t));
                }
                db->deleted = nd;
                db->cap_deleted = ncap;
            }
            memcpy(db->deleted[db->n_deleted].uuid, s->del_uuid, 16);
            db->deleted[db->n_deleted].when = s->del_time;
            db->n_deleted++;
        }
        break;
    case E_DatabaseName:
        if (db && parent == E_Meta) rc = cp_db_set_str(db, &db->name, c, cl);
        break;
    case E_DatabaseDescription:
        if (db && parent == E_Meta) rc = cp_db_set_str(db, &db->description, c, cl);
        break;
    case E_DefaultUserName:
        if (db && parent == E_Meta) rc = cp_db_set_str(db, &db->default_user, c, cl);
        break;
    case E_DatabaseNameChanged:
    case E_DatabaseDescriptionChanged:
    case E_DefaultUserNameChanged:
    case E_MasterKeyChanged:
    case E_SettingsChanged: {
        if (!db || parent != E_Meta) break;
        bool ok;
        int64_t v = cp_kdbx_parse_time(c, cl, &ok);
        if (!ok) break;
        if (id == E_DatabaseNameChanged) db->name_changed = v;
        else if (id == E_DatabaseDescriptionChanged) db->desc_changed = v;
        else if (id == E_DefaultUserNameChanged) db->user_changed = v;
        else if (id == E_MasterKeyChanged) db->key_changed = v;
        else db->settings_changed = v;
        break;
    }
    default:
        break;
    }
    /* Wipe leaf content immediately (it may contain plaintext). */
    if (s->content_len) cp_memzero(s->content, s->content_len + 1);
    s->content_len = 0;
    s->depth--;
    return rc;
}

static int xml_feed(rd_t *s, const uint8_t *p, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        /* Skip a UTF-8 byte-order mark at the very start of the document. */
        if (s->bom_state < 3) {
            static const uint8_t bom[3] = {0xEF, 0xBB, 0xBF};
            if (p[i] == bom[s->bom_state]) {
                s->bom_state++;
                continue;
            }
            if (s->bom_state != 0) return CP_ERR_FORMAT;
            s->bom_state = 3;
        }
        yxml_ret_t r = yxml_parse(&s->x, (int)p[i]);
        if (r < 0) return CP_ERR_FORMAT;
        switch (r) {
        case YXML_ELEMSTART:
            CP_TRY(on_elem_start(s, s->x.elem));
            break;
        case YXML_ELEMEND:
            CP_TRY(on_elem_end(s));
            break;
        case YXML_CONTENT: {
            size_t dl = strlen(s->x.data);
            if (s->content_len + dl >= CONTENT_CAP) {
                s->content_overflow = true;
            } else {
                memcpy(s->content + s->content_len, s->x.data, dl);
                s->content_len += (uint32_t)dl;
            }
            break;
        }
        case YXML_ATTRSTART:
            s->in_protected_attr = !strcmp(s->x.attr, "Protected");
            s->attrlen = 0;
            break;
        case YXML_ATTRVAL:
            if (s->in_protected_attr) {
                size_t dl = strlen(s->x.data);
                if (s->attrlen + dl < sizeof(s->attrval)) {
                    memcpy(s->attrval + s->attrlen, s->x.data, dl);
                    s->attrlen += (uint32_t)dl;
                }
            }
            break;
        case YXML_ATTREND:
            if (s->in_protected_attr) {
                s->attrval[s->attrlen] = 0;
                s->value_protected = !strcmp(s->attrval, "True");
            }
            s->in_protected_attr = false;
            break;
        default:
            break;
        }
    }
    return CP_OK;
}

/* ====================================================== inner header stage */

static int inner_feed(void *ctx, const uint8_t *p, size_t n)
{
    rd_t *s = (rd_t *)ctx;
    size_t i = 0;
    while (i < n) {
        if (s->inner_state == 1) return xml_feed(s, p + i, n - i);
        if (s->ih_have < 5) {
            s->ih_hdr[s->ih_have++] = p[i++];
            if (s->ih_have == 5) {
                s->ih_id = s->ih_hdr[0];
                s->ih_left = cp_rd32(s->ih_hdr + 1);
                s->ih_data_len = 0;
                if ((int32_t)s->ih_left < 0) return CP_ERR_FORMAT;
                if (s->ih_id == IH_STREAM_ID && s->ih_left != 4) return CP_ERR_FORMAT;
                if (s->ih_id == IH_STREAM_KEY && (s->ih_left == 0 || s->ih_left > 64)) return CP_ERR_UNSUPPORTED;
                if (s->ih_id > IH_BINARY) return CP_ERR_FORMAT;
            } else {
                continue;
            }
        }
        size_t take = CP_MIN((size_t)s->ih_left, n - i);
        if (s->ih_id == IH_STREAM_ID || s->ih_id == IH_STREAM_KEY) {
            memcpy(s->ih_data + s->ih_data_len, p + i, take);
            s->ih_data_len += (uint32_t)take;
        }
        /* IH_BINARY (attachments) is skipped: not supported (DATABASE.md). */
        i += take;
        s->ih_left -= (uint32_t)take;
        if (s->ih_left) continue;
        /* field complete */
        if (s->ih_id == IH_STREAM_ID) {
            s->stream_id = cp_rd32(s->ih_data);
            if (s->stream_id != INNER_STREAM_CHACHA20) return CP_ERR_UNSUPPORTED; /* Salsa20 = KDBX 3 era */
        } else if (s->ih_id == IH_STREAM_KEY) {
            uint8_t h[64];
            CP_TRY(cp_sha512(s->ih_data, s->ih_data_len, h));
            mbedtls_chacha20_init(&s->inner);
            s->inner_init = true;
            int rc = mbedtls_chacha20_setkey(&s->inner, h);
            if (!rc) rc = mbedtls_chacha20_starts(&s->inner, h + 32, 0);
            cp_memzero(h, sizeof(h));
            if (rc) return CP_ERR_CRYPTO;
            s->have_stream_key = true;
        } else if (s->ih_id == IH_END) {
            if (s->stream_id != INNER_STREAM_CHACHA20 || !s->have_stream_key) return CP_ERR_FORMAT;
            s->inner_state = 1;
        }
        cp_memzero(s->ih_data, sizeof(s->ih_data));
        s->ih_have = 0;
    }
    return CP_OK;
}

static int decompress_feed(rd_t *s, const uint8_t *p, size_t n)
{
    if (s->gz) return cp_gunzip_feed(s->gz, p, n);
    return inner_feed(s, p, n);
}

/* ==================================================================== body */

static void rd_free(rd_t *s)
{
    if (s->cipher_init) cp_cipher_free(&s->cipher);
    if (s->gz) cp_gunzip_free(s->gz);
    if (s->inner_init) mbedtls_chacha20_free(&s->inner);
    if (s->content) cp_large_free_wipe(s->content, CONTENT_CAP + 1);
    if (s->str_val) cp_large_free_wipe(s->str_val, CP_MAX_FIELD_LEN + 1);
    if (s->xstack) cp_large_free_wipe(s->xstack, 2048);
    cp_memzero(s, sizeof(*s));
}

int cp_kdbx_read_body(cp_reader_t *r, const cp_kdbx_header_t *h, const uint8_t T[32], cp_db_t *db)
{
    uint8_t cipher_key[32], hmac_base[64], bkey[64], mac[32];
    uint8_t *block = NULL;
    uint8_t *plain = NULL;
    size_t block_cap = 0;
    rd_t *s = (rd_t *)cp_plat_alloc_internal(sizeof(rd_t));
    if (!s) return CP_ERR_NOMEM;
    memset(s, 0, sizeof(*s));
    s->db = db;
    s->cur_entry = -1;
    int rc = cp_kdbx_keys(h->master_seed, T, cipher_key, hmac_base);
    if (rc) goto out;

    /* 1. Header HMAC (wrong key => CP_ERR_AUTH). */
    rc = cp_kdbx_block_key(UINT64_MAX, hmac_base, bkey);
    if (!rc) rc = cp_hmac_sha256(bkey, 64, h->raw, h->raw_len, mac);
    if (rc) goto out;
    if (!cp_ct_equal(mac, h->header_hmac, 32)) {
        rc = CP_ERR_AUTH;
        goto out;
    }

    /* 2. Pipeline setup */
    s->content = (char *)cp_plat_alloc_large(CONTENT_CAP + 1);
    s->str_val = (uint8_t *)cp_plat_alloc_large(CP_MAX_FIELD_LEN + 1);
    s->xstack = (uint8_t *)cp_plat_alloc_large(2048);
    plain = (uint8_t *)cp_plat_alloc_large(16 * 1024 + 32);
    if (!s->content || !s->str_val || !s->xstack || !plain) {
        rc = CP_ERR_NOMEM;
        goto out;
    }
    yxml_init(&s->x, s->xstack, 2048);
    rc = cp_cipher_start(&s->cipher, h->cipher, false, cipher_key, h->iv, h->iv_len);
    if (rc) goto out;
    s->cipher_init = true;
    if (h->compression == 1) {
        s->gz = cp_gunzip_new(inner_feed, s);
        if (!s->gz) {
            rc = CP_ERR_NOMEM;
            goto out;
        }
    }

    /* 3. HMAC block stream */
    for (uint64_t idx = 0;; idx++) {
        uint8_t bh[36];
        rc = cp_read_exact(r, bh, 36);
        if (rc) goto out;
        int32_t bsize = (int32_t)cp_rd32(bh + 32);
        if (bsize < 0 || (uint32_t)bsize > CP_KDBX_MAX_BLOCK) {
            rc = CP_ERR_FORMAT;
            goto out;
        }
        if ((size_t)bsize > block_cap) {
            cp_large_free_wipe(block, block_cap);
            block_cap = (size_t)bsize;
            block = (uint8_t *)cp_plat_alloc_large(block_cap);
            if (!block) {
                block_cap = 0;
                rc = CP_ERR_NOMEM;
                goto out;
            }
        }
        if (bsize) {
            rc = cp_read_exact(r, block, (size_t)bsize);
            if (rc) goto out;
        }
        cp_hmac_ctx hc;
        uint8_t ib[12];
        cp_wr64(ib, idx);
        cp_wr32(ib + 8, (uint32_t)bsize);
        rc = cp_kdbx_block_key(idx, hmac_base, bkey);
        if (!rc) rc = cp_hmac_start(&hc, bkey, 64);
        if (!rc) rc = cp_hmac_update(&hc, ib, 12);
        if (!rc && bsize) rc = cp_hmac_update(&hc, block, (size_t)bsize);
        if (!rc) rc = cp_hmac_finish(&hc, mac);
        if (rc) goto out;
        if (!cp_ct_equal(mac, bh, 32)) {
            rc = CP_ERR_INTEGRITY;
            goto out;
        }
        if (bsize == 0) break;
        /* Block authenticated: decrypt in 16 KB chunks and push downstream. */
        for (size_t off = 0; off < (size_t)bsize; off += 16 * 1024) {
            size_t take = CP_MIN((size_t)bsize - off, (size_t)16 * 1024);
            size_t pl = 0;
            rc = cp_cipher_update(&s->cipher, block + off, take, plain, &pl);
            if (!rc && pl) rc = decompress_feed(s, plain, pl);
            if (rc) goto out;
        }
    }
    {
        size_t pl = 0;
        rc = cp_cipher_finish(&s->cipher, plain, &pl);
        if (!rc && pl) rc = decompress_feed(s, plain, pl);
        if (rc) goto out;
    }
    if (s->gz) {
        rc = cp_gunzip_finish(s->gz);
        if (rc) goto out;
    }
    if (s->inner_state != 1 || yxml_eof(&s->x) != YXML_OK || !s->seen_root_group) {
        rc = CP_ERR_FORMAT;
        goto out;
    }
    rc = CP_OK;
out:
    cp_memzero(cipher_key, sizeof(cipher_key));
    cp_memzero(hmac_base, sizeof(hmac_base));
    cp_memzero(bkey, sizeof(bkey));
    cp_large_free_wipe(block, block_cap);
    cp_large_free_wipe(plain, 16 * 1024 + 32);
    rd_free(s);
    cp_plat_free_internal(s);
    return rc;
}
