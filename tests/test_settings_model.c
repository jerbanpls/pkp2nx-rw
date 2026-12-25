// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Contract test for include/o2n/settings_model.h: the settings app's game tab
// model, with made-up game.ini data and settings (no game files).
//
// Texts and numbers the header states are checked as stated. Where it only
// says "a short sentence" or leaves an edge open, the expected value is what
// the first implementation answered when it was fed the same input (black
// box), so a rewrite keeps the words the player sees.
//
// Build: cc -std=gnu11 -Wall -Iinclude tests/test_settings_model.c
//        src/common/settings_model.c src/common/config.c src/common/bisect.c
//        src/common/patch.c src/common/peek.c src/common/pgate.c
//        src/common/upscale.c src/common/util.c -o test_settings_model
#include <o2n/settings_model.h>

#include <o2n/upscale.h>

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#ifdef DUMP
#define STR_IS(a, e) printf("S|%s\n", (a))
#define INT_IS(a, e) printf("I|%lld\n", (long long)(a))
#else
#define STR_IS(a, e) do { const char *a_ = (a), *e_ = (e); if (strcmp(a_, e_) != 0) { \
    fprintf(stderr, "line %d: %s gave \"%s\", wanted \"%s\"\n", __LINE__, #a, a_, e_); \
    ++failures; } } while (0)
#define INT_IS(a, e) do { long long a_ = (long long)(a), e_ = (long long)(e); if (a_ != e_) { \
    fprintf(stderr, "line %d: %s gave %lld, wanted %lld\n", __LINE__, #a, a_, e_); \
    ++failures; } } while (0)
#endif
#define UNK_S ""
#define UNK_I 0

// the log is not under test
void o2n_log(int level, const char *fmt, ...) { (void)level; (void)fmt; }

// A text function must cut to the room it is given and always terminate:
// CALL uses OUT and SZ as its buffer and size.


static O2nGameInfo G;       // the options game
static O2nConfig C;

static uint32_t add_opt(O2nGameInfo *gi, const char *name, bool on, const char *label,
                        const char *note, bool patch) {
    uint32_t k = gi->option_count++;
    snprintf(gi->option[k].name, sizeof gi->option[k].name, "%s", name);
    snprintf(gi->option[k].label, sizeof gi->option[k].label, "%s", label);
    snprintf(gi->option[k].note, sizeof gi->option[k].note, "%s", note);
    gi->option[k].default_on = on;
    if (patch) {
        O2nPatch *p = &gi->patch[gi->patch_count++];
        snprintf(p->module, sizeof p->module, "main");
        p->offset = 0x100 + 4 * k;
        p->old_word = 1;
        p->new_word = 2;
        p->option = (uint8_t)(k + 1);
    }
    return k;
}

static void build_options_game(void) {
    memset(&G, 0, sizeof G);
    snprintf(G.name, sizeof G.name, "Options game");
    add_opt(&G, "flag1", false, "Plain flag", "Plain note text", true);            // 0
    add_opt(&G, "flag2", true, "Pair: second flag", "", true);                     // 1
    add_opt(&G, "shadow:full", false, "Shadow: 2048", "", true);                   // 2
    add_opt(&G, "shadow:half", false, "Shadow: 1024", "Half note", true);          // 3
    add_opt(&G, "shadow:off", true, "Shadow: Off", "", true);                      // 4
    add_opt(&G, "aa:fxaa", false, "Anti-aliasing: FXAA", "", true);                // 5
    add_opt(&G, "aa:none", false, "Anti-aliasing: None", "", false);               // 6
    add_opt(&G, "up:fsr1", true, "Upscaler: FSR", "", true);                       // 7
    add_opt(&G, "up:sharp", false, "Upscaler: Sharp", "", true);                   // 8
    add_opt(&G, "gx:one", false, "First variant", "", true);                       // 9
    add_opt(&G, "gx:two", true, "Second variant", "", true);                       // 10
    add_opt(&G, "sw:a", false, "Swap: A", "", false);                              // 11
    add_opt(&G, "sw:b", false, "Swap: B", "", true);                               // 12
    add_opt(&G, "plain3", false, "Third", "", false);                              // 13
    add_opt(&G, "nn:x", false, "Norm: X", "", false);                              // 14
    add_opt(&G, "nn:y", false, "Norm: Y", "", false);                              // 15
    add_opt(&G, "gz:lone", false, "Lonely: Group", "", true);                      // 16
    G.shader_swap[0].key = 1;
    G.shader_swap[0].instead = 2;
    G.shader_swap[0].option = 12;  // option 11 + 1
    G.shader_swap_count = 1;
    snprintf(G.upscale_group, sizeof G.upscale_group, "up");
}

// The model has one set of calls for all rows; these name them by what is asked.
#define ROW(k) (&(O2nRow){.kind = O2N_ROW_##k})

static O2nRowState state_of(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row) {
    O2nConfig def;
    if (!cfg) {
        o2n_config_defaults(&def);
        cfg = &def;
    }
    return o2n_row_state(gi, cfg, row);
}

static void copy(char *out, size_t size, O2nText text) { snprintf(out, size, "%s", text.s); }

#define CHOICE(name, kind)                                                              \
    static uint32_t name##_choice(const O2nGameInfo *gi, const O2nConfig *cfg) {        \
        return state_of(gi, cfg, ROW(kind)).chosen;                                     \
    }
