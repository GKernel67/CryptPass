/*
 * UI integration tests: drive the real UI state machine with key events,
 * virtual time and USB frames (simulator platform; all hardware MOCKED).
 * SPDX-License-Identifier: Apache-2.0
 */
#include "cp/crypto.h"
#include "cp/io.h"
#include "cp/lockpolicy.h"
#include "cp/secmem.h"
#include "cp/ui.h"
#include "cp/xfer.h"
#include "cptest.h"
#include "sim.h"
#include "sim_script.h"

#define PW "orbit lemon crane velvet tundra"

static void run(const char *script)
{
    char line[256], err[256];
    const char *p = script;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t n = nl ? (size_t)(nl - p) : strlen(p);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        if (!sim_script_line(line, "/tmp", err, sizeof(err))) {
            fprintf(stderr, "  script error at '%s': %s\n", line, err);
            cpt_failures++;
            return;
        }
        cpt_checks++;
        p = nl ? nl + 1 : p + n;
    }
}

static void boot_fresh(void)
{
    memset(sim_flash_raw(), 0xFF, SIM_VAULT_SIZE);
    cp_kv_erase("fail_cnt");
    cp_kv_erase("settings");
    sim_power_cycle();
    sim_clear_power_flags();
    sim_ui_start();
    cp_ui_set_kdf_target(0);
    sim_ui_wait(800);
}

static void create_vault(void)
{
    run("expect setup\nkey OK\ntype " PW "\nkey OK\ntype " PW "\nkey OK\nexpect main\nwait 3000");
}

static void t_setup_rules(void)
{
    boot_fresh();
    run("expect setup\nkey OK\ntype short\nkey OK\nexpect setup\nexpect_toast Too short");
    run("key CLEAR\ntype aaaaaaaaaaaa\nkey OK\nexpect setup\nexpect_toast Too weak");
    /* weak-ish (35..50 bits) asks for confirmation */
    run("key CLEAR\ntype Summer2024!!\nkey OK\nexpect confirm\nkey ESC\nexpect setup");
    /* mismatch */
    run("key CLEAR\ntype " PW "\nkey OK\ntype something else\nkey OK\nexpect setup\nexpect_toast do not match");
    run("key ESC\nkey ESC\nkey OK\nkey CLEAR\ntype " PW "\nkey OK\ntype " PW "\nkey OK\nexpect main");
    CHECK(cp_ui_unlocked());
    CHECK(sim_status_led());
}

static void t_lock_unlock(void)
{
    boot_fresh();
    create_vault();
    run("key LOCK\nexpect lock");
    CHECK(!cp_ui_unlocked());
    CHECK(!sim_status_led());
    CHECK(cp_ui_session()->T == NULL);
    CHECK(!cp_ui_session()->db.open);
    /* frame buffer was cleared on lock, then redrawn with the lock screen */
    run("type nope nope nope\nkey OK\nexpect lock");
    CHECK_EQ(cp_lockpolicy_failures(), 1);
    run("type " PW "\nkey OK\nexpect main");
    CHECK_EQ(cp_lockpolicy_failures(), 0);
    /* power button short press locks */
    run("key POWER\nexpect lock");
    /* FN+ESC produces K_LOCK via keymap; covered by keymap test. */
}

static void t_autolock_and_timers(void)
{
    boot_fresh();
    create_vault();
    /* default auto-lock 5 minutes */
    run("wait 290000\nexpect main");
    CHECK(sim_backlight() <= 20); /* dimmed after 30 s */
    run("wait 6000\nexpect main\nwait 1500\nexpect lock\nexpect_toast Auto-locked");
    /* locked + idle 30 s => display off + deep sleep */
    sim_clear_power_flags();
    run("wait 31000");
    CHECK(sim_slept());
    CHECK(!sim_display_on());
    /* first key only wakes the display */
    run("key OK\nexpect lock");
    CHECK(sim_display_on());
    run("type " PW "\nkey OK\nexpect main");
    /* change auto-lock to 30 s: Settings is menu row 5 */
    run("key HOME\nkey DOWN 5\nkey OK\nexpect settings\nkey LEFT\nkey LEFT\nkey ESC\nexpect main");
    run("wait 29000\nexpect main\nwait 2000\nexpect lock");
    run("type " PW "\nkey OK\nexpect main");
    /* setting persisted across reboot */
    sim_ui_start();
    cp_ui_set_kdf_target(0);
    run("wait 800\nexpect lock\ntype " PW "\nkey OK\nexpect main\nwait 31000\nexpect lock");
}

