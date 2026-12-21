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
    size_t g = o2n_option_group_len(name);
    return g ? name + g + 1 : name;
}

static void put(char *out, size_t size, const char *s) {
    if (size) o2n_strlcpy(out, s, size);
}

// The text that names an option as one choice of its row.
static void choice_text(const O2nOption *o, char *out, size_t size) {
    const char *sep = label_split(o->label);
    put(out, size, sep ? sep + 2 : name_value(o->name));
}

// ------------------------------------------------------------------ option rows

static bool in_upscale_group(const O2nGameInfo *gi, const char *name) {
    size_t g = o2n_option_group_len(name);
    return g && strlen(gi->upscale_group) == g && strncmp(name, gi->upscale_group, g) == 0;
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

uint32_t o2n_option_rows(const O2nGameInfo *gi, O2nOptionRow *rows, uint32_t cap) {
    uint32_t n = 0;
    for (uint32_t k = 0; k < gi->option_count && n < cap; ++k) {
        const char *name = gi->option[k].name;
        if (in_upscale_group(gi, name)) continue;
        bool group = o2n_option_group_len(name) > 0;
        // A group's row stands at its first member; later members are in it already.
        bool repeat = false;
        for (uint32_t j = 0; group && j < k && !repeat; ++j)
            repeat = o2n_option_same_group(gi->option[j].name, name);
        if (repeat) continue;
        O2nOptionRow *r = rows + n;
        ++n;
        memset(r, 0, sizeof *r);
        r->group = group;
        r->none_member = -1;
        if (!group) {
            r->member[r->count++] = k;
            r->swaps = has_swap(gi, k);
            continue;
        }
        uint32_t size = 0;
        for (uint32_t j = k; j < gi->option_count; ++j)
            size += o2n_option_same_group(gi->option[j].name, name);
        for (uint32_t j = k; j < gi->option_count; ++j) {
            if (!o2n_option_same_group(gi->option[j].name, name)) continue;
            if (size > 1 && r->none_member < 0 && !has_own_changes(gi, j)) {
                r->none_member = (int)j;
                continue;
            }
            r->member[r->count++] = j;
            if (has_swap(gi, j)) r->swaps = true;
        }
    }
    return n;
}

uint32_t o2n_option_row_choices(const O2nOptionRow *row) {
    return row->group ? 1 + row->count : 2;
}

int o2n_option_row_choice(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nOptionRow *row) {
    bool chosen;
    if (!row->group) return o2n_option_on(gi, cfg, row->member[0], &chosen) ? 1 : 0;
    for (uint32_t i = 0; i < row->count; ++i)
        if (o2n_option_on(gi, cfg, row->member[i], &chosen)) return (int)i + 1;
    return 0;
}

bool o2n_option_row_set(const O2nGameInfo *gi, O2nConfig *cfg, const O2nOptionRow *row, int choice) {
    if (!row->group) return o2n_config_set_option(cfg, gi->option[row->member[0]].name, choice != 0);
    bool ok = true;
    for (uint32_t i = 0; i < row->count; ++i)
        ok &= o2n_config_set_option(cfg, gi->option[row->member[i]].name, choice == (int)i + 1);
    if (row->none_member >= 0)
        ok &= o2n_config_set_option(cfg, gi->option[row->none_member].name, choice == 0);
    return ok;
}

void o2n_option_row_title(const O2nGameInfo *gi, const O2nOptionRow *row, char *out, size_t outsz) {
    const O2nOption *head = gi->option + row->member[0];
    if (!row->group) {
        put(out, outsz, head->label[0] ? head->label : head->name);
        return;
    }
    const char *sep = label_split(head->label);
    if (sep) {
        size_t n = (size_t)(sep - head->label);
        if (outsz) {
            if (n > outsz - 1) n = outsz - 1;
            memcpy(out, head->label, n);
            out[n] = 0;
        }
        return;
    }
    size_t g = o2n_option_group_len(head->name);
    if (outsz) {
        if (g > outsz - 1) g = outsz - 1;
        memcpy(out, head->name, g);
        out[g] = 0;
    }
}

// The option a choice stands for, or NULL (single option: its own; group: a member, the
// none member for choice 0 and for a choice past the end).
static const O2nOption *choice_option(const O2nGameInfo *gi, const O2nOptionRow *row, int choice) {
    if (!row->group) return &gi->option[row->member[0]];
    if (choice >= 1 && (uint32_t)choice <= row->count) return &gi->option[row->member[choice - 1]];
    return row->none_member >= 0 ? &gi->option[row->none_member] : NULL;  // choice 0, or none such
}

void o2n_option_row_value(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nOptionRow *row,
                          int choice, char *out, size_t outsz) {
    (void)cfg;
    if (!row->group) {
        put(out, outsz, choice ? "On" : "Off");
        return;
    }
    const O2nOption *o = choice_option(gi, row, choice);
    if (o) choice_text(o, out, outsz);
    else put(out, outsz, "Default");
}

void o2n_option_row_note(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nOptionRow *row,
                         char *out, size_t outsz) {
    const O2nOption *o = choice_option(gi, row, o2n_option_row_choice(gi, cfg, row));
    if (!o) {
        put(out, outsz, "");
        return;
    }
    if (o->note[0]) {
        put(out, outsz, o->note);
        return;
    }
    if (!row->group) {
        put(out, outsz, "");
        return;
    }
    // The member's label, unless it only says what the title and value already do.
    char title[O2N_OPTION_LABEL_MAX], value[O2N_OPTION_LABEL_MAX];
    o2n_option_row_title(gi, row, title, sizeof title);
    choice_text(o, value, sizeof value);
    bool said = label_split(o->label) || strcmp(o->label, value) == 0;
    put(out, outsz, said ? "" : o->label);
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

bool o2n_graphics_rows(const O2nGameInfo *gi) {
    return gi->scene_site_count > 0;
}

static uint32_t sizes_of(const O2nGameInfo *gi, O2nSize *sz) {
    return o2n_render_sizes(gi, sz, O2N_RENDER_SIZE_MAX);
}

static void put_size(char *out, size_t size, O2nSize s) {
    if (size) o2n_snprintf(out, size, "%ux%u", (unsigned)s.w, (unsigned)s.h);
}

uint32_t o2n_render_choice(const O2nGameInfo *gi, const O2nConfig *cfg) {
    return o2n_render_size_index(gi, cfg->render_w, cfg->render_h);
}

void o2n_render_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    uint32_t n = sizes_of(gi, sz);
    if (choice >= n) choice = n - 1;
    cfg->render_w = sz[choice].w;
    cfg->render_h = sz[choice].h;
    cfg->render_set = true;
}

void o2n_size_text(const O2nGameInfo *gi, uint32_t index, char *out, size_t outsz) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    uint32_t n = sizes_of(gi, sz);
    put_size(out, outsz, sz[index < n ? index : n - 1]);
}