#define SET(name, kind)                                                                 \
    static void name##_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {    \
        o2n_row_choose(gi, cfg, ROW(kind), choice);                                     \
    }
#define NOTE(name, kind)                                                                \
    static void name##_note(const O2nGameInfo *gi, const O2nConfig *cfg, char *out,     \
                            size_t size) {                                              \
        copy(out, size, state_of(gi, cfg, ROW(kind)).note);                             \
    }
#define IDLE(name, kind)                                                                \
    static bool name##_inactive(const O2nGameInfo *gi, const O2nConfig *cfg) {          \
        return state_of(gi, cfg, ROW(kind)).idle;                                       \
    }
CHOICE(render, RENDER) SET(render, RENDER) NOTE(render, RENDER)
CHOICE(upscale, UPSCALING) SET(upscale, UPSCALING) NOTE(upscale, UPSCALING) IDLE(upscale, UPSCALING)
NOTE(dynamic, DYNAMIC) IDLE(dynamic, DYNAMIC)
CHOICE(floor, FLOOR) SET(floor, FLOOR) NOTE(floor, FLOOR) IDLE(floor, FLOOR)

static bool graphics_rows(const O2nGameInfo *gi) { return state_of(gi, NULL, ROW(RENDER)).shown; }
static bool dynamic_rows(const O2nGameInfo *gi) { return state_of(gi, NULL, ROW(DYNAMIC)).shown; }
static uint32_t upscale_choices(const O2nGameInfo *gi) { return state_of(gi, NULL, ROW(UPSCALING)).choices; }
static uint32_t floor_choices(const O2nGameInfo *gi) { return state_of(gi, NULL, ROW(FLOOR)).choices; }
static void size_text(const O2nGameInfo *gi, uint32_t i, char *out, size_t size) {
    copy(out, size, o2n_row_value(gi, ROW(RENDER), i));
}
static void upscale_value(const O2nGameInfo *gi, uint32_t i, char *out, size_t size) {
    copy(out, size, o2n_row_value(gi, ROW(UPSCALING), i));
}

static uint32_t texture_choices(void) { return state_of(NULL, NULL, ROW(TEXTURE)).choices; }
static uint32_t texture_choice(const O2nConfig *cfg) { return state_of(NULL, cfg, ROW(TEXTURE)).chosen; }
static void texture_set(O2nConfig *cfg, uint32_t c) { o2n_row_choose(NULL, cfg, ROW(TEXTURE), c); }
static void texture_value(uint32_t c, char *out, size_t size) {
    copy(out, size, o2n_row_value(NULL, ROW(TEXTURE), c));
}
static void texture_note(const O2nConfig *cfg, char *out, size_t size) {
    copy(out, size, state_of(NULL, cfg, ROW(TEXTURE)).note);
}

static const char *fps_note(const O2nGameInfo *gi, const O2nConfig *cfg) {
    static O2nText note;
    note = state_of(gi, cfg, ROW(FPS)).note;
    return note.s;
}
static uint32_t fps_choice_count(const O2nGameInfo *gi) { return state_of(gi, NULL, ROW(FPS)).choices; }
static uint32_t fps_choice_value(const O2nGameInfo *gi, uint32_t i) {
    O2nConfig c;
    o2n_config_defaults(&c);
    o2n_row_choose(gi, &c, ROW(FPS), i);
    return c.fps_limit;
}
static uint32_t fps_choice_index(const O2nGameInfo *gi, uint32_t fps) {
    O2nConfig c;
    o2n_config_defaults(&c);
    c.fps_limit = fps;
    return state_of(gi, &c, ROW(FPS)).chosen;
}
static uint32_t retry_choice_count(void) { return state_of(NULL, NULL, ROW(RETRY)).choices; }
static uint32_t retry_choice_value(uint32_t i) {
    O2nConfig c;
    o2n_config_defaults(&c);
    o2n_row_choose(NULL, &c, ROW(RETRY), i);
    return c.retry_stop;
}
static uint32_t retry_choice_index(uint32_t stop) {
    O2nConfig c;
    o2n_config_defaults(&c);
    c.retry_stop = stop;
    return state_of(NULL, &c, ROW(RETRY)).chosen;
}

static void option_row_title(const O2nGameInfo *gi, const O2nRow *row, char *out, size_t size) {
    copy(out, size, o2n_option_title(gi, row));
}
static uint32_t option_row_choices(const O2nRow *row) { return state_of(&G, NULL, row).choices; }
static int option_row_choice(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row) {
    return (int)state_of(gi, cfg, row).chosen;
}
static bool option_row_set(const O2nGameInfo *gi, O2nConfig *cfg, const O2nRow *row, int c) {
    return o2n_row_choose(gi, cfg, row, (uint32_t)c);
}
static void option_row_value(const O2nGameInfo *gi, const O2nRow *row, int c, char *out, size_t size) {
    copy(out, size, o2n_row_value(gi, row, (uint32_t)c));
}
static void option_row_note(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row,
                            char *out, size_t size) {
    copy(out, size, state_of(gi, cfg, row).note);
}

static void fresh_cfg(void) { o2n_config_defaults(&C); }

static O2nGameInfo GA, GB, GC, GD, GE;

