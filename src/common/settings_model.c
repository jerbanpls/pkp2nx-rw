// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// The game tab's model for the settings app: rows, choices and notes for a
// game's options and Graphics settings. See include/o2n/settings_model.h.
#include "o2n/settings_model.h"

#include <string.h>

#include "o2n/upscale.h"
#include "o2n/util.h"

// ------------------------------------------------------------------ text

// The first ": " of `label` when it splits the label into a title and a
// value (something on both sides), else NULL.
static const char *label_split(const char *label) {
    const char *p = strstr(label, ": ");
    return p && p != label && p[2] ? p : NULL;
}

// The part of `name` after its group's ':' (the whole name if it has none).
static const char *name_value(const char *name) {
    const char *colon = strchr(name, ':');
    return colon ? colon + 1 : name;
}

static void put(O2nText *out, const char *text) {
    o2n_strlcpy(out->s, text, sizeof out->s);
}

// The first n characters of text.
static void put_part(O2nText *out, const char *text, size_t n) {
    o2n_strlcpy(out->s, text, n < sizeof out->s ? n + 1 : sizeof out->s);
}

static void put_number(O2nText *out, const char *format, uint32_t a, uint32_t b) {
    o2n_snprintf(out->s, sizeof out->s, format, (unsigned)a, (unsigned)b);
}

// The text that names an option as one choice of its row.
static const char *choice_text(const O2nOption *o) {
    const char *sep = label_split(o->label);
    return sep ? sep + 2 : name_value(o->name);
}

// ------------------------------------------------------------------ option rows

static bool in_upscale_group(const O2nGameInfo *gi, const char *name) {
    return o2n_option_value(name, gi->upscale_group) != NULL;
}

// Whether option k has a patch or a shader swap of its own.
static bool has_own_changes(const O2nGameInfo *gi, uint32_t k) {
    for (uint32_t i = 0; i < gi->patch_count; ++i)
        if (gi->patch[i].option == k + 1) return true;
    for (uint32_t i = 0; i < gi->shader_swap_count; ++i)
        if (gi->shader_swap[i].option == k + 1) return true;
    return false;
}

static bool has_swap(const O2nGameInfo *gi, uint32_t k) {
    for (uint32_t i = 0; i < gi->shader_swap_count; ++i)
        if (gi->shader_swap[i].option == k + 1) return true;
    return false;
}

// Option k takes its place in the row. The first member of a group that changes
// nothing itself is no choice of its own, but what "none of them" stands for,
// unless the group has no other member.
static void row_take(const O2nGameInfo *gi, O2nRow *row, uint32_t k, bool alone) {
    if (row->group && !alone && !row->none_option && !has_own_changes(gi, k)) {
        row->none_option = k + 1;
        return;
    }
    row->member[row->count++] = k;
    row->swaps |= has_swap(gi, k);
}

// A group's row stands where its first member does in the profile.
uint32_t o2n_option_rows(const O2nGameInfo *gi, O2nRow *rows, uint32_t cap) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < gi->option_count && n < cap; ++k) {
        if (in_upscale_group(gi, gi->option[k].name)) continue;
        uint32_t first = 0, size = 0;
        while (!o2n_option_same_choice(gi, first, k)) ++first;
        if (first < k) continue;
        for (uint32_t j = k; j < gi->option_count; ++j) size += o2n_option_same_choice(gi, j, k);
        O2nRow *row = &rows[n++];
        *row = (O2nRow){.kind = O2N_ROW_OPTION, .group = strchr(gi->option[k].name, ':') != NULL};
        for (uint32_t j = k; j < gi->option_count; ++j)
            if (o2n_option_same_choice(gi, j, k)) row_take(gi, row, j, size == 1);
    }
    return n;
}

static uint32_t option_choices(const O2nRow *row) {
    return row->group ? 1 + row->count : 2;
}

static uint32_t option_chosen(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row) {
    if (!row->group) return o2n_option_on(gi, cfg, row->member[0]) ? 1 : 0;
    for (uint32_t i = 0; i < row->count; ++i)
        if (o2n_option_on(gi, cfg, row->member[i])) return i + 1;
    return 0;
}