static void add_entry(const char *title, const char *user)
{
    char s[512];
    snprintf(s, sizeof(s),
             "key HOME\nkey DOWN\nkey OK\nexpect list\nkey MENU\nkey OK\nexpect edit\ntype %s\nkey DOWN\ntype %s\n"
             "key DOWN\nkey MENU\nkey OK\nexpect generator\nkey DOWN 6\nkey OK\nexpect edit\nkey DOWN 5\nkey OK\n"
             "expect entry\nkey ESC\nkey ESC\nexpect main",
             title, user);
    run(s);
}

static void t_entries_search_clipboard(void)
{
    boot_fresh();
    create_vault();
    add_entry("Google", "alice@gmail.com");
    add_entry("HDFC Bank", "alice90");
    add_entry("GitHub", "alice-dev");
    cp_session_t *s = cp_ui_session();
    CHECK_EQ(s->db.n_entries, 3);
    /* saved to flash: generation increases with every save */
    CHECK(s->vs.slot[s->vs.active].generation >= 4);
    /* search from main by typing */
    run("type gi\nexpect list\nkey OK\nexpect entry");
    CHECK_STR(s->db.entries[0].title ? s->db.entries[2].title : "", "GitHub");
    /* copy password to the device clipboard, expires after 30 s */
    run("key p\nexpect_toast Password copied");
    run("wait 31000\nexpect_toast Clipboard cleared");
    /* reveal auto-hides after 15 s: field view closes itself */
    run("key DOWN\nkey OK\nexpect field\nwait 16000\nexpect entry");
    /* favorite toggle */
    run("key f\nwait 3000\nkey ESC\nkey ESC 2\nexpect main\nkey HOME\nkey DOWN 2\nkey OK\nexpect list");
    run("key OK\nexpect entry\nkey DEL\nexpect confirm\nkey y\nexpect list");
    CHECK_EQ(s->db.n_entries, 2);
    CHECK_EQ(s->db.n_deleted, 1);
    /* persistence: reboot and unlock */
    sim_ui_start();
    cp_ui_set_kdf_target(0);
    run("wait 800\ntype " PW "\nkey OK\nexpect main");
    CHECK_EQ(cp_ui_session()->db.n_entries, 2);
}

/* ---------------------------------------------------------------- USB */

static uint8_t seq;
static void usb_send(uint8_t type, const void *pl, uint16_t len)
{
    static cp_xfer_frame_t f;
    f.type = type;
    f.seq = ++seq;
    f.len = len;
    if (len) memcpy(f.payload, pl, len);
    cp_event_t e = {.type = CP_EV_USB_FRAME, .frame = &f};
    sim_ui_event(&e);
}

/* Parse all frames the device sent; return type of the last one, collect EXPORT_CHUNK data. */
static uint8_t usb_recv(uint8_t *data, size_t *dlen, size_t cap)
{
    static uint8_t buf[1 << 20];
    size_t n = sim_usb_take(buf, sizeof(buf));
    cp_xfer_parser_t *p = malloc(sizeof(*p));
    cp_xfer_parser_init(p);
    uint8_t last = 0;
    for (size_t i = 0; i < n; i++) {
        if (cp_xfer_parse_byte(p, buf[i])) {
            last = p->f.type;
            if (p->f.type == CP_X_EXPORT_CHUNK && data && *dlen + p->f.len <= cap) {
                memcpy(data + *dlen, p->f.payload, p->f.len);
                *dlen += p->f.len;
            }
        }
    }
    free(p);
    return last;
}