static uint32_t sizes_into(const O2nGameInfo *gi, O2nSize *out) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    memcpy(out, offered.size, sizeof offered.size);
    return offered.count;
}

static void scene_word(O2nGameInfo *gi, O2nSceneValue value) {
    O2nSceneWord *s = &gi->scene_word[gi->scene_word_count++];
    memset(s, 0, sizeof *s);
    snprintf(s->place.module, sizeof s->place.module, "main");
    s->place.offset = 0x2000 + 4 * gi->scene_word_count;
    s->place.old_word = 0x52800000;
    s->place.new_word = 0x52800000;
    s->value = value;
}

static void build_graphics_games(void) {
    memset(&GA, 0, sizeof GA);                       // no scene sites
    memset(&GB, 0, sizeof GB);                       // sites, no step, nothing dynamic
    scene_word(&GB, O2N_SCENE_WIDTH);
    memset(&GC, 0, sizeof GC);                       // step, a dyn site
    scene_word(&GC, O2N_SCENE_WIDTH);
    scene_word(&GC, O2N_SCENE_DYN);
    GC.scene_step = (O2nSize){128, 72};
    memset(&GD, 0, sizeof GD);                       // step, nothing dynamic
    scene_word(&GD, O2N_SCENE_WIDTH);
    GD.scene_step = (O2nSize){128, 72};
    memset(&GE, 0, sizeof GE);                       // GC with an upscale group
    scene_word(&GE, O2N_SCENE_WIDTH);
    scene_word(&GE, O2N_SCENE_DYN);
    GE.scene_step = (O2nSize){128, 72};
    add_opt(&GE, "up:fsr1", true, "Upscaler: FSR1", "", true);
    add_opt(&GE, "up:sharp", false, "Upscaler: Sharp", "", true);
    add_opt(&GE, "up:plain", false, "Plain stretch", "", true);
    add_opt(&GE, "other", false, "Other", "", true);
    snprintf(GE.upscale_group, sizeof GE.upscale_group, "up");
}

static O2nGameInfo GF, GH, GK;

static void build_more_games(void) {
    GF = GE;
    GF.scene_upscale = true;
    GH = GE;
    GH.upscale_always = true;
    GK = GE;
    snprintf(GK.upscale_plain, sizeof GK.upscale_plain, "plain");
}

// ---------------------------------------------------------------- helpers

static int opt_index(const O2nConfig *c, const char *name) {
    for (uint32_t i = 0; i < c->option_count; ++i)
        if (strcmp(c->option_name[i], name) == 0) return (int)i;
    return -1;
}

// -1: no entry, else 0 / 1
static int opt_state(const O2nConfig *c, const char *name) {
    int i = opt_index(c, name);
    return i < 0 ? -1 : (c->option_on[i] ? 1 : 0);
}

static uint64_t fnv(uint64_t h, const char *s) {
    for (; *s; ++s) h = (h ^ (unsigned char)*s) * 1099511628211ull;
    return (h ^ 0xff) * 1099511628211ull;
}

// ---------------------------------------------------------------- option rows

typedef struct {
    uint32_t count;
    bool group;
    int none;
    bool swaps;
    uint32_t member[3];
    const char *title;
    uint32_t choices;
    const char *value[4];
    int cur;
    const char *note;
} RowWant;

static const RowWant kRows[] = {
    {1, false, -1, false, {0}, "Plain flag", 2, {"Off", "On"}, 0, "Plain note text"},
    {1, false, -1, false, {1}, "Pair: second flag", 2, {"Off", "On"}, 1, ""},
    {3, true, -1, false, {2, 3, 4}, "Shadow", 4, {"Default", "2048", "1024", "Off"}, 3, ""},
    {1, true, 6, false, {5}, "Anti-aliasing", 2, {"None", "FXAA"}, 0, ""},
    {2, true, -1, false, {9, 10}, "gx", 3, {"Default", "one", "two"}, 2, "Second variant"},
    {2, true, -1, true, {11, 12}, "Swap", 3, {"Default", "A", "B"}, 0, ""},
    {1, false, -1, false, {13}, "Third", 2, {"Off", "On"}, 0, ""},
    {1, true, 14, false, {15}, "Norm", 2, {"X", "Y"}, 0, ""},
    {1, true, -1, false, {16}, "Lonely", 2, {"Default", "Group"}, 0, ""},
};
#define NROWS (sizeof kRows / sizeof kRows[0])

static void test_option_rows(void) {
    build_options_game();
    fresh_cfg();
    O2nRow rows[32];
    uint32_t n = o2n_option_rows(&G, rows, 32);
    INT_IS(n, NROWS);  // the upscale group has no row
    for (uint32_t i = 0; i < n && i < NROWS; ++i) {
        const RowWant *w = &kRows[i];
        const O2nRow *r = &rows[i];
        if (r->count != w->count || r->group != w->group || (int)r->none_option - 1 != w->none ||
            r->swaps != w->swaps) {
            fprintf(stderr, "row %u: shape differs\n", i);
            ++failures;
            continue;
        }
        for (uint32_t k = 0; k < w->count; ++k) CHECK(r->member[k] == w->member[k]);
        char t[100];
        option_row_title(&G, r, t, sizeof t);
        STR_IS(t, w->title);
        INT_IS(option_row_choices(r), w->choices);
        INT_IS(option_row_choice(&G, &C, r), w->cur);
        for (uint32_t c = 0; c < w->choices; ++c) {
            option_row_value(&G, r, (int)c, t, sizeof t);
            STR_IS(t, w->value[c]);
        }
        option_row_note(&G, &C, r, t, sizeof t);
        STR_IS(t, w->note);
    }
    // cap: fewer rows than there are, in order
    O2nRow few[4];
    INT_IS(o2n_option_rows(&G, few, 4), 4);
    CHECK(few[2].count == 3 && few[3].none_option == 7);
    INT_IS(o2n_option_rows(&G, few, 0), 0);
    // a game without options has no rows
    O2nGameInfo *empty = &GA;
    memset(empty, 0, sizeof *empty);
    INT_IS(o2n_option_rows(empty, rows, 32), 0);
}

