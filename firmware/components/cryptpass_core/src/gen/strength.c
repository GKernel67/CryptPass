/*
 * Heuristic password strength estimator. Deliberately conservative; not zxcvbn.
 * SPDX-License-Identifier: Apache-2.0
 */
#include <ctype.h>
#include <string.h>

#include "cp/pwgen.h"
#include "cp/secmem.h"

/* A small list of very common passwords / base words (lowercase, de-leeted). */
static const char *const COMMON[] = {
    "password", "passw0rd", "qwerty", "qwertyuiop", "letmein", "welcome", "admin", "administrator", "iloveyou",
    "monkey", "dragon", "football", "cricket", "baseball", "master", "sunshine", "princess", "shadow", "superman",
    "batman", "trustno", "hello", "freedom", "whatever", "qazwsx", "login", "starwars", "secret", "india", "mumbai",
    "delhi", "bangalore", "computer", "internet", "michael", "charlie", "jordan", "summer", "winter", "flower",
    "google", "facebook", "samsung", "apple", "abc", "abcd", "abcdef", "changeme", "default", "guest", "root",
    "test", "love", "god", "jesus", "krishna", "ganesh", "shiva", "money", "pokemon", "naruto", "killer", "pass",
    "asdf", "zxcv", "user", "access", "matrix", "hunter", "ranger", "soccer", "hockey", "tigger", "cheese",
    "cookie", "chocolate", "biscuit", "banana", "orange", "purple", "silver", "golden", "diamond", "lucky",
    "family", "friends", "mother", "father", "angel", "baby", "lovely", "cryptpass", "keepass",
};

static const char *const KEYROWS[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm", "1234567890", "1qaz2wsx3edc"};

static char deleet(char c)
{
    switch (c) {
    case '@': case '4': return 'a';
    case '0': return 'o';
    case '1': case '!': case '|': return 'i';
    case '3': return 'e';
    case '$': case '5': return 's';
    case '7': case '+': return 't';
    case '8': return 'b';
    case '9': return 'g';
    default: return (char)tolower((unsigned char)c);
    }
}

static int class_pool(const char *pw, size_t len)
{
    bool lo = false, up = false, di = false, sy = false, ot = false;
    for (size_t i = 0; i < len; i++) {
        unsigned char c = (unsigned char)pw[i];
        if (c >= 'a' && c <= 'z') lo = true;
        else if (c >= 'A' && c <= 'Z') up = true;
        else if (c >= '0' && c <= '9') di = true;
        else if (c >= 0x20 && c < 0x7f) sy = true;
        else ot = true;
    }
    return (lo ? 26 : 0) + (up ? 26 : 0) + (di ? 10 : 0) + (sy ? 33 : 0) + (ot ? 100 : 0);
}

int cp_strength_bits(const char *pw, size_t len)
{
    if (len == 0) return 0;
    if (len > 256) len = 256;
    char norm[257];
    for (size_t i = 0; i < len; i++) norm[i] = deleet(pw[i]);
    norm[len] = 0;

    int pool = class_pool(pw, len);
    uint32_t per_char = cp_log2_x100((uint32_t)(pool < 2 ? 2 : pool)); /* x100 */
    /* Mark characters covered by common words or keyboard runs (cost ~ 1 bit each + word cost). */
    uint8_t covered[256];
    memset(covered, 0, sizeof(covered));
    uint32_t bits_x100 = 0;
    for (size_t w = 0; w < CP_ARRAY_LEN(COMMON); w++) {
        size_t wl = strlen(COMMON[w]);
        if (wl < 3 || wl > len) continue;
        for (size_t i = 0; i + wl <= len; i++) {
            if (!memcmp(norm + i, COMMON[w], wl)) {
                bool fresh = false;
                for (size_t k = 0; k < wl; k++)
                    if (!covered[i + k]) fresh = true;
                if (!fresh) continue;
                for (size_t k = 0; k < wl; k++) covered[i + k] = 1;
                bits_x100 += 1000; /* ~ log2(dictionary of ~1000 words) */
            }
        }
    }
    for (size_t r = 0; r < CP_ARRAY_LEN(KEYROWS); r++) {
        size_t rl = strlen(KEYROWS[r]);
        for (size_t i = 0; i + 4 <= len; i++) {
            size_t k = 0;
            const char *p = strchr(KEYROWS[r], norm[i]);
            if (!p) continue;
            while (i + k < len && p + k < KEYROWS[r] + rl && norm[i + k] == p[k]) k++;
            if (k >= 4) {
                for (size_t j = 0; j < k; j++) covered[i + j] = 1;
                bits_x100 += 400;
            }
        }
    }
    /* Word-like runs (pronounceable letter runs of 3..12 chars) are costed as
     * one word from a large dictionary (~2^13) instead of per character, so
     * passphrases are not over-estimated. Random letter strings rarely look
     * pronounceable (few vowels, long consonant clusters) and keep per-char cost. */
    for (size_t i = 0; i < len;) {
        if (covered[i] || !isalpha((unsigned char)pw[i])) {
            i++;
            continue;
        }
        size_t j = i;
        while (j < len && !covered[j] && isalpha((unsigned char)pw[j])) j++;
        size_t rl = j - i;
        if (rl >= 3 && rl <= 12) {
            int vowels = 0, run = 0, max_run = 0;
            bool upper_inside = false;
            for (size_t k = i; k < j; k++) {
                char c = (char)tolower((unsigned char)pw[k]);
                bool v = strchr("aeiouy", c) != NULL;
                vowels += v;
                run = v ? 0 : run + 1;
                if (run > max_run) max_run = run;
                if (k > i && isupper((unsigned char)pw[k])) upper_inside = true;
            }
            if (vowels * 4 >= (int)rl && max_run <= 3 && !upper_inside) {
                bits_x100 += 1300 + (isupper((unsigned char)pw[i]) ? 100 : 0);
                for (size_t k = i; k < j; k++) covered[k] = 1;
            }
        }
        i = j;
    }
    for (size_t i = 0; i < len; i++) {
        if (covered[i]) continue;
        if (i > 0) {
            int d = (unsigned char)pw[i] - (unsigned char)pw[i - 1];
            if (d == 0) { bits_x100 += 100; continue; }          /* repeat */
            if (d == 1 || d == -1) { bits_x100 += 150; continue; } /* sequence */
        }
        bits_x100 += per_char;
    }
    cp_memzero(norm, sizeof(norm));
    return (int)(bits_x100 / 100);
}

cp_strength_t cp_strength_rating(int bits)
{
    if (bits < 28) return CP_STR_VERY_WEAK;
    if (bits < 36) return CP_STR_WEAK;
    if (bits < 60) return CP_STR_REASONABLE;
    if (bits < 100) return CP_STR_STRONG;
    return CP_STR_VERY_STRONG;
}

const char *cp_strength_label(cp_strength_t s)
{
    static const char *const L[] = {"Very weak", "Weak", "Reasonable", "Strong", "Very strong"};
    return L[s];
}