static bool option_choose(const O2nGameInfo *gi, O2nConfig *cfg, const O2nRow *row, uint32_t choice) {
    if (!row->group) return o2n_config_set_option(cfg, gi->option[row->member[0]].name, choice != 0);
    bool ok = true;
    for (uint32_t i = 0; i < row->count; ++i)
        ok &= o2n_config_set_option(cfg, gi->option[row->member[i]].name, choice == i + 1);
    if (row->none_option)
        ok &= o2n_config_set_option(cfg, gi->option[row->none_option - 1].name, choice == 0);
    return ok;
}

// A group is called what stands before the ": " of its first member's label, or
// before the ':' of its name.
O2nText o2n_option_title(const O2nGameInfo *gi, const O2nRow *row) {
    O2nText title;
    const O2nOption *head = &gi->option[row->member[0]];
    const char *value = label_split(head->label);
    if (row->group && value) put_part(&title, head->label, (size_t)(value - head->label));
    else if (row->group) put_part(&title, head->name, strcspn(head->name, ":"));
    else put(&title, head->label[0] ? head->label : head->name);
    return title;
}

// The option that is on with a choice of a group, or NULL: a member, else the
// one that stands for none of them.
static const O2nOption *group_choice(const O2nGameInfo *gi, const O2nRow *row, uint32_t choice) {
    const uint32_t i = choice - 1u;
    if (i < row->count) return &gi->option[row->member[i]];
    return row->none_option ? &gi->option[row->none_option - 1] : NULL;
}

static void option_value(const O2nGameInfo *gi, const O2nRow *row, uint32_t choice, O2nText *out) {
    const O2nOption *o = row->group ? group_choice(gi, row, choice) : NULL;
    if (o) put(out, choice_text(o));
    else if (row->group) put(out, "Default");
    else put(out, choice ? "On" : "Off");
}

// The label of a group's member, unless it only says what title and value do.
static const char *label_note(const O2nOption *o) {
    return label_split(o->label) || !strcmp(o->label, choice_text(o)) ? "" : o->label;
}

static void option_note(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row, O2nText *out) {
    const O2nOption *o = &gi->option[row->member[0]];
    if (row->group) o = group_choice(gi, row, option_chosen(gi, cfg, row));
    const char *note = o ? o->note : "";
    if (o && !note[0] && row->group) note = label_note(o);
    put(out, note);
}

void o2n_config_prune_options(O2nConfig *cfg, const O2nGameInfo *gi) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < cfg->option_count; ++i) {
        bool declared = false;
        for (uint32_t k = 0; k < gi->option_count && !declared; ++k)
            declared = strcmp(gi->option[k].name, cfg->option_name[i]) == 0;
        if (!declared || in_upscale_group(gi, cfg->option_name[i])) continue;
        if (kept != i) {
            o2n_strlcpy(cfg->option_name[kept], cfg->option_name[i], sizeof cfg->option_name[kept]);
            cfg->option_on[kept] = cfg->option_on[i];
        }
        ++kept;
    }
    cfg->option_count = kept;
}

// ------------------------------------------------------------------ graphics

static bool graphics_rows(const O2nGameInfo *gi) {
    return gi->scene_word_count > 0;
}

// The size of the list at an index, the smallest past its end.
static void size_text(const O2nGameInfo *gi, uint32_t index, O2nText *out) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    const O2nSize size = offered.size[index < offered.count ? index : offered.count - 1];
    put_number(out, "%ux%u", size.w, size.h);
}

static uint32_t render_chosen(const O2nGameInfo *gi, const O2nConfig *cfg) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    return o2n_size_within(&offered, cfg->render);
}

static void render_choose(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    cfg->render = offered.size[choice < offered.count ? choice : offered.count - 1];
    cfg->chosen |= O2N_CHOSE_RENDER;
}

static bool full_size(O2nSize s) {
    return s.w == O2N_OUTPUT_WIDTH && s.h == O2N_OUTPUT_HEIGHT;
}