// expected entries after setting a row's choice, as name=state (-1 none) for the members
static void test_option_row_set(void) {
    build_options_game();
    O2nRow rows[32];
    uint32_t n = o2n_option_rows(&G, rows, 32);
    CHECK(n == NROWS);
    for (uint32_t i = 0; i < n; ++i) {
        const O2nRow *r = &rows[i];
        for (uint32_t c = 0; c < option_row_choices(r); ++c) {
            fresh_cfg();
            CHECK(option_row_set(&G, &C, r, (int)c));
            CHECK(option_row_choice(&G, &C, r) == (int)c);
            // exactly the choice's member is on
            for (uint32_t k = 0; k < r->count; ++k) {
                bool is_on = o2n_option_on(&G, &C, r->member[k]);
                CHECK(is_on == (r->group ? (c == k + 1) : (c == 1)));
            }
            if (r->none_option)
                CHECK(o2n_option_on(&G, &C, r->none_option - 1) == (c == 0));
            // only this row's options were written
            for (uint32_t e = 0; e < C.option_count; ++e) {
                bool mine = false;
                for (uint32_t k = 0; k < r->count; ++k)
                    mine |= strcmp(C.option_name[e], G.option[r->member[k]].name) == 0;
                if (r->none_option)
                    mine |= strcmp(C.option_name[e], G.option[r->none_option - 1].name) == 0;
                CHECK(mine);
            }
        }
    }
    // what the settings file gets: the group's members all named, the chosen one on
    fresh_cfg();
    option_row_set(&G, &C, &rows[2], 2);
    CHECK(opt_state(&C, "shadow:full") == 0 && opt_state(&C, "shadow:half") == 1 &&
          opt_state(&C, "shadow:off") == 0);
    CHECK(C.option_count == 3);
    fresh_cfg();
    option_row_set(&G, &C, &rows[3], 0);  // the none member on, the other off
    CHECK(opt_state(&C, "aa:none") == 1 && opt_state(&C, "aa:fxaa") == 0 && C.option_count == 2);
    fresh_cfg();
    option_row_set(&G, &C, &rows[7], 1);
    CHECK(opt_state(&C, "nn:x") == 0 && opt_state(&C, "nn:y") == 1);
    fresh_cfg();
    option_row_set(&G, &C, &rows[0], 1);
    CHECK(opt_state(&C, "flag1") == 1 && C.option_count == 1);
    // the note follows the choice
    char t[100];
    fresh_cfg();
    option_row_set(&G, &C, &rows[2], 2);
    option_row_note(&G, &C, &rows[2], t, sizeof t);
    STR_IS(t, "Half note");
    option_row_set(&G, &C, &rows[2], 3);
    option_row_note(&G, &C, &rows[2], t, sizeof t);
    STR_IS(t, "");
    fresh_cfg();
    option_row_set(&G, &C, &rows[4], 1);
    option_row_note(&G, &C, &rows[4], t, sizeof t);
    STR_IS(t, "First variant");
    // settings of one row do not touch another
    fresh_cfg();
    option_row_set(&G, &C, &rows[2], 1);
    option_row_set(&G, &C, &rows[0], 1);
    option_row_set(&G, &C, &rows[2], 0);
    CHECK(option_row_choice(&G, &C, &rows[0]) == 1);
    CHECK(option_row_choice(&G, &C, &rows[2]) == 0);
    // a choice for any member of a group decides: the first member on is the choice
    fresh_cfg();
    o2n_config_set_option(&C, "shadow:full", true);
    o2n_config_set_option(&C, "shadow:half", true);
    INT_IS(option_row_choice(&G, &C, &rows[2]), 1);
    fresh_cfg();
    o2n_config_set_option(&C, "shadow:off", false);  // the default member turned off
    INT_IS(option_row_choice(&G, &C, &rows[2]), 0);
    // the table is full (O2N_OPTION_MAX): no room for another choice
    fresh_cfg();
    for (int i = 0; i < O2N_OPTION_MAX; ++i) {
        char nm[16];
        snprintf(nm, sizeof nm, "junk%d", i);
        CHECK(o2n_config_set_option(&C, nm, true));
    }
    CHECK(!option_row_set(&G, &C, &rows[0], 1));
    CHECK(!option_row_set(&G, &C, &rows[2], 2));
    CHECK(C.option_count == O2N_OPTION_MAX);
    fresh_cfg();  // a table that already names the option has room for it
    CHECK(o2n_config_set_option(&C, "flag1", false));
    for (int i = 1; i < O2N_OPTION_MAX; ++i) {
        char nm[16];
        snprintf(nm, sizeof nm, "junk%d", i);
        CHECK(o2n_config_set_option(&C, nm, true));
    }
    CHECK(option_row_set(&G, &C, &rows[0], 1));
    CHECK(opt_state(&C, "flag1") == 1);
}

