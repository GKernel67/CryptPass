/*
 * Main menu, entry lists (all / favorites / group browser / search).
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

#include "cp/secmem.h"
#include "ui_int.h"

/* ==================================================================== MAIN */

enum { M_SEARCH, M_ALL, M_FAV, M_GROUPS, M_GEN, M_SETTINGS, M_DB, M_USB, M_INFO, M_BATT, M_LOCK, M_COUNT };
static const char *const M_LABEL[M_COUNT] = {"Search",          "All entries",   "Favorites",   "Groups",
                                             "Password generator", "Settings",   "Database",    "USB transfer mode",
                                             "Device information", "Battery",    "Lock"};
static const int M_ICON[M_COUNT] = {ICON_SEARCH, ICON_LIST, ICON_STAR, ICON_FOLDER, ICON_DICE, ICON_GEAR,
                                    ICON_DB,     ICON_USB,  ICON_INFO, ICON_BATT,   ICON_LOCK};
static lst_t m_lst = {.count = M_COUNT};

static void main_row(int i, int x, int y, int w, int h, bool sel)
{
    uint16_t c = sel ? C_WHITE : C_TEXT;
    gfx_icon(M_ICON[i], x + 12, y + (h - 16) / 2, sel ? C_WHITE : C_ACCENT);
    gfx_text(&CP_FONT_BODY, x + 40, y + (h - 20) / 2, M_LABEL[i], c);
    char right[32] = "";
    if (i == M_ALL) snprintf(right, sizeof(right), "%lu", (unsigned long)G.ses.db.n_entries);
    if (i == M_FAV) {
        uint16_t tmp[1];
        (void)tmp;
        int n = 0;
        for (uint32_t k = 0; k < G.ses.db.n_entries; k++) n += cp_db_entry_is_favorite(&G.ses.db.entries[k]);
        snprintf(right, sizeof(right), "%d", n);
    }
    if (i == M_USB && G.usb_mode) snprintf(right, sizeof(right), "ON");
    if (right[0]) gfx_text(&CP_FONT_SMALL, x + w - 16 - gfx_text_width(&CP_FONT_SMALL, right), y + (h - 16) / 2, right, C_DIM);
}

static void main_render(void)
{
    ui_title(G.ses.db.name && *G.ses.db.name ? G.ses.db.name : "Vault");
    /* anti-phishing phrase: only a genuine, unlocked device can show it */
    int y = CT_Y + 4;
    if (G.ses.db.phrase && *G.ses.db.phrase) {
        gfx_icon(ICON_CHECK, MARGIN, y + 4, C_OK);
        gfx_text_clip(&CP_FONT_BODY, MARGIN + 22, y + 2, G.ses.db.phrase, C_OK, CP_LCD_W - MARGIN);
    } else {
        gfx_text(&CP_FONT_SMALL, MARGIN, y + 4, "Tip: set an anti-phishing phrase in Settings", C_DIM);
    }
    gfx_hline(0, y + 26, CP_LCD_W, C_LINE);
    lst_draw(&m_lst, 0, y + 28, CP_LCD_W, CT_H - 32, ROW_H, main_row);
    ui_hints("OK Open  Type to search  LOCK Lock");
}

static void main_open(int i)
{
    switch (i) {
    case M_SEARCH: list_open(CP_Q_SEARCH, 0, NULL); break;
    case M_ALL: list_open(CP_Q_ALL, 0, NULL); break;
    case M_FAV: list_open(CP_Q_FAVORITES, 0, NULL); break;
    case M_GROUPS: list_open(CP_Q_GROUP, 0, NULL); break;
    case M_GEN: gen_open(false); break;
    case M_SETTINGS: ui_push(&SCR_SETTINGS); break;
    case M_DB: ui_push(&SCR_DB); break;
    case M_USB: usb_open(); break;
    case M_INFO: ui_push(&SCR_INFO); break;
    case M_BATT: ui_push(&SCR_BATTERY); break;
    case M_LOCK: ui_lock("Locked"); break;
    default: break;
    }
}

static bool main_key(const cp_key_t *k)
{
    if (lst_key(&m_lst, k)) return true;
    if (k->code == K_OK || k->code == K_ENTER) {
        main_open(m_lst.sel);
        return true;
    }
    if (k->code == K_CHAR && k->ch > ' ') {
        char s[5] = {0};
        utf8_encode(k->ch, s);
        list_open(CP_Q_SEARCH, 0, s);
        return true;
    }
    return false;
}

screen_t SCR_MAIN = {.name = "main", .render = main_render, .key = main_key};

/* ==================================================================== LIST */

static cp_query_kind_t l_kind;
static int l_group;
static uint16_t *l_idx;       /* entries */
static uint16_t l_sub[CP_MAX_GROUPS];
static int l_nsub, l_nent;
static lst_t l_lst;
static tf_t l_search;
static char l_title[64];