static void render_note(const O2nGameInfo *gi, const O2nConfig *cfg, O2nText *out) {
    // Without an upscaler the menus are drawn at this size too.
    const O2nScene ch = o2n_scene(gi, cfg);
    put(out, ch.on && full_size(ch.picture)
                 ? "How many pixels the 3D world is drawn with. Lower is faster and blurrier; text stays sharp. "
                   "Speed: the biggest effect of all settings"
                 : "How many pixels the game is drawn with, text too: with Upscaling at None everything gets "
                   "blurrier. Speed: the biggest effect of all settings");
}

// The members of the upscale group, in game.ini order.
static uint32_t upscale_members(const O2nGameInfo *gi, uint32_t *idx, uint32_t cap) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < gi->option_count && n < cap; ++k)
        if (in_upscale_group(gi, gi->option[k].name)) idx[n++] = k;
    return n;
}

static bool own_upscalers(const O2nGameInfo *gi) {
    return gi->upscale_group[0] != 0;
}

static uint32_t upscale_choices(const O2nGameInfo *gi) {
    if (!own_upscalers(gi)) return O2N_UP_COUNT;
    uint32_t idx[O2N_OPTION_MAX];
    return upscale_members(gi, idx, O2N_OPTION_MAX) + 1;
}

static uint32_t upscale_chosen(const O2nGameInfo *gi, const O2nConfig *cfg) {
    if (!own_upscalers(gi)) return o2n_up_from_name(cfg->upscaling);
    int m = o2n_smoothing(gi, cfg).member;
    if (m < 0) return 0;
    uint32_t idx[O2N_OPTION_MAX];
    uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
    for (uint32_t i = 0; i < n; ++i)
        if (idx[i] == (uint32_t)m) return i + 1;
    return 0;
}

static void upscale_choose(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    const char *name = "";
    if (!own_upscalers(gi)) {
        if (choice < O2N_UP_COUNT) name = o2n_up_name(choice);
    } else {
        uint32_t idx[O2N_OPTION_MAX];
        uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
        if (choice >= 1 && choice <= n) name = name_value(gi->option[idx[choice - 1]].name);
    }
    o2n_strlcpy(cfg->upscaling, name, sizeof cfg->upscaling);
    cfg->chosen |= O2N_CHOSE_UPSCALING;
}

static void upscale_value(const O2nGameInfo *gi, uint32_t choice, O2nText *out) {
    if (!own_upscalers(gi)) {
        put(out, choice > 0 && choice < O2N_UP_COUNT ? o2n_up_label(choice) : "None");
        return;
    }
    uint32_t idx[O2N_OPTION_MAX];
    uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
    put(out, choice >= 1 && choice <= n ? choice_text(&gi->option[idx[choice - 1]]) : "None");
}

// Whether an upscaler is chosen: the game's own member, or one of the runtime's.
static bool upscaler_chosen(const O2nGameInfo *gi, const O2nConfig *cfg) {
    const O2nSmoothing s = o2n_smoothing(gi, cfg);
    return s.member >= 0 || s.picture != O2N_UP_NONE;
}

static void upscale_note(const O2nGameInfo *gi, const O2nConfig *cfg, O2nText *out) {
    const O2nScene ch = o2n_scene(gi, cfg);
    bool full = ch.on && full_size(ch.scene);
    bool own = own_upscalers(gi);
    int member = own ? o2n_smoothing(gi, cfg).member : -1;
    const char *s;
    if (member >= 0) {
        const char *own_note = gi->option[member].note;
        if (full && !ch.dynamic && !gi->upscale_always) s = "No effect at 1280x720";
        else s = own_note[0] ? own_note : "Enlarges the 3D world to 1280x720. Text stays sharp";
    } else if (own) {
        if (!full) s = "Everything is stretched to 1280x720, text too: the blurriest picture";
        else if (ch.dynamic) s = "When Dynamic resolution lowers the picture, it is only stretched, which looks blurry";
        else s = gi->upscale_always ? "The picture is only stretched" : "No effect at 1280x720";
    } else {
        uint32_t mode = o2n_smoothing(gi, cfg).picture;
        if (full) s = mode == O2N_UP_NONE && gi->upscale_always && !ch.dynamic ? "The picture is only stretched" : "No effect at 1280x720";
        else if (mode == O2N_UP_SHARP) s = "Clearer than a plain stretch, less work than FSR 1";
        else if (mode == O2N_UP_FSR1) s = "The clearest picture and the most work";
        else s = "Everything is stretched to 1280x720, text too: the blurriest picture";
    }
    put(out, s);
}

