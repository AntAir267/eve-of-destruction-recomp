/*
 * pc_menu.c - this port's settings in the game's own menus: OPTIONS > SETUP
 * gets a fourth button, DISPLAY, which opens a screen of rows; A turns to
 * the next four.
 *
 * And the main menu gets QUIT on B, which does nothing there in the game: its
 * four places are painted into its picture, so a prompt opposite ACCEPT takes
 * the art other menus have for BACK. It asks in the game's own yes / no box.
 *
 * The DISPLAY screen is one the game has and never shows on the Xbox (0x000FE640,
 * display.lyt: 4:3 / 16:9, sound mode, screen adjust; optionsxb.lyt has no
 * button for it). It is run as it is, with this port's rows in place of its
 * own, so the art, the font, the sounds and the pad's focus are the game's.
 *
 * How the game builds a menu screen [verified: disassembly of 0x000D3EE0,
 * 0x000D3940, 0x000D3FC0 and 0x000D2190; the layouts of uiaction.res]:
 * - A layout (LAYT resource, version 5) is a header of 0x68 bytes and records
 *   of 0x134, one per widget, ended by a record of type 0. The loader puts
 *   the address of the first record at header + 0x64 and every reader starts
 *   from there. A record: +0x00 type, +0x04 style, +0x08 x, +0x0C y, +0x14
 *   width, +0x18 height, +0x20 name, +0x40 text or picture.
 * - A dialog is { layout name, item table, frame callback, layout, second
 *   layout }. An item is 5 words (name, type, a, b, c); type 0x7B ends them.
 *   A button (record type 2) takes the item of its name with type 0: a its
 *   press handler, b the dialog's result. A row turned with left and right
 *   (record type 0x31) takes type 0x10: b a list of choices, { vtable,
 *   char **texts, count, int *index }.
 *
 * So a button or a row is a record in a copy of the layout and an item in a
 * copy of the table; the game's files are not changed. The copies stay
 * allocated, since a loaded layout keeps their address.
 */
#include "pc_menu.h"

#include <stdio.h>
#include <string.h>

#include "recomp_types.h"

#if defined(XBOXRECOMP_HAVE_OVERLAY)
#include "overlay/xbox_settings_rows.h"
#include "settings.h"

#define LAYOUT_FIRST  0x64u
#define LAYOUT_HEAD   0x68u
#define REC_SIZE      0x134u
#define REC_X         0x08u
#define REC_Y         0x0Cu
#define REC_NAME      0x20u
#define REC_TEXT      0x40u
#define REC_FRAME     0x9Cu          /* a button picture: 0 A, 1 B */
#define RECS_MAX      48u
#define ITEM_SIZE     0x14u
#define ITEMS_MAX     24u
#define ITEM_BUTTON   0x00u
#define ITEM_KEY      0x06u          /* a press handler, b the result, c the key */
#define ITEM_CHOICES  0x10u
#define ITEM_END      0x7Bu
#define ROW_CHOICES   0x31u

#define CHOICES_VTBL  0x0020D508u    /* the game's list-of-texts class */
#define BUTTON_PRESS  0x000F4E90u    /* the press handler of SETUP's buttons */
#define SETUP_LAYOUT  0x0020D5E0u    /* "setup.lyt" */
#define SETUP_RECORDS 34u
#define SETUP_RESULT  3u             /* SETUP's own are 0-2; its loop (0x000FE920) ignores others */
#define DISP_LAYOUT   0x0020D518u    /* "display.lyt" */
#define DISP_RECORDS  32u
#define DISP_MORE     4u             /* 0x000FE640 knows 3 (screen adjust) and ends on the rest */
#define KEY_A         0x0Du          /* B is 0x1B (0x00159310, the pad's keys) */
#define NO_NAME       0x001E384Au    /* the empty name of the game's own handlers */

#define MAIN_LAYOUT   0x0020D060u    /* "main.lyt", shown by 0x000FB5D0 */
#define MAIN_RECORDS  9u
#define KEY_B         0x1Bu
#define QUIT_PRESS    0x000F5290u    /* a handler only 0x000F52B0's menu names; hooked for ours */