static void test_prune(void) {
    build_options_game();
    fresh_cfg();
    o2n_config_set_option(&C, "flag1", true);
    o2n_config_set_option(&C, "ghost", true);
    o2n_config_set_option(&C, "up:fsr1", true);
    o2n_config_set_option(&C, "up:other", true);
    o2n_config_set_option(&C, "shadow:half", true);
    o2n_config_set_option(&C, "ghost2", false);
    o2n_config_prune_options(&C, &G);
    CHECK(C.option_count == 2);
    CHECK(opt_state(&C, "flag1") == 1 && opt_state(&C, "shadow:half") == 1);
    CHECK(opt_state(&C, "ghost") == -1 && opt_state(&C, "ghost2") == -1);
    CHECK(opt_state(&C, "up:fsr1") == -1 && opt_state(&C, "up:other") == -1);
    // nothing declared: everything goes
    O2nGameInfo none;
    memset(&none, 0, sizeof none);
    o2n_config_prune_options(&C, &none);
    CHECK(C.option_count == 0);
}

// ---------------------------------------------------------------- graphics rows

static void test_render_rows(void) {
    build_graphics_games();
    fresh_cfg();
    char b[O2N_ROW_TEXT_MAX];
    // which games have the Graphics rows, and the dynamic ones
    CHECK(!graphics_rows(&GA) && graphics_rows(&GB) && graphics_rows(&GC));
    CHECK(!dynamic_rows(&GA) && !dynamic_rows(&GB));
    CHECK(dynamic_rows(&GC) && !dynamic_rows(&GD) && dynamic_rows(&GE));
    CHECK(o2n_scene(&GC, NULL).can_change && !o2n_scene(&GD, NULL).can_change);
    // render sizes: 1280x720 only without a step
    INT_IS(o2n_sizes_offered(&GB).count, 1);
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    INT_IS(sizes_into(&GC, sz), 6);
    static const char *const kSizes[] = {"1280x720", "1152x648", "1024x576", "768x432", "640x360", "512x288"};
    for (uint32_t i = 0; i < 6; ++i) {
        size_text(&GC, i, b, sizeof b);
        STR_IS(b, kSizes[i]);
        CHECK(sz[i].w == strtoul(kSizes[i], NULL, 10));
    }
    size_text(&GB, 0, b, sizeof b);
    STR_IS(b, "1280x720");
    // the render choice snaps to the size the setting is
    for (uint32_t i = 0; i < 6; ++i) {
        fresh_cfg();
        render_set(&GC, &C, i);
        CHECK(C.chosen & O2N_CHOSE_RENDER);
        CHECK(C.render.w == sz[i].w && C.render.h == sz[i].h);
        INT_IS(render_choice(&GC, &C), i);
    }
    fresh_cfg();
    C.render.w = 1000;
    C.render.h = 560;  // not a size: the largest not above it
    INT_IS(render_choice(&GC, &C), 3);
    C.render.w = 300;
    C.render.h = 200;  // below all: the smallest
    INT_IS(render_choice(&GC, &C), 5);
    fresh_cfg();
    INT_IS(render_choice(&GC, &C), 0);
    render_set(&GC, &C, 99);  // past the list: the last size
    INT_IS(render_choice(&GC, &C), 5);
    // notes, one per step the player can be on
    fresh_cfg();
    render_note(&GC, &C, b, sizeof b);
    STR_IS(b, "How many pixels the 3D world is drawn with. Lower is faster and blurrier; text stays sharp. "
              "Speed: the biggest effect of all settings");
    render_set(&GC, &C, 3);
    render_note(&GC, &C, b, sizeof b);
    STR_IS(b, "How many pixels the game is drawn with, text too: with Upscaling at None everything gets "
              "blurrier. Speed: the biggest effect of all settings");
    // the floor: sizes below the largest, choice c is size c + 1
    fresh_cfg();
    INT_IS(floor_choices(&GC), 5);
    INT_IS(floor_choices(&GA), 0);
    INT_IS(floor_choices(&GB), 0);
    for (uint32_t c = 0; c < 5; ++c) {
        fresh_cfg();
        floor_set(&GC, &C, c);
        CHECK(C.chosen & O2N_CHOSE_FLOOR);
        CHECK(C.floor.w == sz[c + 1].w && C.floor.h == sz[c + 1].h);
        INT_IS(floor_choice(&GC, &C), c);
    }
    fresh_cfg();
    INT_IS(floor_choice(&GC, &C), 3);  // the default floor is 640x360
    floor_set(&GC, &C, 50);
    INT_IS(floor_choice(&GC, &C), 4);
    // upscaling: None, then the group's members named by label tail or name tail
    INT_IS(upscale_choices(&GE), 4);
    static const char *const kUp[] = {"None", "FSR1", "Sharp", "plain"};
    static const char *const kUpName[] = {"", "fsr1", "sharp", "plain"};
    for (uint32_t c = 0; c < 4; ++c) {
        upscale_value(&GE, c, b, sizeof b);
        STR_IS(b, kUp[c]);
        fresh_cfg();
        upscale_set(&GE, &C, c);
        CHECK((C.chosen & O2N_CHOSE_UPSCALING) && strcmp(C.upscaling, kUpName[c]) == 0);
        INT_IS(upscale_choice(&GE, &C), c);
    }
    fresh_cfg();
    snprintf(C.upscaling, sizeof C.upscaling, "bogus");  // a value the game does not declare
    INT_IS(upscale_choice(&GE, &C), 0);
    upscale_set(&GE, &C, 77);
    INT_IS(upscale_choice(&GE, &C), 0);
    // a game without an upscale group of its own: the runtime's upscalers
    INT_IS(upscale_choices(&GA), O2N_UP_COUNT);
    for (uint32_t c = 0; c < O2N_UP_COUNT; ++c) {
        upscale_value(&GA, c, b, sizeof b);
        STR_IS(b, c == 0 ? "None" : o2n_up_label(c));
        fresh_cfg();
        upscale_set(&GA, &C, c);
        CHECK(strcmp(C.upscaling, c == 0 ? "" : o2n_up_name(c)) == 0);
        INT_IS(upscale_choice(&GA, &C), c);
    }
}