static bool upscale_idle(const O2nGameInfo *gi, const O2nConfig *cfg) {
    const O2nScene ch = o2n_scene(gi, cfg);
    if (!ch.on || !upscaler_chosen(gi, cfg) || !full_size(ch.scene)) return false;
    // A game's own upscaler still has something to upscale under dynamic
    // resolution, and with upscale_always at every size.
    return !(own_upscalers(gi) && (ch.dynamic || gi->upscale_always));
}

// Dynamic resolution and the lowest resolution.

static bool dynamic_rows(const O2nGameInfo *gi) {
    return graphics_rows(gi) && o2n_sizes_offered(gi).count > 1 && o2n_scene(gi, NULL).can_change;
}

static bool at_lowest(const O2nGameInfo *gi, const O2nConfig *cfg) {
    return render_chosen(gi, cfg) + 1 >= o2n_sizes_offered(gi).count;
}

// What it does, or what keeps it from doing it.
static void dynamic_note(const O2nGameInfo *gi, const O2nConfig *cfg, O2nText *out) {
    const O2nScene ch = o2n_scene(gi, cfg);
    const char *s = "Draws the 3D world smaller in busy places and at full size again after, to stay near the "
                    "FPS limit. Speed: helps where the game slows down";
    if (cfg->dynamic && cfg->fps_limit == 0) s = "No effect: it needs an FPS limit";
    else if (cfg->dynamic && at_lowest(gi, cfg)) s = "No effect: 3D resolution is already the lowest";
    else if (cfg->dynamic) s = NULL;

    if (s) {
        put(out, s);
    } else if (ch.dynamic) {
        o2n_snprintf(out->s, sizeof out->s, "In busy places the 3D world is drawn smaller, down to %ux%u, to stay near %u fps", (unsigned)ch.floor.w,
                     (unsigned)ch.floor.h, (unsigned)cfg->fps_limit);
    } else {
        O2nText size;
        size_text(gi, render_chosen(gi, cfg), &size);
        o2n_snprintf(out->s, sizeof out->s, "No effect: Lowest resolution must be below %s", size.s);
    }
}

static bool dynamic_idle(const O2nGameInfo *gi, const O2nConfig *cfg) {
    return cfg->dynamic && !o2n_scene(gi, cfg).dynamic;
}

static uint32_t floor_choices(const O2nGameInfo *gi) {
    return o2n_sizes_offered(gi).count - 1;
}

static uint32_t floor_chosen(const O2nGameInfo *gi, const O2nConfig *cfg) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    const uint32_t at = o2n_size_within(&offered, cfg->floor);
    return at ? at - 1 : 0;
}

static void floor_choose(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    const O2nSizeList offered = o2n_sizes_offered(gi);
    cfg->floor = offered.size[choice < offered.count - 1 ? choice + 1 : offered.count - 1];
    cfg->chosen |= O2N_CHOSE_FLOOR;
}

static void floor_note(const O2nGameInfo *gi, const O2nConfig *cfg, O2nText *out) {
    const O2nScene ch = o2n_scene(gi, cfg);
    const char *s = "How far Dynamic resolution may go down. Lower holds the speed better and looks blurrier "
                    "in busy places";
    if (!cfg->dynamic) s = "No effect: Dynamic resolution is off";
    else if (cfg->fps_limit == 0) s = "No effect: Dynamic resolution needs an FPS limit";
    else if (at_lowest(gi, cfg)) s = "No effect: 3D resolution is already the lowest";
    else if (!ch.dynamic) s = "No effect: it must be below 3D resolution";
    put(out, s);
}

// ------------------------------------------------------------------ texture size

// The largest step that is not above the size set (the smallest when all are).
static uint32_t texture_chosen(const O2nConfig *cfg) {
    if (cfg->texture_size == 0) return 0;
    for (uint32_t c = 1; c < O2N_TEXTURE_CHOICES; ++c)
        if (o2n_texture_size(c) <= cfg->texture_size) return c;
    return O2N_TEXTURE_CHOICES - 1;
}

