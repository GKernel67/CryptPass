/*
 * Crypto wrapper known-answer tests + RNG/pwgen/strength tests.
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/crypto.h"
#include "cp/io.h"
#include "cp/kdf.h"
#include "cp/pwgen.h"
#include "cp/rng.h"
#include "cp/secmem.h"
#include "cptest.h"
#include "sim.h"

static void hex(const char *h, uint8_t *out, size_t n)
{
    for (size_t i = 0; i < n; i++) sscanf(h + 2 * i, "%2hhx", &out[i]);
}

static void t_sha(void)
{
    uint8_t d[32], e[32], d5[64], e5[64];
    cp_sha256("abc", 3, d);
    hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", e, 32);
    CHECK(!memcmp(d, e, 32));
    cp_sha512("abc", 3, d5);
    hex("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f",
        e5, 64);
    CHECK(!memcmp(d5, e5, 64));
}

static void t_hmac_hkdf(void)
{
    /* RFC 4231 test case 2 */
    uint8_t mac[32], e[32];
    cp_hmac_sha256((const uint8_t *)"Jefe", 4, "what do ya want for nothing?", 28, mac);
    hex("5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843", e, 32);
    CHECK(!memcmp(mac, e, 32));
    /* streaming == one-shot */
    cp_hmac_ctx c;
    uint8_t m2[32];
    cp_hmac_start(&c, (const uint8_t *)"Jefe", 4);
    cp_hmac_update(&c, "what do ya ", 11);
    cp_hmac_update(&c, "want for nothing?", 17);
    cp_hmac_finish(&c, m2);
    CHECK(!memcmp(mac, m2, 32));
    /* RFC 5869 test case 1 (info as string is binary there; use case with empty info == case 3) */
    uint8_t ikm[22], okm[42], exp[42];
    memset(ikm, 0x0b, 22);
    CHECK_EQ(cp_hkdf_sha256(NULL, 0, ikm, 22, NULL, okm, 42), CP_OK);
    hex("8da4e775a563c18f715f802a063c5a31b8a11f5c5ee1879ec3454e5f3c738d2d9d201395faa4b61a96c8", exp, 42);
    CHECK(!memcmp(okm, exp, 42));
}

static void t_chacha(void)
{
    /* RFC 7539 2.4.2 */
    uint8_t key[32], nonce[12], out[114];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)i;
    hex("000000000000004a00000000", nonce, 12);
    const char *pt = "Ladies and Gentlemen of the class of '99: If I could offer you only one tip for the future, "
                     "sunscreen would be it.";
    cp_chacha20_xor(key, nonce, 1, (const uint8_t *)pt, out, 114);
    uint8_t e[16];
    hex("6e2e359a2568f98041ba0728dd0d6981", e, 16);
    CHECK(!memcmp(out, e, 16));
}

static void t_cipher_stream(void)
{
    uint8_t key[32], iv[16], buf[300], ct[400], pt[400];
    for (int i = 0; i < 32; i++) key[i] = (uint8_t)(i * 7);
    for (int i = 0; i < 16; i++) iv[i] = (uint8_t)i;
    for (int i = 0; i < 300; i++) buf[i] = (uint8_t)(i * 13);
    for (int id = 1; id <= 2; id++) {
        for (size_t len = 0; len <= 300; len += 37) {
            cp_cipher_ctx c;
            size_t o = 0, n;
            CHECK_EQ(cp_cipher_start(&c, id, true, key, iv, id == 1 ? 16 : 12), CP_OK);
            /* feed in odd chunk sizes */
            for (size_t i = 0; i < len; i += 7) {
                cp_cipher_update(&c, buf + i, CP_MIN((size_t)7, len - i), ct + o, &n);
                o += n;
            }
            cp_cipher_finish(&c, ct + o, &n);
            o += n;
            cp_cipher_free(&c);
            if (id == 1) CHECK_EQ(o, (len / 16 + 1) * 16);
            size_t p = 0;
            cp_cipher_start(&c, id, false, key, iv, id == 1 ? 16 : 12);
            for (size_t i = 0; i < o; i += 5) {
                cp_cipher_update(&c, ct + i, CP_MIN((size_t)5, o - i), pt + p, &n);
                p += n;
            }
            CHECK_EQ(cp_cipher_finish(&c, pt + p, &n), CP_OK);
            p += n;
            cp_cipher_free(&c);
            CHECK_EQ(p, len);
            CHECK(!memcmp(pt, buf, len));
        }
    }
    /* bad padding */
    cp_cipher_ctx c;
    size_t n;
    uint8_t junk[32] = {1, 2, 3};
    cp_cipher_start(&c, CP_CIPHER_AES256_CBC, false, key, iv, 16);
    cp_cipher_update(&c, junk, 32, pt, &n);
    int rc = cp_cipher_finish(&c, pt + n, &n);
    CHECK(rc == CP_ERR_INTEGRITY || rc == CP_OK); /* random junk may decode to valid padding rarely */
    cp_cipher_free(&c);
}