static void test_render_inactive(void) {
    build_graphics_games();
    // an upscaler is inactive while nothing is drawn below the picture
    fresh_cfg();
    C.fps_limit = 0;
    C.dynamic = false;
    upscale_set(&GE, &C, 1);
    CHECK(upscale_inactive(&GE, &C));          // 1280x720, no dynamic resolution
    render_set(&GE, &C, 2);
    CHECK(!upscale_inactive(&GE, &C));         // a lower render size
    render_set(&GE, &C, 0);
    C.dynamic = true;
    C.fps_limit = 30;
    CHECK(!upscale_inactive(&GE, &C));         // dynamic resolution may draw below it
    fresh_cfg();
    CHECK(!upscale_inactive(&GE, &C));         // no upscaler: nothing to be inactive
    // dynamic resolution: inactive without a limit or without a floor below the render size
    fresh_cfg();
    C.dynamic = true;
    C.fps_limit = 30;
    CHECK(!dynamic_inactive(&GC, &C));
    C.fps_limit = 0;
    CHECK(dynamic_inactive(&GC, &C));
    C.fps_limit = 30;
    render_set(&GC, &C, 4);
    floor_set(&GC, &C, 3);                     // floor 640x360 is not below 640x360
    CHECK(dynamic_inactive(&GC, &C));
    floor_set(&GC, &C, 4);
    CHECK(!dynamic_inactive(&GC, &C));
    // lowest resolution: inactive when the floor is not below the render size, or dynamic is off
    fresh_cfg();
    CHECK(!floor_inactive(&GC, &C));
    render_set(&GC, &C, 4);
    floor_set(&GC, &C, 3);
    CHECK(floor_inactive(&GC, &C));
    fresh_cfg();
    C.dynamic = false;
    CHECK(floor_inactive(&GC, &C));
    // the note texts of those states
    char b[O2N_ROW_TEXT_MAX];
    fresh_cfg();
    dynamic_note(&GC, &C, b, sizeof b);
    STR_IS(b, "In busy places the 3D world is drawn smaller, down to 640x360, to stay near 30 fps");
    floor_note(&GC, &C, b, sizeof b);
    STR_IS(b, "How far Dynamic resolution may go down. Lower holds the speed better and looks blurrier "
              "in busy places");
    C.dynamic = false;
    floor_note(&GC, &C, b, sizeof b);
    STR_IS(b, "No effect: Dynamic resolution is off");
    C.dynamic = true;
    C.fps_limit = 0;
    dynamic_note(&GC, &C, b, sizeof b);
    STR_IS(b, "No effect: it needs an FPS limit");
}

// Every note and flag over a grid of settings, for each kind of game. The
// header says "one short sentence"; the sentences are what the first
// implementation said. A mismatch prints nothing readable on purpose: run with
// SM_GRID=1 to list the grid (compare two builds with diff).
static uint64_t grid_hash;
static int grid_print;

static void grid_line(const char *tag, const char *s) {
    grid_hash = fnv(grid_hash, s);
    if (grid_print) printf("%s|%s\n", tag, s);
}

static void grid_num(const char *tag, long long v) {
    char s[32];
    snprintf(s, sizeof s, "%lld", v);
    grid_line(tag, s);
}