static bool full_size(uint16_t w, uint16_t h) {
    return w == O2N_OUTPUT_WIDTH && h == O2N_OUTPUT_HEIGHT;
}

void o2n_render_note(const O2nGameInfo *gi, const O2nConfig *cfg, char *out, size_t outsz) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    const char *s = "Text gets stretched too";
    if (ch.on && full_size(ch.pw, ch.ph)) s = full_size(ch.rw, ch.rh) ? "Lower: lighter, blurrier" : "3D only, text stays sharp";
    put(out, outsz, s);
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

uint32_t o2n_upscale_choices(const O2nGameInfo *gi) {
    if (!own_upscalers(gi)) return O2N_UP_COUNT;
    uint32_t idx[O2N_OPTION_MAX];
    return upscale_members(gi, idx, O2N_OPTION_MAX) + 1;
}

uint32_t o2n_upscale_choice(const O2nGameInfo *gi, const O2nConfig *cfg) {
    if (!own_upscalers(gi)) return o2n_up_from_name(cfg->upscaling);
    int m = o2n_upscaling_member(gi, cfg);
    if (m < 0) return 0;
    uint32_t idx[O2N_OPTION_MAX];
    uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
    for (uint32_t i = 0; i < n; ++i)
        if (idx[i] == (uint32_t)m) return i + 1;
    return 0;
}

void o2n_upscale_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    const char *name = "";
    if (!own_upscalers(gi)) {
        if (choice < O2N_UP_COUNT) name = o2n_up_name(choice);
    } else {
        uint32_t idx[O2N_OPTION_MAX];
        uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
        if (choice >= 1 && choice <= n) name = name_value(gi->option[idx[choice - 1]].name);
    }
    o2n_strlcpy(cfg->upscaling, name, sizeof cfg->upscaling);
    cfg->upscaling_set = true;
}

void o2n_upscale_value(const O2nGameInfo *gi, uint32_t choice, char *out, size_t outsz) {
    if (!own_upscalers(gi)) {
        put(out, outsz, choice > 0 && choice < O2N_UP_COUNT ? o2n_up_label(choice) : "None");
        return;
    }
    uint32_t idx[O2N_OPTION_MAX];
    uint32_t n = upscale_members(gi, idx, O2N_OPTION_MAX);
    if (choice >= 1 && choice <= n) choice_text(&gi->option[idx[choice - 1]], out, outsz);
    else put(out, outsz, "None");
}

// Whether an upscaler is chosen: the game's own member, or one of the runtime's.
static bool upscaler_chosen(const O2nGameInfo *gi, const O2nConfig *cfg) {
    return o2n_upscaling_member(gi, cfg) >= 0 || o2n_present_upscale(gi, cfg) != O2N_UP_NONE;
}