/* stack of (kind, group, sel) so nested group browsing can return */
typedef struct {
    cp_query_kind_t kind;
    int group, sel, top;
} lframe_t;
static lframe_t l_stack[CP_MAX_GROUP_DEPTH + 2];
static int l_depth;

static void list_refresh(void)
{
    if (!l_idx) return;
    if (l_kind == CP_Q_GROUP) l_nsub = cp_db_subgroups(&G.ses.db, l_group, l_sub, CP_MAX_GROUPS);
    else l_nsub = 0;
    l_nent = cp_db_query(&G.ses.db, l_kind, l_group, l_search.buf, l_idx, CP_MAX_ENTRIES);
    l_lst.count = l_nsub + l_nent;
    lst_fix(&l_lst);
    if (l_kind == CP_Q_GROUP) {
        const char *n = G.ses.db.groups[l_group].name;
        snprintf(l_title, sizeof(l_title), "%s", l_group == 0 ? "Groups" : (n ? n : ""));
    } else {
        snprintf(l_title, sizeof(l_title), "%s",
                 l_kind == CP_Q_ALL ? "All entries" : l_kind == CP_Q_FAVORITES ? "Favorites" : "Search");
    }
}

void list_open(cp_query_kind_t kind, int group, const char *initial)
{
    l_depth = 0;
    l_kind = kind;
    l_group = group;
    memset(&l_lst, 0, sizeof(l_lst));
    tf_free(&l_search);
    tf_init(&l_search, 64, false);
    if (initial) tf_set(&l_search, initial, strlen(initial));
    ui_push(&SCR_LIST);
}

static void list_enter(void)
{
    if (!l_idx) l_idx = (uint16_t *)cp_plat_alloc_large(CP_MAX_ENTRIES * sizeof(uint16_t));
    list_refresh();
}

static void list_leave(void)
{
    if (l_idx) cp_plat_free_large(l_idx);
    l_idx = NULL;
    tf_free(&l_search);
    l_depth = 0;
}

static void list_resume(void)
{
    list_refresh();
}

static void list_row(int i, int x, int y, int w, int h, bool sel)
{
    uint16_t c = sel ? C_WHITE : C_TEXT;
    if (i < l_nsub) {
        const cp_group_t *g = &G.ses.db.groups[l_sub[i]];
        gfx_icon(ICON_FOLDER, x + 10, y + (h - 16) / 2, sel ? C_WHITE : C_WARN);
        gfx_text_clip(&CP_FONT_BODY, x + 36, y + (h - 20) / 2, g->name, c, x + w - 60);
        char n[16];
        snprintf(n, sizeof(n), "%d", cp_db_group_count_entries(&G.ses.db, l_sub[i], true));
        gfx_text(&CP_FONT_SMALL, x + w - 16 - gfx_text_width(&CP_FONT_SMALL, n), y + (h - 16) / 2, n, C_DIM);
        return;
    }
    const cp_entry_t *e = &G.ses.db.entries[l_idx[i - l_nsub]];
    bool fav = cp_db_entry_is_favorite(e);
    gfx_icon(fav ? ICON_STAR : ICON_KEY, x + 10, y + (h - 16) / 2, sel ? C_WHITE : (fav ? C_WARN : C_DIM));
    int title_max = x + w / 2 + 60;
    gfx_text_clip(&CP_FONT_BODY, x + 36, y + (h - 20) / 2, e->title && *e->title ? e->title : "(untitled)", c,
                  title_max);
    if (e->user && *e->user)
        gfx_text_clip(&CP_FONT_SMALL, title_max + 10, y + (h - 16) / 2, e->user, sel ? C_WHITE : C_DIM, x + w - 10);
}

static void list_render(void)
{
    ui_title(l_title);
    int y = CT_Y + 4;
    if (l_kind == CP_Q_SEARCH) {
        gfx_icon(ICON_SEARCH, MARGIN, y + 9, C_ACCENT);
        tf_draw(&l_search, MARGIN + 22, y, CP_LCD_W - 2 * MARGIN - 22, 34, true, &CP_FONT_BODY);
        y += 40;
    } else if (l_kind == CP_Q_GROUP && l_group != 0) {
        gfx_text(&CP_FONT_SMALL, MARGIN, y + 2, "In group:", C_DIM);
        gfx_text_clip(&CP_FONT_SMALL, MARGIN + 80, y + 2, G.ses.db.groups[l_group].name, C_TEXT, CP_LCD_W - MARGIN);
        y += 22;
    }
    int h = CT_Y + CT_H - y - 2;
    if (l_lst.count == 0) {
        gfx_text_center(&CP_FONT_BODY, y + 60, l_kind == CP_Q_SEARCH ? "No matches" : "No entries", C_DIM);
        gfx_text_center(&CP_FONT_SMALL, y + 90, "MENU: new entry", C_DIM);
    } else {
        lst_draw(&l_lst, 0, y, CP_LCD_W, h, ROW_H, list_row);
    }
    char hint[96];
    snprintf(hint, sizeof(hint), "%d item(s)  OK Open  MENU New/actions  %s", l_lst.count,
             l_kind == CP_Q_SEARCH ? "Type to filter" : "ESC Back");
    ui_title(l_title);
    G.hints = NULL;
    static char hint_buf[96];
    memcpy(hint_buf, hint, sizeof(hint));
    ui_hints(hint_buf);
}