static void texture_value(uint32_t choice, O2nText *out) {
    if (o2n_texture_size(choice)) put_number(out, "%u", o2n_texture_size(choice), 0);
    else put(out, "Full");
}

// ------------------------------------------------------------------ fps limit

static const char *fps_note(const O2nGameInfo *gi, const O2nConfig *cfg) {
    const bool dynamic = gi && dynamic_rows(gi);
    if (cfg->fps_limit)
        return dynamic ? "The most frames a second the game shows, and what Dynamic resolution aims for. It never "
                         "makes the game faster"
                       : "The most frames a second the game shows. It never makes the game faster";
    return dynamic ? "The speed goes up and down, the battery drains faster, and Dynamic resolution has no effect"
                   : "The speed goes up and down, and the battery drains faster";
}

// The kmax of a game's way of showing 60 / k frames a second, or -1 for none.
static int rate_steps(const O2nGameInfo *gi) {
    if (!gi) return -1;
    if (gi->present_gate.on) return gi->present_gate.kmax;
    if (gi->frame_steps.on) return gi->frame_steps.kmax;
    return -1;
}

// The rates the choices after "off" give, smallest first, for k from kmax down to 1.
static uint32_t rate_list(uint32_t kmax, uint32_t *rates) {
    uint32_t n = 0;
    for (uint32_t k = o2n_pgate_k_max(kmax); k >= 1; --k)
        if (60 / k >= O2N_FPS_LIMIT_MIN) rates[n++] = 60 / k;
    return n;
}

static uint32_t fps_choices(const O2nGameInfo *gi) {
    int km = rate_steps(gi);
    if (km < 0) return 1 + (O2N_FPS_LIMIT_MAX - O2N_FPS_LIMIT_MIN + 1);
    uint32_t rates[8];
    return 1 + rate_list((uint32_t)km, rates);
}

static uint32_t fps_of_choice(const O2nGameInfo *gi, uint32_t index) {
    if (index == 0 || index >= fps_choices(gi)) return 0;
    int km = rate_steps(gi);
    if (km < 0) return O2N_FPS_LIMIT_MIN + index - 1;
    uint32_t rates[8];
    rate_list((uint32_t)km, rates);
    return rates[index - 1];
}

static uint32_t fps_chosen(const O2nGameInfo *gi, uint32_t fps_limit) {
    if (fps_limit < O2N_FPS_LIMIT_MIN || fps_limit > O2N_FPS_LIMIT_MAX) return 0;
    int km = rate_steps(gi);
    if (km < 0) return fps_limit - O2N_FPS_LIMIT_MIN + 1;
    uint32_t want = 60 / o2n_pgate_k_min(fps_limit, (uint32_t)km);
    uint32_t n = fps_choices(gi);
    for (uint32_t i = 1; i < n; ++i)
        if (fps_of_choice(gi, i) == want) return i;
    return 0;
}

// ------------------------------------------------------------------ retry stop

static const uint32_t kRetrySteps[] = {0, 20, 50, 100, 300, 1000};

static const uint32_t kRetryChoices = sizeof kRetrySteps / sizeof kRetrySteps[0];

static uint32_t retry_of_choice(uint32_t choice) {
    return choice < kRetryChoices ? kRetrySteps[choice] : 0;
}

// The first step that is not below the setting, else the last.
static uint32_t retry_chosen(uint32_t retry_stop) {
    uint32_t i = 0;
    while (i + 1 < kRetryChoices && kRetrySteps[i] < retry_stop) ++i;
    return i;
}

// ------------------------------------------------------------------ rows