#define ROWS_MAX      4
#define CHOICES_MAX   12
#define TEXT_MAX      40u

uint32_t xbox_HeapAlloc(uint32_t size, uint32_t alignment);
extern void sub_000FE640(void);
extern void sub_000D4320(void);      /* yes / no box: stdcall(title, message, callback), al 1 for yes */
void eod_quit(const char *why);      /* main.c */

enum { UP_NONE, UP_SETUP, UP_DISPLAY, UP_MAIN };
static int s_loading;                /* the screen whose layout the runner loads next */
static int s_want_display;           /* 0x000FE640 is running for our button */
static uint32_t s_result;            /* what our screen ended with */

typedef struct { uint32_t recs, items; } copies;
typedef struct { uint32_t name, choices, texts, text, index; } row_mem;
static copies s_setup, s_disp, s_main;
static int s_main_up;                /* the main menu is up, with QUIT */
static row_mem s_row[ROWS_MAX];
static uint32_t s_button_name, s_quit_title, s_quit_text;

/* ── guest memory ── */

static void put_text(uint32_t va, const char *s, uint32_t max)
{
    uint32_t i;
    for (i = 0; s[i] && i + 1 < max; i++)
        MEM8(va + i) = (uint8_t)s[i];
    MEM8(va + i) = 0;
}

static int text_is(uint32_t va, const char *s)
{
    do {
        if (MEM8(va) != (uint8_t)*s)
            return 0;
        va++;
    } while (*s++);
    return 1;
}

static void copy(uint32_t to, uint32_t from, uint32_t bytes)
{
    uint32_t i;
    for (i = 0; i < bytes; i += 4)
        MEM32(to + i) = MEM32(from + i);
}

static int alloc_once(void)
{
    const uint32_t scr = RECS_MAX * REC_SIZE + ITEMS_MAX * ITEM_SIZE;
    const uint32_t row = 0x10 + 0x10 + CHOICES_MAX * 4 + CHOICES_MAX * TEXT_MAX + 0x10;
    uint32_t p, i;

    if (s_setup.recs)
        return 1;
    p = xbox_HeapAlloc(3 * scr + ROWS_MAX * row + 0x40, 16);
    if (!p)
        return 0;
    s_setup.items = p + RECS_MAX * REC_SIZE;
    s_disp.recs = p + scr;
    s_disp.items = s_disp.recs + RECS_MAX * REC_SIZE;
    s_main.recs = p + 2 * scr;
    s_main.items = s_main.recs + RECS_MAX * REC_SIZE;
    for (i = 0; i < ROWS_MAX; i++) {
        uint32_t r = p + 3 * scr + i * row;
        s_row[i].name = r;
        s_row[i].choices = r + 0x10;
        s_row[i].texts = r + 0x20;
        s_row[i].text = s_row[i].texts + CHOICES_MAX * 4;
        s_row[i].index = s_row[i].text + CHOICES_MAX * TEXT_MAX;
    }
    s_button_name = p + 3 * scr + ROWS_MAX * row;
    s_quit_title = s_button_name + 0x10;
    s_quit_text = s_button_name + 0x20;
    put_text(s_quit_title, "Quit", 0x10);
    put_text(s_quit_text, "Quit the game?", 0x20);
    put_text(s_button_name, "pc_display", 0x10);
    s_setup.recs = p;
    return 1;
}

/* The item table at `to`: `first` of ours, then the game's. 0: no room. */
static int items_after(uint32_t to, uint32_t first, uint32_t from)
{
    uint32_t n = 0;
    while (MEM32(from + n * ITEM_SIZE + 4) != ITEM_END)
        if (++n + first + 1 > ITEMS_MAX)
            return 0;
    copy(to + first * ITEM_SIZE, from, (n + 1) * ITEM_SIZE);
    return 1;
}

static void put_item(uint32_t at, uint32_t name, uint32_t type, uint32_t a, uint32_t b)
{
    MEM32(at + 0x00) = name;
    MEM32(at + 0x04) = type;
    MEM32(at + 0x08) = a;
    MEM32(at + 0x0C) = b;
    MEM32(at + 0x10) = 0;
}