void o2n_upscale_note(const O2nGameInfo *gi, const O2nConfig *cfg, char *out, size_t outsz) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    bool full = ch.on && full_size(ch.rw, ch.rh);
    bool own = own_upscalers(gi);
    int member = own ? o2n_upscaling_member(gi, cfg) : -1;
    const char *s;
    if (member >= 0) {
        const char *own_note = gi->option[member].note;
        if (gi->upscale_always && ch.on) s = own_note[0] ? own_note : "Upscales the 3D";
        else if (full && !ch.dyn) s = "No effect at 1280x720";
        else s = own_note[0] ? own_note : "3D only, text stays sharp";
    } else if (own) {
        if (!full) s = "Plain stretch, text too";
        else if (ch.dyn) s = "Drops get a plain stretch";
        else s = gi->upscale_always ? "Plain stretch" : "No effect at 1280x720";
    } else {
        uint32_t mode = o2n_present_upscale(gi, cfg);
        if (full) s = mode == O2N_UP_NONE && gi->upscale_always && !ch.dyn ? "Plain stretch" : "No effect at 1280x720";
        else if (mode == O2N_UP_SHARP) s = "Lighter than FSR 1";
        else if (mode == O2N_UP_FSR1) s = "Sharpest, heaviest";
        else s = "Plain stretch, text too";
    }
    put(out, outsz, s);
}

bool o2n_upscale_inactive(const O2nGameInfo *gi, const O2nConfig *cfg) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    if (!ch.on || !upscaler_chosen(gi, cfg) || !full_size(ch.rw, ch.rh)) return false;
    // A game's own upscaler still has something to upscale under dynamic
    // resolution, and with upscale_always at every size.
    return !(own_upscalers(gi) && (ch.dyn || gi->upscale_always));
}

// Dynamic resolution and the lowest resolution.

bool o2n_dynamic_rows(const O2nGameInfo *gi) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    return o2n_graphics_rows(gi) && sizes_of(gi, sz) > 1 && o2n_scene_dynamic(gi);
}

static bool at_lowest(const O2nGameInfo *gi, const O2nConfig *cfg) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    return o2n_render_choice(gi, cfg) + 1 >= sizes_of(gi, sz);
}

void o2n_dynamic_note(const O2nGameInfo *gi, const O2nConfig *cfg, char *out, size_t outsz) {
    if (!outsz) return;
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    if (!cfg->dynamic) {
        put(out, outsz, "Lowers 3D resolution to hold the FPS limit");
    } else if (cfg->fps_limit == 0) {
        put(out, outsz, "Needs an FPS limit");
    } else if (at_lowest(gi, cfg)) {
        put(out, outsz, "Render resolution is already the lowest");
    } else if (!ch.dyn) {
        O2nSize sz[O2N_RENDER_SIZE_MAX];
        sizes_of(gi, sz);
        o2n_snprintf(out, outsz, "Lowest resolution must be below %ux%u", (unsigned)sz[o2n_render_choice(gi, cfg)].w,
                     (unsigned)sz[o2n_render_choice(gi, cfg)].h);
    } else {
        o2n_snprintf(out, outsz, "Down to %ux%u to hold %u fps", (unsigned)ch.fw, (unsigned)ch.fh, (unsigned)cfg->fps_limit);
    }
}

bool o2n_dynamic_inactive(const O2nGameInfo *gi, const O2nConfig *cfg) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    return cfg->dynamic && !ch.dyn;
}

uint32_t o2n_floor_choices(const O2nGameInfo *gi) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    uint32_t n = sizes_of(gi, sz);
    return n ? n - 1 : 0;
}

uint32_t o2n_floor_choice(const O2nGameInfo *gi, const O2nConfig *cfg) {
    uint32_t at = o2n_render_size_index(gi, cfg->floor_w, cfg->floor_h);
    return at ? at - 1 : 0;
}

void o2n_floor_set(const O2nGameInfo *gi, O2nConfig *cfg, uint32_t choice) {
    O2nSize sz[O2N_RENDER_SIZE_MAX];
    uint32_t n = sizes_of(gi, sz);
    uint32_t at = choice < n - 1 ? choice + 1 : n - 1;
    cfg->floor_w = sz[at].w;
    cfg->floor_h = sz[at].h;
    cfg->floor_set = 1;
}

void o2n_floor_note(const O2nGameInfo *gi, const O2nConfig *cfg, char *out, size_t outsz) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    const char *s = "";
    if (!cfg->dynamic) s = "Dynamic resolution is off";
    else if (cfg->fps_limit == 0) s = "Dynamic resolution needs an FPS limit";
    else if (at_lowest(gi, cfg)) s = "Render resolution is already the lowest";
    else if (!ch.dyn) s = "Must be below the render resolution";
    put(out, outsz, s);
}