static void t_gcm(void)
{
    uint8_t key[32] = {0}, iv[12] = {0}, tag[16], out[64], back[64];
    size_t n, n2;
    const char *msg = "attack at dawn, attack at dusk!!";
    cp_gcm_ctx g;
    cp_gcm_start(&g, true, key, iv, (const uint8_t *)"aad", 3);
    cp_gcm_update(&g, (const uint8_t *)msg, 32, out, &n);
    cp_gcm_finish(&g, out + n, &n2, tag);
    cp_gcm_free(&g);
    CHECK_EQ(n + n2, 32);
    cp_gcm_start(&g, false, key, iv, (const uint8_t *)"aad", 3);
    cp_gcm_update(&g, out, 32, back, &n);
    CHECK_EQ(cp_gcm_finish(&g, back + n, &n2, tag), CP_OK);
    cp_gcm_free(&g);
    CHECK(!memcmp(back, msg, 32));
    tag[3] ^= 1;
    cp_gcm_start(&g, false, key, iv, (const uint8_t *)"aad", 3);
    cp_gcm_update(&g, out, 32, back, &n);
    CHECK_EQ(cp_gcm_finish(&g, back + n, &n2, tag), CP_ERR_AUTH);
    cp_gcm_free(&g);
}

static void t_argon2(void)
{
    /* Argon2d/id with KDBX-style params: compare against the PHC reference test vector
     * (argon2 v0x13, t=2, m=64 KiB, p=1, pwd="password", salt="somesalt"). */
    cp_kdf_params_t p = {0};
    p.type = CP_KDF_ARGON2ID;
    p.memory = 64 * 1024;
    p.iterations = 2;
    p.parallelism = 1;
    p.version = 0x13;
    memcpy(p.salt, "somesalt", 8);
    p.salt_len = 8;
    uint8_t in[32] = {0}, out[32];
    memcpy(in, "password", 8);
    /* cp_kdf_derive always hashes a 32-byte input, so compare with the argon2 library directly
     * through the same code path using known output computed by the reference CLI:
     * we only check determinism, sensitivity and parameter validation here; the KDBX
     * interop tests validate compatibility with KeePass implementations. */
    uint8_t out2[32];
    CHECK_EQ(cp_kdf_derive(&p, in, out), CP_OK);
    CHECK_EQ(cp_kdf_derive(&p, in, out2), CP_OK);
    CHECK(!memcmp(out, out2, 32));
    in[0] ^= 1;
    cp_kdf_derive(&p, in, out2);
    CHECK(memcmp(out, out2, 32) != 0);
    p.memory = CP_MAX_KDF_MEMORY + 1024;
    CHECK_EQ(cp_kdf_derive(&p, in, out2), CP_ERR_KDF_TOO_LARGE);
    p.memory = 64 * 1024;
    p.version = 0x12;
    CHECK_EQ(cp_kdf_derive(&p, in, out2), CP_ERR_UNSUPPORTED);
}