O2nRowState o2n_row_state(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nRow *row) {
    O2nRowState st = {.shown = true};
    switch (row->kind) {
    case O2N_ROW_OPTION:
        st.choices = option_choices(row);
        st.chosen = option_chosen(gi, cfg, row);
        option_note(gi, cfg, row, &st.note);
        break;
    case O2N_ROW_RENDER:
        st.shown = graphics_rows(gi);
        st.choices = o2n_sizes_offered(gi).count;
        st.chosen = render_chosen(gi, cfg);
        render_note(gi, cfg, &st.note);
        break;
    case O2N_ROW_UPSCALING:
        st.shown = graphics_rows(gi);
        st.choices = upscale_choices(gi);
        st.chosen = upscale_chosen(gi, cfg);
        st.idle = upscale_idle(gi, cfg);
        upscale_note(gi, cfg, &st.note);
        break;
    case O2N_ROW_DYNAMIC:
        st.shown = dynamic_rows(gi);
        st.choices = 2;
        st.chosen = cfg->dynamic;
        st.idle = dynamic_idle(gi, cfg);
        dynamic_note(gi, cfg, &st.note);
        break;
    case O2N_ROW_FLOOR:
        st.shown = dynamic_rows(gi);
        st.choices = floor_choices(gi);
        st.chosen = floor_chosen(gi, cfg);
        st.idle = !o2n_scene(gi, cfg).dynamic;
        floor_note(gi, cfg, &st.note);
        break;
    case O2N_ROW_TEXTURE:
        st.choices = O2N_TEXTURE_CHOICES;
        st.chosen = texture_chosen(cfg);
        put(&st.note, cfg->texture_size
                          ? "Larger textures are cut to this size after loading. Lower frees memory and looks blurrier"
                          : "Textures keep the size they were loaded with. Uses the most memory");
        break;
    case O2N_ROW_FPS:
        st.choices = fps_choices(gi);
        st.chosen = fps_chosen(gi, cfg->fps_limit);
        put(&st.note, fps_note(gi, cfg));
        break;
    case O2N_ROW_RETRY:
        st.choices = kRetryChoices;
        st.chosen = retry_chosen(cfg->retry_stop);
        put(&st.note, cfg->retry_stop ? "Closes the game after this many failures of one request in a row. "
                                        "Play since your last save is lost"
                                      : "A request that always fails does not close the game");
        break;
    }
    return st;
}

O2nText o2n_row_value(const O2nGameInfo *gi, const O2nRow *row, uint32_t choice) {
    O2nText text = {""};
    switch (row->kind) {
    case O2N_ROW_OPTION: option_value(gi, row, choice, &text); break;
    case O2N_ROW_RENDER: size_text(gi, choice, &text); break;
    case O2N_ROW_UPSCALING: upscale_value(gi, choice, &text); break;
    case O2N_ROW_DYNAMIC: put(&text, choice ? "On" : "Off"); break;
    case O2N_ROW_FLOOR: size_text(gi, choice + 1, &text); break;
    case O2N_ROW_TEXTURE: texture_value(choice, &text); break;
    case O2N_ROW_FPS: {
        const uint32_t fps = fps_of_choice(gi, choice);
        if (fps) put_number(&text, "%u fps", fps, 0);
        else put(&text, "Off");
        break;
    }
    case O2N_ROW_RETRY: {
        const uint32_t failures = retry_of_choice(choice);
        if (failures) put_number(&text, "After %u", failures, 0);
        else put(&text, "Off");
        break;
    }
    }
    return text;
}

bool o2n_row_choose(const O2nGameInfo *gi, O2nConfig *cfg, const O2nRow *row, uint32_t choice) {
    switch (row->kind) {
    case O2N_ROW_OPTION: return option_choose(gi, cfg, row, choice);
    case O2N_ROW_RENDER: render_choose(gi, cfg, choice); break;
    case O2N_ROW_UPSCALING: upscale_choose(gi, cfg, choice); break;
    case O2N_ROW_DYNAMIC:
        cfg->dynamic = choice != 0;
        cfg->chosen |= O2N_CHOSE_DYNAMIC;
        break;
    case O2N_ROW_FLOOR: floor_choose(gi, cfg, choice); break;
    case O2N_ROW_TEXTURE:
        cfg->texture_size = o2n_texture_size(choice);
        cfg->chosen |= O2N_CHOSE_TEXTURE_SIZE;
        break;
    case O2N_ROW_FPS:
        cfg->fps_limit = fps_of_choice(gi, choice);
        cfg->chosen |= O2N_CHOSE_FPS_LIMIT;
        break;
    case O2N_ROW_RETRY: cfg->retry_stop = retry_of_choice(choice); break;
    }
    return true;
}
