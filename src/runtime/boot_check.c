/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The profile (game.ini) is read by src/common/config.c, which notes the line
   of each value it could not take. The game does not start with such a line:
   here it becomes a message that says what the line must look like. */

#include "boot_priv.h"

#include <stdio.h>
#include <string.h>

#include "o2n/pgate.h"

typedef struct {
    O2nProfileFault kind;
    const char *must;    /* what is wrong with the line */
    uint32_t number[5];  /* for the %u in it */
} Message;

#define ON_OFF " must be on or off"
#define OFF_ON_ALT " must be off, on or alternate"
#define ON_OFF_ALT " must be on, off or alternate"
#define POOL_KIND " must be uncached or cached"

/* The first one that applies is reported. */
static const Message k_faults[] = {
    {O2N_BAD_OPTION,
     "an option must be 'option = <name> on|off <label>' (name: letters, "
     "digits and _, with one : at most between a group and a value, under %u "
     "characters; label under %u), each name once, %u options at most and one "
     "of a group on; a note must be 'note = <name> <text>', the option declared "
     "above and the text under %u characters",
     {O2N_OPTION_NAME_MAX, O2N_OPTION_LABEL_MAX, O2N_OPTION_MAX, O2N_OPTION_NOTE_MAX}},
    {O2N_BAD_CODE,
     "a code line must be 'code = cave+0x<offset> <word> ...' (0x<hex> or "
     "b:|bl:<module>+0x<offset>), %u words at most, each word of the cave set "
     "once, and %u branches at most in all",
     {O2N_CODE_LINE_WORDS, O2N_CODE_BRANCH_MAX}},
    {O2N_BAD_SIZE_KEY,
     "size lines are gone: render sizes are settings now (render, "
     "upscaling, dynamic, dynamic_floor); delete these lines and the options "
     "that belong to them",
     {0}},
    {O2N_BAD_SCENE,
     "size_step must be '<width>x<height>' (1..512, once), scene_aim "
     "a number from 50 to 100 (once) and scene_size '<module>+0x<offset> "
     "0x<old word> <new word> <what> [note]', where <what> names a value that "
     "the runtime knows and that fits the new word (%u lines at "
     "most)",
     {O2N_SCENE_WORD_MAX}},
    {O2N_BAD_ROMFS_HIDE,
     "romfs_hide must be a path relative to the romfs folder ('dir/file', "
     "under %u characters, no . or .. in it; %u lines at most)",
     {O2N_ROMFS_HIDE_LEN, O2N_ROMFS_HIDE_MAX}},
    {O2N_BAD_LANGUAGE,
     "language must be a language code such as en-US (letters, digits "
     "and -, 7 characters at most)",
     {0}},
    {O2N_BAD_GAME_LOG,
     "game_log must be '<module>+0x<offset> 0x<first word> [note]' (at most "
     "%u lines)",
     {O2N_GAME_LOG_MAX}},
    {O2N_BAD_PROBE,
     "probe must be '<module>+0x<offset> 0x<word there> [note]' (at most "
     "%u lines)",
     {O2N_PROBE_MAX}},
    {O2N_BAD_PROBE_IF,
     "probe_if must be '<module>+0x<offset> <register><steps>[&0x<mask>] "
     "==|!=|>=|< 0x<value>' (at most %u lines)",
     {O2N_PROBE_MAX}},
    {O2N_BAD_PROBE_VALUES,
     "probe_values must be '<module>+0x<offset> <register><steps>' (at most "
     "%u lines)",
     {O2N_PROBE_MAX}},
    {O2N_BAD_PRESENT_GATE,
     "present_gate must be '<module>+0x<offset> 0x<word there> w<n> [note]' "
     "(one line)",
     {0}},
    {O2N_BAD_PRESENT_GATE_KEEP,
     "present_gate_keep must list 16-digit compute shader keys (at most %u "
     "in all), and there must be a present_gate line",
     {O2N_PGATE_KEEP_MAX}},
    {O2N_BAD_FRAME_STEPS,
     "frame_steps must be '<module>+0x<offset> 0x<word there> x<n> [max<k>] "
     "[note]' (one line; n is 0 to 15, k is 1 to %u)",
     {O2N_PGATE_KMAX}},
    {O2N_BAD_SCENE_GPU_TIME,
     "scene_gpu_time must be '<module>+0x<offset> 0x<word there> x<n> "
     "[over <percent>/<frames> under <percent>/<frames> hold <percent>] [note]' "
     "(one line; n is 0 to 15, under < hold < over, 1 to 255 frames)",
     {0}},
    {O2N_BAD_NVN_DISCARD, "nvn_discard_pool must be a pool slot, 1 to 7", {0}},
    {O2N_BAD_TEXTURE_SIZE, "texture_size must be full, 2048, 1024, 512, 256 or 128", {0}},
    {O2N_BAD_RENDER, "render must be <width>x<height>, each 16 to 4096", {0}},
    {O2N_BAD_DYNAMIC, "dynamic" ON_OFF, {0}},
    {O2N_BAD_FLOOR, "dynamic_floor must be <width>x<height>, each 16 to 4096", {0}},
    {O2N_BAD_MAX_ANISO, "gpu_max_anisotropy must be 1, 2, 4, 8 or 16", {0}},
    {O2N_BAD_SCENE_FXAA,
     "scene_fxaa must be one line, [@<option>] on, its option declared above",
     {0}},
    {O2N_BAD_BARRIER_L2, "gpu_barrier_l2" ON_OFF_ALT, {0}},
    {O2N_BAD_BIND_CACHE, "gpu_bind_cache" OFF_ON_ALT, {0}},
    {O2N_BAD_GS_FOLD, "gpu_gs_fold" OFF_ON_ALT, {0}},
    {O2N_BAD_LOCK_SPIN, "lock_spin" OFF_ON_ALT, {0}},
    {O2N_BAD_NVN_COMMAND_ASK,
     "nvn_command_ask must be driver, remember, spill or alternate",
     {0}},
    {O2N_BAD_SWAPCHAIN_IMAGES, "gpu_swapchain_images must be game, 2, 3 or 4", {0}},
    {O2N_BAD_PRESENT_PACING, "present_pacing must be off or on", {0}},
    {O2N_BAD_NVN_COMMAND_MIN,
     "nvn_command_min must be 512, 1024, 2048, 4096, 8192 or 16384",
     {0}},
    {O2N_BAD_CLEAR_SKIP, "gpu_clear_skip" ON_OFF_ALT, {0}},
    {O2N_BAD_ASYNC_SUBMIT, "gpu_async_submit" ON_OFF, {0}},
    {O2N_BAD_FRAME_AHEAD, "gpu_frame_ahead" OFF_ON_ALT, {0}},
    {O2N_BAD_SYNC_AHEAD, "gpu_sync_ahead" OFF_ON_ALT, {0}},
    {O2N_BAD_RENDER_COND, "gpu_render_condition" ON_OFF_ALT, {0}},
    {O2N_BAD_TILED_CACHE, "gpu_tiled_cache" OFF_ON_ALT, {0}},
    {O2N_BAD_CACHED_POOLS, "gpu_cached_pools" POOL_KIND, {0}},
    {O2N_BAD_UNCACHED_POOLS, "gpu_uncached_pools" POOL_KIND, {0}},
    {O2N_BAD_SHADER_SWAP,
     "shader_swap must be '[@<option> [@<option>]] <key> <key> [note]' (options "
     "declared above, two different keys of 16 hex digits; at most %u lines)",
     {O2N_SHADER_SWAP_MAX}},
    {O2N_BAD_SHADER_DEPTH_OFF,
     "shader_depth_off must be '[@<option>] <key> [note]' (an option "
     "declared above, a key of 16 hex digits, each once; at most %u lines)",
     {O2N_SHADER_DEPTH_OFF_MAX}},
    {O2N_BAD_TIMESTAMPS, "gpu_timestamps must be ns or raw", {0}},
    {O2N_BAD_DITHER, "gpu_ordered_dither must be keep or flat", {0}},
    {O2N_BAD_BISECT,
     "gpu_bisect takes 16-digit shader keys (256 in all), gpu_bisect_ms a "
     "phase length of 100-60000 ms",
     {0}},
    {O2N_BAD_MARKS, "gpu_marks" ON_OFF, {0}},
    {O2N_BAD_FG_TURNS, "frame_gen_turns must be off, hold, patient or alternate", {0}},
    {O2N_BAD_PIC_TIMING, "picture_timing" ON_OFF, {0}},
    {O2N_BAD_READBACK, "gpu_readback" ON_OFF, {0}},
    {O2N_BAD_PASSTHROUGH_TEST, "gpu_passthrough_test" ON_OFF, {0}},
    {O2N_BAD_ZALIAS_PROBE, "zalias_probe" ON_OFF, {0}},
    {O2N_BAD_PRESENT_WAIT, "gpu_present_wait must be service or game", {0}},
    {O2N_BAD_EVENTS,
     "online_events must be on or off; event must be '<YYYY-MM-DD> "
     "<YYYY-MM-DD> <label>' (at most %u, the label under %u characters)",
     {O2N_EVENT_MAX, O2N_EVENT_LABEL_MAX}},
    {O2N_BAD_FOURTH_CORE, "fourth_core must be off, on, service, shared or shared_alternate", {0}},
    {O2N_BAD_SERIALIZE,
     "gpu_serialize must be off, lists, calls, queues, kick or own",
     {0}},
    {O2N_BAD_ZCULL, "gpu_zcull must be all, main or off", {0}},
    {O2N_BAD_TARGET_BARRIER, "gpu_target_barrier" ON_OFF_ALT, {0}},
    {O2N_BAD_L2_WAIT, "gpu_l2_wait must be off, barriers or lists", {0}},
    {O2N_BAD_LIST_SPLIT, "gpu_list_split" ON_OFF, {0}},
    {O2N_BAD_DRY_FENCE, "gpu_dry_fence" ON_OFF, {0}},
    {O2N_BAD_REPLAY_RARE, "gpu_replay_rare" ON_OFF, {0}},
    {O2N_BAD_KICK_SPLIT, "gpu_kick_split" ON_OFF, {0}},
    {O2N_BAD_SKIP, "gpu_skip takes 16-digit shader keys (64 in all)", {0}},
    {O2N_BAD_STALL_SAMPLES,
     "stall_samples must be two whole seconds, 5 <= first < second <= "
     "3600",
     {0}},
    {O2N_BAD_CALLER_PRIO, "caller_priority must be current or own", {0}},
    {O2N_BAD_STALL_DUMP,
     "stall_dump must be '<module>+0x<offset> x<19..28><steps>:0x<size>' "
     "(the size a multiple of 8; at most %u lines)",
     {O2N_PEEK_MAX}},
};