/* The layout's records, when there are as many as the disc this was written
 * for has; else 0 and the menu stays the game's. */
static uint32_t known_records(uint32_t layout, uint32_t count, const char *what)
{
    uint32_t src = layout + LAYOUT_HEAD, n = 0;

    while (n <= count && MEM32(src + n * REC_SIZE))
        n++;
    if (n == count)
        return src;
    fprintf(stderr, "[EOD] menu: %s is not the layout known; left as it is\n", what);
    return 0;
}

/* ── the rows ── */

/* Every row this port offers, in order. A row holds about 19 letters of the
 * game's font, so the names are short; a NULL name: the value says it all. */
static const struct { xs_id id; const char *name; } k_rows[] = {
    { XS_GRAPHICS_RENDER_SCALE, NULL },
    { XS_DISPLAY_ASPECT,        "Picture" },
    { XS_GRAPHICS_AA,           "Smoothing" },
    { XS_GRAPHICS_ANISO,        "Filtering" },
    { XS_DISPLAY_FRAME_PACING,  "Pacing" },
    { EOD_XS_SKIP_INTRO,        "Skip intro" },
    { EOD_XS_CAR_DETAIL,        "Car detail" },
    { EOD_XS_SHADOW_REACH,      "Shadows" },
};
#define ROWS_ALL ((int)(sizeof k_rows / sizeof k_rows[0]))
#define ROW_LETTERS 19

static int s_page, s_pages;
static int s_shown[ROWS_MAX], s_rows;           /* this page's, as k_rows indexes */
static double s_value[ROWS_MAX][CHOICES_MAX];   /* what each choice sets */
static uint32_t s_opened[ROWS_MAX];             /* the choice each row opened with */

/* The rows of page s_page, of those offered here (frame pacing needs a
 * window, say). */
static void pick_rows(void)
{
    int i, n = 0;

    s_rows = 0;
    for (i = 0; i < ROWS_ALL; i++) {
        if (!xbox_SettingRowOffered(k_rows[i].id))
            continue;
        if (n / ROWS_MAX == s_page)
            s_shown[s_rows++] = i;
        n++;
    }
    s_pages = (n + ROWS_MAX - 1) / ROWS_MAX;
}

/* "Match screen (1280x800)" is longer than a row: "Screen 1280x800", or the
 * size alone (bare) where more has to follow it. */
static void shorten_match(char *val, int bare)
{
    static const char match[] = "Match screen (";
    char size[32], *end;

    if (strncmp(val, match, sizeof match - 1) != 0)
        return;
    snprintf(size, sizeof size, "%s", val + sizeof match - 1);
    if ((end = strchr(size, ')')) != NULL)
        *end = 0;
    snprintf(val, 32, "%s%s", bare ? "" : "Screen ", size);
}

static void row_text(int row, double v, int locked, char *t, unsigned size)
{
    const xs_id id = k_rows[row].id;
    const xs_setting *s = xbox_SettingGet(id);
    const char *name = k_rows[row].name;
    int restart = !locked && xbox_SettingRowWhen(id) == XS_WHEN_RESTART && v != s->launch;
    char val[32];

    /* Always the toolkit's words, never a sum: a stored value can be a place
     * in a list (the resolution's will be). */
    xbox_SettingRowValueText(id, v, val, sizeof val);
    shorten_match(val, restart);
    /* A choice that waits for a restart says so, in place of the name. */
    if (restart)
        snprintf(t, size, "%s (restart)", val);
    else if (name && strlen(name) + 1 + strlen(val) <= ROW_LETTERS)
        snprintf(t, size, "%s %s", name, val);
    else
        snprintf(t, size, "%s", val);
}