static const char *const GROUP_ACTIONS[] = {"New entry here", "New subgroup", "Rename group", "Delete group"};
static const char *const LIST_ACTIONS[] = {"New entry"};

static void list_result(int id, int v)
{
    if (id == 1) { /* group actions */
        if (v == 0) edit_open(-1, l_group);
        else if (v == 1) dlg_prompt(2, "New subgroup", "Name of the new group", false, 64, NULL);
        else if (v == 2 && l_group != 0)
            dlg_prompt(3, "Rename group", "New name", false, 64, G.ses.db.groups[l_group].name);
        else if (v == 3 && l_group != 0)
            dlg_confirm(4, "Delete group", "Delete this (empty) group? Groups with entries or subgroups cannot be deleted.", true);
        else if (v >= 2) ui_toast("The top-level group cannot be changed", C_WARN);
    } else if (id == 2 && v == 1) {
        size_t n;
        const char *name = dlg_prompt_text(&n);
        int idx;
        int rc = n ? cp_db_group_add(&G.ses.db, l_group, name, &idx) : CP_ERR_ARG;
        if (rc) ui_error(rc);
        else ui_save();
    } else if (id == 3 && v == 1) {
        size_t n;
        const char *name = dlg_prompt_text(&n);
        if (n) {
            cp_db_set_str(&G.ses.db, &G.ses.db.groups[l_group].name, name, n);
            cp_db_touch(&G.ses.db, &G.ses.db.groups[l_group].times);
            ui_save();
        }
    } else if (id == 4 && v == 1) {
        int rc = cp_db_group_delete(&G.ses.db, l_group);
        if (rc) {
            ui_toast(rc == CP_ERR_STATE ? "Group is not empty" : cp_err_str(rc), C_BAD);
        } else {
            /* go up one level */
            if (l_depth > 0) {
                l_depth--;
                l_group = l_stack[l_depth].group;
            } else {
                l_group = 0;
            }
            ui_save();
        }
    } else if (id == 5 && v == 0) {
        edit_open(-1, 1 < (int)G.ses.db.n_groups ? 1 : 0);
    }
    list_refresh();
}

static void list_job_done(uint32_t id, int rc)
{
    if (id == JOB_SAVE) {
        if (rc) ui_error(rc);
        list_refresh();
    }
}

static bool list_key(const cp_key_t *k)
{
    if (lst_key(&l_lst, k)) return true;
    if (k->code == K_OK || k->code == K_ENTER) {
        if (l_lst.count == 0) return true;
        int i = l_lst.sel;
        if (i < l_nsub) {
            if (l_depth < (int)CP_ARRAY_LEN(l_stack)) {
                l_stack[l_depth++] = (lframe_t){l_kind, l_group, l_lst.sel, l_lst.top};
                l_group = l_sub[i];
                memset(&l_lst, 0, sizeof(l_lst));
                list_refresh();
            }
        } else {
            G.entry = l_idx[i - l_nsub];
            ui_push(&SCR_ENTRY);
        }
        return true;
    }
    if (k->code == K_ESC) {
        if (l_kind == CP_Q_SEARCH && l_search.len) {
            tf_clear(&l_search);
            list_refresh();
        } else if (l_depth > 0) {
            lframe_t f = l_stack[--l_depth];
            l_group = f.group;
            list_refresh();
            l_lst.sel = f.sel;
            l_lst.top = f.top;
            lst_fix(&l_lst);
        } else {
            ui_pop();
        }
        return true;
    }
    if (k->code == K_MENU) {
        if (l_kind == CP_Q_GROUP) dlg_choose(1, "Group actions", GROUP_ACTIONS, 4, 0);
        else dlg_choose(5, "Actions", LIST_ACTIONS, 1, 0);
        return true;
    }
    if (l_kind == CP_Q_SEARCH) {
        if (tf_key(&l_search, k)) {
            l_lst.sel = l_lst.top = 0;
            list_refresh();
        }
        return true;
    }
    /* typing in other lists jumps to search */
    if (k->code == K_CHAR && k->ch > ' ') {
        char s[5] = {0};
        utf8_encode(k->ch, s);
        l_kind = CP_Q_SEARCH;
        l_depth = 0;
        tf_set(&l_search, s, strlen(s));
        memset(&l_lst, 0, sizeof(l_lst));
        list_refresh();
        return true;
    }
    return false;
}

screen_t SCR_LIST = {.name = "list",
                     .enter = list_enter,
                     .leave = list_leave,
                     .resume = list_resume,
                     .render = list_render,
                     .key = list_key,
                     .result = list_result,
                     .job_done = list_job_done};