static void grid_game(const char *name, const O2nGameInfo *gi) {
    static const uint32_t kFps[] = {0, 20, 30, 45, 60};
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    uint32_t ns = sizes_into(gi, sz);
    uint32_t nu = upscale_choices(gi);
    uint32_t nf = floor_choices(gi);
    char b[O2N_ROW_TEXT_MAX];
    grid_line("game", name);
    grid_num("rows", graphics_rows(gi));
    grid_num("dynrows", dynamic_rows(gi));
    for (uint32_t r = 0; r < ns; ++r)
        for (uint32_t f = 0; f < 5; ++f)
            for (int dyn = 0; dyn < 2; ++dyn)
                for (uint32_t u = 0; u < nu; ++u)
                    for (uint32_t fl = 0; fl < (nf ? nf : 1); ++fl) {
                        O2nConfig c;
                        o2n_config_defaults(&c);
                        render_set(gi, &c, r);
                        c.fps_limit = kFps[f];
                        c.dynamic = dyn;
                        upscale_set(gi, &c, u);
                        if (nf) floor_set(gi, &c, fl);
                        if (grid_print) printf("-- r=%u fps=%u dyn=%d u=%u fl=%u\n", r, kFps[f], dyn, u, fl);
                        grid_num("rc", render_choice(gi, &c));
                        render_note(gi, &c, b, sizeof b);
                        grid_line("rn", b);
                        grid_num("uc", upscale_choice(gi, &c));
                        upscale_note(gi, &c, b, sizeof b);
                        grid_line("un", b);
                        grid_num("ui", upscale_inactive(gi, &c));
                        dynamic_note(gi, &c, b, sizeof b);
                        grid_line("dn", b);
                        grid_num("di", dynamic_inactive(gi, &c));
                        grid_num("fc", floor_choice(gi, &c));
                        floor_note(gi, &c, b, sizeof b);
                        grid_line("fn", b);
                        grid_num("fi", floor_inactive(gi, &c));
                        grid_line("fps", fps_note(gi, &c));
                    }
}

#ifndef GRID_DIGEST
#define GRID_DIGEST 17907855500859022411ull  // of the grid with the texts of PKP1.4
#endif

// Texts that the grid does not ask for.
static void test_row_texts(void) {
    const O2nRow retry = {.kind = O2N_ROW_RETRY}, fps = {.kind = O2N_ROW_FPS};
    const O2nRow dynamic = {.kind = O2N_ROW_DYNAMIC};
    fresh_cfg();
    CHECK(!strcmp(o2n_row_value(NULL, &retry, 0).s, "Off"));
    CHECK(!strcmp(o2n_row_value(NULL, &retry, 1).s, "After 20"));
    CHECK(!strcmp(o2n_row_value(NULL, &fps, 0).s, "Off"));
    CHECK(!strcmp(o2n_row_value(NULL, &fps, 11).s, "30 fps"));
    CHECK(!strcmp(o2n_row_value(&GC, &dynamic, 1).s, "On"));
    CHECK(o2n_row_state(&GC, &C, &dynamic).choices == 2);
}

static void test_grid(void) {
    build_options_game();
    build_graphics_games();
    build_more_games();
    grid_print = getenv("SM_GRID") != NULL;
    grid_hash = 14695981039346656037ull;
    grid_game("options", &G);
    grid_game("GA", &GA);
    grid_game("GB", &GB);
    grid_game("GC", &GC);
    grid_game("GD", &GD);
    grid_game("GE", &GE);
    grid_game("GF scene_upscale", &GF);
    grid_game("GH upscale_always", &GH);
    grid_game("GK plain member", &GK);
    if (grid_print) printf("DIGEST %llu\n", (unsigned long long)grid_hash);
    if (grid_hash != GRID_DIGEST) {
        fprintf(stderr, "grid digest is %llu, wanted %llu (SM_GRID=1 lists the grid)\n",
                (unsigned long long)grid_hash, (unsigned long long)GRID_DIGEST);
        ++failures;
    }
}

// ---------------------------------------------------------------- texture, fps, retry

static void test_texture(void) {
    char b[O2N_ROW_TEXT_MAX];
    INT_IS(texture_choices(), O2N_TEXTURE_CHOICES);
    texture_value(0, b, sizeof b);
    STR_IS(b, "Full");
    for (uint32_t i = 0; i + 1 < O2N_TEXTURE_CHOICES; ++i) {
        char want[16];
        snprintf(want, sizeof want, "%u", o2n_texture_size(i + 1));
        texture_value(i + 1, b, sizeof b);
        STR_IS(b, want);
        fresh_cfg();
        texture_set(&C, i + 1);
        CHECK(C.texture_size == o2n_texture_size(i + 1) && (C.chosen & O2N_CHOSE_TEXTURE_SIZE));
        INT_IS(texture_choice(&C), i + 1);
        texture_note(&C, b, sizeof b);
        STR_IS(b, "Larger textures are cut to this size after loading. Lower frees memory and looks blurrier");
    }
    fresh_cfg();
    texture_set(&C, 0);
    CHECK(C.texture_size == 0 && (C.chosen & O2N_CHOSE_TEXTURE_SIZE));
    INT_IS(texture_choice(&C), 0);
    texture_note(&C, b, sizeof b);
    STR_IS(b, "Textures keep the size they were loaded with. Uses the most memory");
    // a size between the steps takes the largest step not above it; below all, the smallest
    static const struct { uint32_t size, choice; } kSizes[] = {
        {0, 0}, {100, 5}, {128, 5}, {129, 5}, {256, 4}, {300, 4}, {512, 3}, {1000, 3},
        {1024, 2}, {1500, 2}, {2048, 1}, {4096, 1},
    };
    for (size_t i = 0; i < sizeof kSizes / sizeof kSizes[0]; ++i) {
        fresh_cfg();
        C.texture_size = kSizes[i].size;
        INT_IS(texture_choice(&C), kSizes[i].choice);
    }
    // black box: a choice past the list is Full
    texture_value(40, b, sizeof b);
    STR_IS(b, "Full");
    fresh_cfg();
    texture_set(&C, 40);
    INT_IS(C.texture_size, 0);
}