static void fill_row(int i)
{
    const xs_id id = k_rows[s_shown[i]].id;
    const xs_setting *s = xbox_SettingGet(id);
    int locked = xbox_SettingRowInactive(id), k, n = 0, now = 0;
    char t[TEXT_MAX];

    if (!locked)
        n = xbox_SettingRowValues(id, s_value[i], CHOICES_MAX);
    if (n > CHOICES_MAX)
        n = CHOICES_MAX;
    for (k = 0; k < n && s_value[i][k] != s->value; k++)
        ;
    now = k;
    if (k >= n) {           /* locked, or a value the row does not offer: only show it */
        s_value[i][0] = s->value;
        n = 1;
        now = 0;
    }
    for (k = 0; k < n; k++) {
        uint32_t at = s_row[i].text + (uint32_t)k * TEXT_MAX;
        row_text(s_shown[i], s_value[i][k], locked, t, sizeof t);
        put_text(at, t, TEXT_MAX);
        MEM32(s_row[i].texts + 4u * (uint32_t)k) = at;
    }
    MEM32(s_row[i].index) = (uint32_t)now;
    MEM32(s_row[i].choices + 0x0) = CHOICES_VTBL;
    MEM32(s_row[i].choices + 0x4) = s_row[i].texts;
    MEM32(s_row[i].choices + 0x8) = (uint32_t)n;
    MEM32(s_row[i].choices + 0xC) = s_row[i].index;
    snprintf(t, sizeof t, "pc_row%d", i);
    put_text(s_row[i].name, t, 0x10);
    s_opened[i] = (uint32_t)now;
}

static void keep_row(int i)
{
    const xs_id id = k_rows[s_shown[i]].id;
    uint32_t now = MEM32(s_row[i].index);

    if (now == s_opened[i] || now >= CHOICES_MAX)
        return;
    xbox_SettingSet(id, s_value[i][now]);
    fprintf(stderr, "[EOD] menu: %s = %g\n", xbox_SettingGet(id)->key, s_value[i][now]);
}

/* ── the screens ── */

/* SETUP's three buttons (records 14-16) and their covers (21-23) sit on a
 * board with three places; OPTIONS has one with four at the same spot. Ours
 * goes last, and all take OPTIONS' places. */
static void setup_layout(uint32_t layout)
{
    uint32_t src = known_records(layout, SETUP_RECORDS, "setup.lyt"), i, d = s_setup.recs;

    if (!src || !text_is(src + 12 * REC_SIZE + REC_TEXT, "three_menu.art")
            || !text_is(src + 16 * REC_SIZE + REC_NAME, "units"))
        return;
    copy(d, src, 17 * REC_SIZE);
    copy(d + 17 * REC_SIZE, src + 16 * REC_SIZE, REC_SIZE);
    copy(d + 18 * REC_SIZE, src + 17 * REC_SIZE, 7 * REC_SIZE);     /* 17-23 */
    copy(d + 25 * REC_SIZE, src + 21 * REC_SIZE, REC_SIZE);         /* a fourth cover */
    copy(d + 26 * REC_SIZE, src + 24 * REC_SIZE, (SETUP_RECORDS - 24 + 1) * REC_SIZE);
    put_text(d + 12 * REC_SIZE + REC_TEXT, "menu_chain.art", 0x20);
    put_text(d + 17 * REC_SIZE + REC_NAME, "pc_display", 0x20);
    put_text(d + 17 * REC_SIZE + REC_TEXT, "Display", 0x20);
    for (i = 0; i < 4; i++) {
        MEM32(d + (14 + i) * REC_SIZE + REC_Y) = 276 + 45 * i;
        MEM32(d + (22 + i) * REC_SIZE + REC_Y) = 258 + 45 * i;
    }
    MEM32(layout + LAYOUT_FIRST) = d;
}

/* Records 1-3 of display.lyt are a row (its bar, its text, the oval behind),
 * 4-6 and 7-9 the other two, in a box from y 35 to 203. Ours take their
 * place: 45 apart as the game's, or four 38 apart, which just fill the box. */