bool o2n_floor_inactive(const O2nGameInfo *gi, const O2nConfig *cfg) {
    O2nSceneChoice ch;
    o2n_scene_choice(gi, cfg, &ch);
    return !ch.dyn;
}

// ------------------------------------------------------------------ texture size

uint32_t o2n_texture_choices(void) {
    return 1 + O2N_TEXTURE_SIZE_COUNT;
}

uint32_t o2n_texture_choice(const O2nConfig *cfg) {
    if (cfg->texture_size == 0) return 0;
    // the largest step not above the size (the smallest when it is below all)
    for (uint32_t i = 0; i < O2N_TEXTURE_SIZE_COUNT; ++i)
        if (o2n_texture_sizes[i] <= cfg->texture_size) return i + 1;
    return O2N_TEXTURE_SIZE_COUNT;
}

void o2n_texture_set(O2nConfig *cfg, uint32_t choice) {
    cfg->texture_size = choice >= 1 && choice <= O2N_TEXTURE_SIZE_COUNT ? o2n_texture_sizes[choice - 1] : 0;
    cfg->texture_size_set = true;
}

void o2n_texture_value(uint32_t choice, char *out, size_t outsz) {
    if (choice >= 1 && choice <= O2N_TEXTURE_SIZE_COUNT) {
        if (outsz) o2n_snprintf(out, outsz, "%u", (unsigned)o2n_texture_sizes[choice - 1]);
    } else {
        put(out, outsz, "Full");
    }
}

void o2n_texture_note(const O2nConfig *cfg, char *out, size_t outsz) {
    put(out, outsz, cfg->texture_size ? "Less memory, blurrier textures" : "");
}

// ------------------------------------------------------------------ fps limit

const char *o2n_fps_note(const O2nGameInfo *gi, const O2nConfig *cfg) {
    if (!gi || !o2n_dynamic_rows(gi)) return "";
    return cfg->fps_limit ? "Dynamic resolution aims for this" : "Dynamic resolution needs a limit";
}

// The kmax of a game's way of showing 60 / k frames a second, or -1 for none.
static int rate_steps(const O2nGameInfo *gi) {
    if (!gi) return -1;
    if (gi->has_present_gate) return gi->present_gate_kmax;
    if (gi->has_frame_steps) return gi->frame_steps_kmax;
    return -1;
}

// The rates the choices after "off" give, smallest first, for k from kmax down to 1.
static uint32_t rate_list(uint32_t kmax, uint32_t *rates) {
    uint32_t n = 0;
    for (uint32_t k = o2n_pgate_k_max(kmax); k >= 1; --k)
        if (60 / k >= O2N_FPS_LIMIT_MIN) rates[n++] = 60 / k;
    return n;
}

uint32_t o2n_fps_choice_count(const O2nGameInfo *gi) {
    int km = rate_steps(gi);
    if (km < 0) return 1 + (O2N_FPS_LIMIT_MAX - O2N_FPS_LIMIT_MIN + 1);
    uint32_t rates[8];
    return 1 + rate_list((uint32_t)km, rates);
}

uint32_t o2n_fps_choice_value(const O2nGameInfo *gi, uint32_t index) {
    if (index == 0 || index >= o2n_fps_choice_count(gi)) return 0;
    int km = rate_steps(gi);
    if (km < 0) return O2N_FPS_LIMIT_MIN + index - 1;
    uint32_t rates[8];
    rate_list((uint32_t)km, rates);
    return rates[index - 1];
}

uint32_t o2n_fps_choice_index(const O2nGameInfo *gi, uint32_t fps_limit) {
    if (fps_limit < O2N_FPS_LIMIT_MIN || fps_limit > O2N_FPS_LIMIT_MAX) return 0;
    int km = rate_steps(gi);
    if (km < 0) return fps_limit - O2N_FPS_LIMIT_MIN + 1;
    uint32_t want = 60 / o2n_pgate_k_min(fps_limit, (uint32_t)km);
    uint32_t n = o2n_fps_choice_count(gi);
    for (uint32_t i = 1; i < n; ++i)
        if (o2n_fps_choice_value(gi, i) == want) return i;
    return 0;
}

// ------------------------------------------------------------------ retry stop

static const uint32_t kRetrySteps[] = {0, 20, 50, 100, 300, 1000};

uint32_t o2n_retry_choice_count(void) {
    return sizeof kRetrySteps / sizeof kRetrySteps[0];
}

uint32_t o2n_retry_choice_value(uint32_t index) {
    return index < o2n_retry_choice_count() ? kRetrySteps[index] : 0;
}

uint32_t o2n_retry_choice_index(uint32_t retry_stop) {
    uint32_t n = o2n_retry_choice_count();
    for (uint32_t i = 0; i < n; ++i)
        if (kRetrySteps[i] >= retry_stop) return i;
    return n - 1;
}