static void test_fps_choices(void) {
    // no game.ini, or neither gate nor steps: off, then 20 to 60
    INT_IS(fps_choice_count(NULL), 42);
    INT_IS(fps_choice_value(NULL, 0), 0);
    for (uint32_t i = 1; i < 42; ++i) INT_IS(fps_choice_value(NULL, i), 19 + i);
    INT_IS(fps_choice_index(NULL, 0), 0);
    for (uint32_t f = O2N_FPS_LIMIT_MIN; f <= O2N_FPS_LIMIT_MAX; ++f) INT_IS(fps_choice_index(NULL, f), f - 19);
    INT_IS(fps_choice_index(NULL, 19), 0);   // outside the range: off
    INT_IS(fps_choice_index(NULL, 61), 0);
    INT_IS(fps_choice_value(NULL, 99), 0);   // past the end: off
    O2nGameInfo *plain = &GB;
    memset(plain, 0, sizeof *plain);
    INT_IS(fps_choice_count(plain), 42);
    // a present gate (or frame steps without one): 60 / k frames a second
    static const struct { uint8_t kmax; uint32_t n; uint32_t val[4]; } kGate[] = {
        {0, 4, {0, 20, 30, 60}}, {1, 2, {0, 60}}, {2, 3, {0, 30, 60}},
        {3, 4, {0, 20, 30, 60}}, {4, 4, {0, 20, 30, 60}}, {9, 4, {0, 20, 30, 60}},
    };
    for (size_t t = 0; t < sizeof kGate / sizeof kGate[0]; ++t) {
        for (int kind = 0; kind < 3; ++kind) {  // gate, steps, both (the gate decides)
            O2nGameInfo gi;
            memset(&gi, 0, sizeof gi);
            if (kind != 1) { gi.present_gate.on = true; gi.present_gate.kmax = kGate[t].kmax; }
            if (kind != 0) { gi.frame_steps.on = true; gi.frame_steps.kmax = kind == 2 ? 2 : kGate[t].kmax; }
            INT_IS(fps_choice_count(&gi), kGate[t].n);
            for (uint32_t i = 0; i < kGate[t].n; ++i) INT_IS(fps_choice_value(&gi, i), kGate[t].val[i]);
            // a limit between the rates is the rate it gives: the next rate down
            for (uint32_t f = 20; f <= 60; ++f) {
                uint32_t idx = fps_choice_index(&gi, f);
                uint32_t k = o2n_pgate_k_min(f, kGate[t].kmax);
                uint32_t rate = 60 / k;
                CHECK(idx < kGate[t].n);
                CHECK(idx < kGate[t].n && kGate[t].val[idx] == (rate >= 20 ? rate : 0));
            }
            INT_IS(fps_choice_index(&gi, 0), 0);
            INT_IS(fps_choice_index(&gi, 61), 0);
            INT_IS(fps_choice_index(&gi, 10), 0);
        }
    }
    // the examples of the header: k up to 2 gives off, 30, 60 and a limit of 40 is 30
    O2nGameInfo two;
    memset(&two, 0, sizeof two);
    two.present_gate.on = true;
    two.present_gate.kmax = 2;
    INT_IS(fps_choice_count(&two), 3);
    INT_IS(fps_choice_value(&two, fps_choice_index(&two, 40)), 30);
    // the note under the FPS row
    fresh_cfg();
    C.fps_limit = 30;
    STR_IS(fps_note(&GC, &C), "The most frames a second the game shows, and what Dynamic resolution aims for. It never "
           "makes the game faster");
    C.fps_limit = 0;
    STR_IS(fps_note(&GC, &C), "The speed goes up and down, the battery drains faster, and Dynamic resolution has no effect");
    STR_IS(fps_note(NULL, &C), "The speed goes up and down, and the battery drains faster");
    STR_IS(fps_note(&two, &C), "The speed goes up and down, and the battery drains faster");
    STR_IS(fps_note(&GA, &C), "The speed goes up and down, and the battery drains faster");
}

static void test_retry(void) {
    INT_IS(retry_choice_count(), 6);
    static const uint32_t kVal[] = {0, 20, 50, 100, 300, 1000};
    for (uint32_t i = 0; i < 6; ++i) INT_IS(retry_choice_value(i), kVal[i]);
    INT_IS(retry_choice_value(6), 0);  // black box: past the end is 0
    // a value between steps is the next step up; past the last, the last
    static const struct { uint32_t in, idx; } kIdx[] = {
        {0, 0}, {1, 1}, {19, 1}, {20, 1}, {21, 2}, {49, 2}, {50, 2}, {51, 3}, {100, 3},
        {101, 4}, {300, 4}, {301, 5}, {1000, 5}, {1001, 5}, {100000, 5},
    };
    for (size_t i = 0; i < sizeof kIdx / sizeof kIdx[0]; ++i)
        INT_IS(retry_choice_index(kIdx[i].in), kIdx[i].idx);
}

int main(void) {
    test_option_rows();
    test_option_row_set();
    test_row_texts();
    test_prune();
    test_render_rows();
    test_render_inactive();
    test_grid();
    test_texture();
    test_fps_choices();
    test_retry();
    if (failures) {
        fprintf(stderr, "SETTINGS_MODEL_FAIL %d\n", failures);
        return 1;
    }
    puts("SETTINGS_MODEL_PASS");
    return 0;
}