static void display_layout(uint32_t layout)
{
    uint32_t src = known_records(layout, DISP_RECORDS, "display.lyt"), d = s_disp.recs, k;
    int i, pitch = s_rows > 3 ? 38 : 45, top = s_rows > 3 ? 46 : 123 - pitch * (s_rows - 1) / 2;

    if (!src || MEM32(src + 2 * REC_SIZE) != ROW_CHOICES
            || !text_is(src + 2 * REC_SIZE + REC_NAME, "display"))
        return;
    copy(d, src, REC_SIZE);
    for (i = 0; i < s_rows; i++) {
        uint32_t r = d + (1 + 3 * (uint32_t)i) * REC_SIZE;
        copy(r, src + REC_SIZE, 3 * REC_SIZE);
        for (k = 0; k < 3; k++)
            MEM32(r + k * REC_SIZE + REC_Y) += (uint32_t)(top + pitch * i - 78);
        copy(r + REC_SIZE + REC_NAME, s_row[i].name, 0x10);
    }
    k = 1 + 3 * (uint32_t)s_rows;
    copy(d + k * REC_SIZE, src + 10 * REC_SIZE, (DISP_RECORDS - 10 + 1) * REC_SIZE);
    /* The button beside A (records 27 and 30, as it slides): "ACCEPT". */
    if (s_pages > 1) {
        put_text(d + (k + 27 - 10) * REC_SIZE + REC_TEXT, "More", 0x10);
        put_text(d + (k + 30 - 10) * REC_SIZE + REC_TEXT, "More", 0x10);
    }
    MEM32(layout + LAYOUT_FIRST) = d;
}

/* main.lyt's records 5 and 6 are the A button and ACCEPT beside it, at the
 * bottom right; copies at the left say QUIT with B (the picture's second
 * button). They go before the fader, which draws over everything. */
static void main_layout(uint32_t layout)
{
    uint32_t src = known_records(layout, MAIN_RECORDS, "main.lyt"), d = s_main.recs;

    if (!src || !text_is(src + 5 * REC_SIZE + REC_NAME, "Control Button")
            || !text_is(src + 6 * REC_SIZE + REC_TEXT, "Generic:ACCEPT"))
        return;
    copy(d, src, 7 * REC_SIZE);
    copy(d + 7 * REC_SIZE, src + 5 * REC_SIZE, 2 * REC_SIZE);
    copy(d + 9 * REC_SIZE, src + 7 * REC_SIZE, (MAIN_RECORDS - 7 + 1) * REC_SIZE);
    MEM32(d + 7 * REC_SIZE + REC_X) = 167;
    MEM32(d + 7 * REC_SIZE + REC_FRAME) = 1;
    MEM32(d + 8 * REC_SIZE + REC_X) = 160;      /* its right edge, as ACCEPT's is 553 */
    put_text(d + 8 * REC_SIZE + REC_TEXT, "Quit", 0x10);
    MEM32(layout + LAYOUT_FIRST) = d;
}

/* The box goes up over the menu, from inside its key handling, as the paint
 * shop's "Apply changes?" does (0x0010A970). Nothing is being saved while
 * the main menu waits for a key: the game saves under dialogs of its own. */
int eod_menu_quit_pressed(void)
{
    static int asking;
    uint32_t yes;

    if (!s_main_up)
        return 0;
    if (asking)
        return 1;
    asking = 1;
    PUSH32(g_esp, 0);
    PUSH32(g_esp, s_quit_text);
    PUSH32(g_esp, s_quit_title);
    PUSH32(g_esp, 0x000F52A4u);
    RECOMP_ABI_CALL(0x000D4320u, sub_000D4320);
    yes = g_eax & 0xFFu;       /* ret 12: the box took its arguments off */
    asking = 0;
    fprintf(stderr, "[EOD] menu: quit? %s\n", yes ? "yes" : "no");
    if (yes) {
        xbox_SettingsFlush();
        eod_quit("the main menu's QUIT");
    }
    return 1;
}