static void t_usb_export_import(void)
{
    boot_fresh();
    create_vault();
    add_entry("Exported", "bob");
    /* USB mode is off: frames are ignored entirely */
    usb_send(CP_X_EXPORT_BEGIN, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), 0);
    run("key HOME\nkey DOWN 7\nkey OK\nexpect usb");
    CHECK(sim_usb_enabled());
    usb_send(CP_X_HELLO, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_HELLO_RSP);
    /* export denied by the user */
    usb_send(CP_X_EXPORT_BEGIN, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_WAIT);
    run("expect confirm\nkey n\nexpect usb");
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_DENIED);
    /* export confirmed */
    uint8_t *file = malloc(1 << 20);
    size_t flen = 0;
    usb_send(CP_X_EXPORT_BEGIN, NULL, 0);
    usb_recv(NULL, NULL, 0);
    run("key y");
    CHECK_EQ(usb_recv(file, &flen, 1 << 20), CP_X_EXPORT_END);
    CHECK(flen > 500 && cp_rd32(file) == 0x9AA2D903u);
    /* Add another entry, then import the backup back (restores 1 entry). */
    run("key ESC\nexpect main");
    add_entry("After backup", "carol");
    CHECK_EQ(cp_ui_session()->db.n_entries, 2);
    run("key HOME\nkey DOWN 7\nkey OK\nexpect usb");
    uint8_t begin[36];
    cp_wr32(begin, (uint32_t)flen);
    cp_sha256(file, flen, begin + 4);
    usb_send(CP_X_IMPORT_BEGIN, begin, sizeof(begin));
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_WAIT);
    run("key y");
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    for (size_t off = 0; off < flen; off += 4096) {
        uint16_t n = (uint16_t)CP_MIN((size_t)4096, flen - off);
        usb_send(CP_X_IMPORT_CHUNK, file + off, n);
        CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    }
    usb_send(CP_X_IMPORT_END, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    run("expect prompt\ntype wrong\nkey OK\nexpect prompt\nkey CLEAR\ntype " PW "\nkey OK\nexpect confirm\nkey y\nexpect usb");
    CHECK_EQ(cp_ui_session()->db.n_entries, 1);
    run("key ESC\nexpect main");
    /* locking leaves USB mode */
    run("key HOME\nkey DOWN 7\nkey OK\nexpect usb\nkey LOCK\nexpect lock");
    CHECK(!sim_usb_enabled());
    CHECK(!cp_ui_usb_mode());

    /* first-run restore on an empty device */
    boot_fresh();
    run("expect setup\nkey r\nexpect usb");
    usb_send(CP_X_IMPORT_BEGIN, begin, sizeof(begin));
    usb_recv(NULL, NULL, 0);
    run("key y");
    usb_recv(NULL, NULL, 0);
    for (size_t off = 0; off < flen; off += 4096) {
        usb_send(CP_X_IMPORT_CHUNK, file + off, (uint16_t)CP_MIN((size_t)4096, flen - off));
        usb_recv(NULL, NULL, 0);
    }
    usb_send(CP_X_IMPORT_END, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    run("type " PW "\nkey OK\nexpect confirm\nkey y\nexpect main");
    CHECK(cp_ui_unlocked());
    CHECK_EQ(cp_ui_session()->db.n_entries, 1);
    free(file);
}

static void t_usb_firmware(void)
{
    boot_fresh();
    create_vault();
    run("key HOME\nkey DOWN 7\nkey OK\nexpect usb");
    static uint8_t img[10000];
    for (size_t i = 0; i < sizeof(img); i++) img[i] = (uint8_t)(i * 7);
    uint8_t begin[36 + 8];
    cp_wr32(begin, sizeof(img));
    cp_sha256(img, sizeof(img), begin + 4);
    memcpy(begin + 36, "v9.9.9\x01x", 8); /* control char must be sanitised */
    /* low battery: refused */
    sim_power()->soc_pct = 20;
    cp_event_t pe = {.type = CP_EV_POWER};
    sim_ui_event(&pe);
    usb_send(CP_X_FW_BEGIN, begin, sizeof(begin));
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_ERROR);
    sim_power()->soc_pct = 80;
    sim_ui_event(&pe);
    usb_send(CP_X_FW_BEGIN, begin, sizeof(begin));
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_WAIT);
    run("expect confirm\nkey y");
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    /* chunk before begin of wrong type is denied */
    usb_send(CP_X_IMPORT_CHUNK, img, 10);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_DENIED);
    for (size_t off = 0; off < sizeof(img); off += 4096) {
        usb_send(CP_X_FW_CHUNK, img + off, (uint16_t)CP_MIN((size_t)4096, sizeof(img) - off));
        CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    }
    usb_send(CP_X_FW_END, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_OK);
    run("expect confirm\nkey y\nexpect lock");
    CHECK(sim_ota_activated());
    CHECK_EQ(sim_ota_size(), sizeof(img));
    /* tampered image (hash mismatch) is rejected */
    run("type " PW "\nkey OK\nkey HOME\nkey DOWN 7\nkey OK\nexpect usb");
    begin[4] ^= 1;
    usb_send(CP_X_FW_BEGIN, begin, sizeof(begin));
    usb_recv(NULL, NULL, 0);
    run("key y");
    usb_recv(NULL, NULL, 0);
    for (size_t off = 0; off < sizeof(img); off += 4096) {
        usb_send(CP_X_FW_CHUNK, img + off, (uint16_t)CP_MIN((size_t)4096, sizeof(img) - off));
        usb_recv(NULL, NULL, 0);
    }
    usb_send(CP_X_FW_END, NULL, 0);
    CHECK_EQ(usb_recv(NULL, NULL, 0), CP_X_ERROR);
    run("expect usb");
}