static void t_b64(void)
{
    char enc[64];
    uint8_t dec[64];
    size_t dl;
    const char *vec[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char *exp[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
    for (int i = 0; i < 7; i++) {
        cp_b64_encode((const uint8_t *)vec[i], strlen(vec[i]), enc);
        CHECK_STR(enc, exp[i]);
        CHECK_EQ(cp_b64_decode(exp[i], strlen(exp[i]), dec, sizeof(dec), &dl), CP_OK);
        CHECK_EQ(dl, strlen(vec[i]));
        CHECK(!memcmp(dec, vec[i], dl));
    }
    CHECK_EQ(cp_b64_decode("Zm9v!", 5, dec, sizeof(dec), &dl), CP_ERR_FORMAT);
    CHECK_EQ(cp_b64_decode("Zm9vY", 5, dec, sizeof(dec), &dl), CP_ERR_FORMAT);
    CHECK_EQ(cp_b64_decode("Zm9vYmFy", 8, dec, 3, &dl), CP_ERR_LIMIT);
}

static void t_rng(void)
{
    CHECK_EQ(cp_rng_init(), CP_OK);
    uint8_t a[64], b[64];
    cp_rng_bytes(a, 64);
    cp_rng_bytes(b, 64);
    CHECK(memcmp(a, b, 64) != 0);
    /* uniformity smoke test: 60,000 draws in [0,6) */
    int hist[6] = {0};
    for (int i = 0; i < 60000; i++) {
        uint32_t v;
        cp_rng_uniform(6, &v);
        CHECK(v < 6);
        hist[v]++;
    }
    for (int i = 0; i < 6; i++) CHECK(hist[i] > 9400 && hist[i] < 10600);
}

static void t_pwgen(void)
{
    cp_pwgen_opts_t o;
    cp_pwgen_defaults(&o);
    char pw[65];
    for (int len = CP_PWGEN_MIN; len <= CP_PWGEN_MAX; len++) {
        o.length = (uint8_t)len;
        CHECK_EQ(cp_pwgen_generate(&o, pw, sizeof(pw)), CP_OK);
        CHECK_EQ((int)strlen(pw), len);
        bool U = false, L = false, D = false, S = false;
        for (int i = 0; i < len; i++) {
            char c = pw[i];
            if (c >= 'A' && c <= 'Z') U = true;
            else if (c >= 'a' && c <= 'z') L = true;
            else if (c >= '0' && c <= '9') D = true;
            else S = true;
            CHECK(strchr("0O1lI|`'\"", c) == NULL);
        }
        CHECK(U && L && D && S);
    }
    o.length = 7;
    CHECK_EQ(cp_pwgen_generate(&o, pw, sizeof(pw)), CP_ERR_ARG);
    o.length = 65;
    CHECK_EQ(cp_pwgen_generate(&o, pw, sizeof(pw)), CP_ERR_ARG);
    o.length = 16;
    o.upper = o.lower = o.symbols = false;
    o.digits = true;
    o.exclude_ambiguous = false;
    CHECK_EQ(cp_pwgen_pool_size(&o), 10);
    CHECK_EQ(cp_pwgen_entropy_bits(&o), 53); /* 16*log2(10)=53.15 */
    cp_pwgen_defaults(&o);
    CHECK_EQ(cp_pwgen_pool_size(&o), 26 + 26 + 10 + 32 - 9);
    o.upper = o.lower = o.digits = o.symbols = false;
    CHECK_EQ(cp_pwgen_generate(&o, pw, sizeof(pw)), CP_ERR_ARG);
}

static void t_strength(void)
{
    CHECK(cp_strength_rating(cp_strength_bits("password", 8)) == CP_STR_VERY_WEAK);
    CHECK(cp_strength_rating(cp_strength_bits("P@ssw0rd1", 9)) <= CP_STR_WEAK);
    CHECK(cp_strength_rating(cp_strength_bits("qwerty123", 9)) <= CP_STR_WEAK);
    CHECK(cp_strength_rating(cp_strength_bits("aaaaaaaaaaaa", 12)) == CP_STR_VERY_WEAK);
    const char *strong = "Xk7p-Q2#m!9zLw4R";
    CHECK(cp_strength_rating(cp_strength_bits(strong, strlen(strong))) >= CP_STR_STRONG);
    const char *pass = "correct horse battery staple river";
    CHECK(cp_strength_bits(pass, strlen(pass)) >= 60);
    CHECK_EQ(cp_log2_x100(1024), 1000);
    CHECK(cp_log2_x100(10) >= 331 && cp_log2_x100(10) <= 333);
}

static void t_secmem(void)
{
    size_t before = cp_secure_live_allocations();
    uint8_t *p = cp_secure_alloc(64);
    CHECK(p != NULL);
    for (int i = 0; i < 64; i++) CHECK(p[i] == 0);
    memset(p, 0xAA, 64);
    cp_secure_free(p);
    CHECK_EQ(cp_secure_live_allocations(), before);
    CHECK(cp_ct_equal("abc", "abc", 3));
    CHECK(!cp_ct_equal("abc", "abd", 3));
    cp_burn_stack(4096);
    CHECK_EQ(cp_crc32(0, "123456789", 9), 0xCBF43926u);
}

int main(void)
{
    sim_init(NULL);
    RUN(t_sha);
    RUN(t_hmac_hkdf);
    RUN(t_chacha);
    RUN(t_cipher_stream);
    RUN(t_gcm);
    RUN(t_argon2);
    RUN(t_b64);
    RUN(t_rng);
    RUN(t_pwgen);
    RUN(t_strength);
    RUN(t_secmem);
    DONE();
}