void eod_menu_open(uint32_t dlg, eod_menu_was *was)
{
    uint32_t name = MEM32(dlg);
    int i;

    was->screen = s_loading = UP_NONE;
    if ((name != SETUP_LAYOUT && name != MAIN_LAYOUT && !(name == DISP_LAYOUT && s_want_display))
            || !alloc_once())
        return;
    was->items = MEM32(dlg + 4);
    was->callback = MEM32(dlg + 8);
    if (name == SETUP_LAYOUT) {
        if (!items_after(s_setup.items, 1, was->items))
            return;
        put_item(s_setup.items, s_button_name, ITEM_BUTTON, BUTTON_PRESS, SETUP_RESULT);
        MEM32(dlg + 4) = s_setup.items;
        was->screen = s_loading = UP_SETUP;
        return;
    }
    if (name == MAIN_LAYOUT) {
        if (!items_after(s_main.items, 1, was->items))
            return;
        put_item(s_main.items, NO_NAME, ITEM_KEY, QUIT_PRESS, 0xFFFFFFFFu);
        MEM32(s_main.items + 0x10) = KEY_B;
        MEM32(dlg + 4) = s_main.items;
        was->screen = s_loading = UP_MAIN;
        s_main_up = 1;
        return;
    }
    pick_rows();
    if (!s_rows || !items_after(s_disp.items, (uint32_t)s_rows + 1, was->items))
        return;
    put_item(s_disp.items + (uint32_t)s_rows * ITEM_SIZE, NO_NAME, ITEM_KEY, BUTTON_PRESS,
             s_pages > 1 ? DISP_MORE : 0xFFFFFFFFu);
    MEM32(s_disp.items + (uint32_t)s_rows * ITEM_SIZE + 0x10) = KEY_A;
    for (i = 0; i < s_rows; i++) {
        fill_row(i);
        put_item(s_disp.items + (uint32_t)i * ITEM_SIZE, s_row[i].name, ITEM_CHOICES,
                 0, s_row[i].choices);
    }
    MEM32(dlg + 4) = s_disp.items;
    /* Its frame callback (0x000FE2F0) and its end apply the game's own
     * 4:3 / 16:9 choice, which is not on the screen: keep it as it is. */
    MEM32(dlg + 8) = 0;
    MEM32(0x00290D68) = MEM32(0x00290D64);
    was->screen = s_loading = UP_DISPLAY;
}

void eod_menu_layout(uint32_t name, uint32_t layout)
{
    if (!layout)
        return;
    if (s_loading == UP_SETUP && name == SETUP_LAYOUT)
        setup_layout(layout);
    else if (s_loading == UP_DISPLAY && name == DISP_LAYOUT)
        display_layout(layout);
    else if (s_loading == UP_MAIN && name == MAIN_LAYOUT)
        main_layout(layout);
    else
        return;
    s_loading = UP_NONE;
}

void eod_menu_close(uint32_t dlg, const eod_menu_was *was, uint32_t result)
{
    int i;

    if (was->screen == UP_NONE)
        return;
    MEM32(dlg + 4) = was->items;
    MEM32(dlg + 8) = was->callback;
    if (was->screen == UP_MAIN) {
        s_main_up = 0;
    } else if (was->screen == UP_DISPLAY) {
        for (i = 0; i < s_rows; i++)
            keep_row(i);
        xbox_SettingsFlush();
        s_result = result;
    } else if (result == SETUP_RESULT) {
        s_page = 0;
        do {
            s_result = 0;
            s_want_display = 1;
            PUSH32(g_esp, 0x000FE920u);
            RECOMP_ABI_CALL(0x000FE640u, sub_000FE640);
            s_want_display = 0;
            if (s_result == DISP_MORE)
                s_page = (s_page + 1) % s_pages;
        } while (s_result == DISP_MORE);
    }
}

#else   /* no settings to change: the menus stay the game's */

void eod_menu_open(uint32_t dlg, eod_menu_was *was) { (void)dlg; was->screen = 0; }
void eod_menu_close(uint32_t dlg, const eod_menu_was *was, uint32_t result)
{
    (void)dlg; (void)was; (void)result;
}
void eod_menu_layout(uint32_t name, uint32_t layout) { (void)name; (void)layout; }
int eod_menu_quit_pressed(void) { return 0; }

#endif