static void t_power_policy(void)
{
    boot_fresh();
    create_vault();
    run("power soc=14 usb=0\nexpect_toast Battery low");
    run("power soc=50 temp=66");
    CHECK(sim_shipped());
    CHECK(!cp_ui_unlocked());
}

static void t_keymap(void)
{
    cp_keymap_t m;
    cp_key_t k;
    cp_keymap_init(&m);
    CHECK(cp_keymap_press(&m, 10, false, false, 0, &k) && k.code == K_CHAR && k.ch == 'q');
    CHECK(!cp_keymap_press(&m, CP_PK_SHIFT, false, false, 0, &k)); /* sticky shift */
    CHECK(cp_keymap_press(&m, 10, false, false, 10, &k) && k.ch == 'Q');
    CHECK(cp_keymap_press(&m, 10, false, false, 20, &k) && k.ch == 'q');
    /* double-tap shift = caps lock */
    cp_keymap_press(&m, CP_PK_SHIFT, false, false, 100, &k);
    cp_keymap_press(&m, CP_PK_SHIFT, false, false, 200, &k);
    CHECK(cp_keymap_press(&m, 11, false, false, 300, &k) && k.ch == 'W');
    CHECK(cp_keymap_press(&m, 12, false, false, 400, &k) && k.ch == 'E');
    cp_keymap_press(&m, CP_PK_SHIFT, false, false, 1000, &k);
    CHECK(cp_keymap_press(&m, 12, false, false, 1100, &k) && k.ch == 'e');
    /* FN layer */
    CHECK(cp_keymap_press(&m, 0, false, true, 0, &k) && k.ch == '!');
    CHECK(cp_keymap_press(&m, 50, false, true, 0, &k) && k.code == K_LOCK);
    CHECK(cp_keymap_press(&m, 50, false, false, 0, &k) && k.code == K_ESC);
    CHECK(cp_keymap_press(&m, 29, false, true, 0, &k) && k.code == K_CLEAR);
    CHECK(cp_keymap_press(&m, 43, false, false, 0, &k) && k.code == K_CHAR && k.ch == ' ');
    CHECK(cp_keymap_press(&m, 57, false, false, 0, &k) && k.code == K_LOCK);
    CHECK_STR(cp_keymap_label(39), "ENTER");
}

int main(void)
{
    sim_init(NULL);
    RUN(t_keymap);
    RUN(t_setup_rules);
    RUN(t_lock_unlock);
    RUN(t_autolock_and_timers);
    RUN(t_entries_search_clipboard);
    RUN(t_usb_export_import);
    RUN(t_usb_firmware);
    RUN(t_power_policy);
    cp_ui_deinit();
    CHECK_EQ(cp_secure_live_allocations(), 2); /* long-lived render scratch buffers */
    DONE();
}