static bool has_probe(const O2nGameInfo *gi, const char *module, uint32_t offset)
{
    for (uint32_t k = 0; k < gi->probe_count; k++) {
        if (gi->probe[k].offset == offset && strcmp(gi->probe[k].module, module) == 0) {
            return true;
        }
    }
    return false;
}

bool boot_check_profile(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    if (gi->patch_bad) {
        return boot_fail("%s line %u: %u patch line(s) are malformed or over the limit of %u",
                         O2N_GAME_INFO_NAME, gi->bad_line[O2N_BAD_PATCH], gi->patch_bad, O2N_PATCH_MAX);
    }
    for (size_t k = 0; k < O2N_ARRAY_SIZE(k_faults); k++) {
        const Message *f = &k_faults[k];
        const uint32_t line = gi->bad_line[f->kind], *n = f->number;
        if (line) {
            char must[640];
            snprintf(must, sizeof(must), f->must, n[0], n[1], n[2], n[3], n[4]);
            return boot_fail("%s line %u: %s", O2N_GAME_INFO_NAME, line, must);
        }
    }
    if (gi->bad_line[O2N_BAD_GONE_KEY]) {
        const O2nGoneKey *key = o2n_config_gone(gi->gone_key);
        return boot_fail("%s line %u: %s is gone: %s; remove the line from the profile and "
                         "upload it again",
                         O2N_GAME_INFO_NAME, gi->bad_line[O2N_BAD_GONE_KEY], key->name, key->why);
    }
    const O2nPatch *const clash = o2n_code_clash(&gi->code, gi->patch, gi->patch_count);
    if (clash) {
        return boot_fail("%s: patch cave+0x%x: a code line sets that word too",
                         O2N_GAME_INFO_NAME, clash->offset);
    }
    for (uint32_t k = 0; k < gi->probe_if_count; k++) {
        const O2nPeek *at = &gi->probe_if[k].at;
        if (!has_probe(gi, at->module, at->offset)) {
            return boot_fail("%s: probe_if %s+0x%x has no probe line at that place",
                             O2N_GAME_INFO_NAME, at->module, at->offset);
        }
    }
    for (uint32_t k = 0; k < gi->probe_values_count; k++) {
        const O2nPeek *at = &gi->probe_values[k];
        if (!has_probe(gi, at->module, at->offset)) {
            return boot_fail("%s: probe_values %s+0x%x has no probe line at that place",
                             O2N_GAME_INFO_NAME, at->module, at->offset);
        }
    }
    return true;
}

void boot_log_options(void)
{
    const O2nGameInfo *gi = g_boot.gi;
    if (gi->patch_count) {
        O2N_INFO("%s: %u patch line(s)", O2N_GAME_INFO_NAME, gi->patch_count);
    }
    for (uint32_t k = 0; k < gi->option_count; k++) {
        uint32_t patches = 0;
        const O2nOptionState state = o2n_option_state(gi, g_boot.cfg, k);
        for (uint32_t i = 0; i < gi->patch_count; i++) {
            patches += gi->patch[i].option == k + 1;
        }
        O2N_INFO("option %s: %s (%s), %u patch(es): %s", gi->option[k].name, state.on ? "on" : "off",
                 state.chosen ? "settings" : "default", patches, gi->option[k].label);
    }
}
