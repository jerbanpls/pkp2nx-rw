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
    uint32_t line;       /* where O2nGameInfo has the line number; 0 there: fine */
    const char *must;    /* what is wrong with the line */
    uint32_t number[5];  /* for the %u in it */
} Fault;

#define AT(field) (uint32_t)offsetof(O2nGameInfo, field)
#define ON_OFF " must be on or off"
#define OFF_ON_ALT " must be off, on or alternate"
#define ON_OFF_ALT " must be on, off or alternate"
#define POOL_KIND " must be uncached or cached"

/* The first one that applies is reported. */
static const Fault k_faults[] = {
    {AT(option_bad_line),
     "an option must be 'option = <name> on|off <label>' (name: letters, "
     "digits, '_', one ':' between a group and a value, under %u bytes; label under %u "
     "bytes; at most %u, each once; one member of a group on by default at most); a "
     "patch's @<name>, 'note = <name> <text>' (under %u bytes, once per option) and "
     "'upscale = <group>' (once) must name an option or group declared above",
     {O2N_OPTION_NAME_MAX, O2N_OPTION_LABEL_MAX, O2N_OPTION_MAX, O2N_OPTION_NOTE_MAX}},
    {AT(code_bad_line),
     "a code line must be 'code = cave+0x<offset> <word> ...' (0x<hex> or "
     "b:/bl:<module>+0x<offset>, at most %u words, inside the cave, each word once; at "
     "most %u branches in all)",
     {O2N_CODE_LINE_WORDS, O2N_CODE_BRANCH_MAX}},
    {AT(size_old_line),
     "size lines are gone: render sizes are settings now (render, "
     "upscaling, dynamic, dynamic_floor); remove the size lines and their options "
     "from the profile and upload it again",
     {0}},
    {AT(scene_bad_line),
     "size_step must be '<width>x<height>' (1..512, once), scene_aim "
     "a percent (50..100, once) and scene_size "
     "'<module>+0x<offset> 0x<old word> 0x<new word> fixed|dyn|fps[f]|handheld.w|"
     "handheld.h|docked.w|docked.h[f][-<rank>/<ranks>] [note]' (a movz shifted by 0, "
     "or by 16 with f, or 0 for a data word; at most %u)",
     {O2N_SCENE_SITE_MAX}},
    {AT(romfs_hide_bad_line),
     "romfs_hide must be a path relative to the romfs folder ('dir/file', "
     "no leading or trailing '/', no '.' or '..'), under %u bytes, at most %u lines",
     {O2N_ROMFS_HIDE_LEN, O2N_ROMFS_HIDE_MAX}},
    {AT(language_bad_line),
     "language must be a language code such as en-US (letters, digits "
     "and '-', at most 7 bytes)",
     {0}},
    {AT(game_log_bad_line),
     "game_log must be '<module>+0x<offset> 0x<first word> [note]' (at most "
     "%u lines)",
     {O2N_GAME_LOG_MAX}},
    {AT(probe_bad_line),
     "probe must be '<module>+0x<offset> 0x<word there> [note]' (at most "
     "%u lines)",
     {O2N_PROBE_MAX}},
    {AT(probe_if_bad_line),
     "probe_if must be '<module>+0x<offset> <register><steps>[&0x<mask>] "
     "<== != >= <> 0x<value>' (at most %u lines)",
     {O2N_PROBE_MAX}},
    {AT(probe_values_bad_line),
     "probe_values must be '<module>+0x<offset> <register><steps>' (at most "
     "%u lines)",
     {O2N_PROBE_MAX}},
    {AT(present_gate_bad_line),
     "present_gate must be '<module>+0x<offset> 0x<word there> w<n> [note]' "
     "(one line)",
     {0}},
    {AT(present_gate_keep_bad_line),
     "present_gate_keep must list 16-digit compute shader keys (at most %u "
     "in all) and needs a present_gate line",
     {O2N_PGATE_KEEP_MAX}},
    {AT(frame_steps_bad_line),
     "frame_steps must be '<module>+0x<offset> 0x<word there> x<n> [max<k>] "
     "[note]' with x0 to x15 and k 1 to %u (one line)",
     {O2N_PGATE_KMAX}},
    {AT(scene_gpu_time_bad_line),
     "scene_gpu_time must be '<module>+0x<offset> 0x<word there> x<n> "
     "[over <p>/<n> under <p>/<n> hold <p>] [note]' with x0 to x15, under < hold < "
     "over (one line)",
     {0}},
    {AT(nvn_discard_bad_line), "nvn_discard_pool must be a pool slot, 1 to 7", {0}},
    {AT(texture_size_bad_line), "texture_size must be full, 2048, 1024, 512, 256 or 128", {0}},
    {AT(render_bad_line), "render must be <width>x<height>, each 16 to 4096", {0}},
    {AT(dynamic_bad_line), "dynamic" ON_OFF, {0}},
    {AT(floor_bad_line), "dynamic_floor must be <width>x<height>, each 16 to 4096", {0}},
    {AT(max_aniso_bad_line), "gpu_max_anisotropy must be 1, 2, 4, 8 or 16", {0}},
    {AT(scene_fxaa_bad_line),
     "scene_fxaa must be one line, [@<option>] on, its option declared above",
     {0}},
    {AT(barrier_l2_bad_line), "gpu_barrier_l2" ON_OFF_ALT, {0}},
    {AT(bind_cache_bad_line), "gpu_bind_cache" OFF_ON_ALT, {0}},
    {AT(gs_fold_bad_line), "gpu_gs_fold" OFF_ON_ALT, {0}},
    {AT(lock_spin_bad_line), "lock_spin" OFF_ON_ALT, {0}},
    {AT(nvn_command_ask_bad_line),
     "nvn_command_ask must be driver, remember, spill or alternate",
     {0}},
    {AT(swapchain_images_bad_line), "gpu_swapchain_images must be game, 2, 3 or 4", {0}},
    {AT(present_pacing_bad_line), "present_pacing must be off or on", {0}},
    {AT(nvn_command_min_bad_line),
     "nvn_command_min must be 512, 1024, 2048, 4096, 8192 or 16384",
     {0}},
    {AT(clear_skip_bad_line), "gpu_clear_skip" ON_OFF_ALT, {0}},
    {AT(async_submit_bad_line), "gpu_async_submit" ON_OFF, {0}},
    {AT(frame_ahead_bad_line), "gpu_frame_ahead" OFF_ON_ALT, {0}},
    {AT(sync_ahead_bad_line), "gpu_sync_ahead" OFF_ON_ALT, {0}},
    {AT(render_cond_bad_line), "gpu_render_condition" ON_OFF_ALT, {0}},
    {AT(tiled_cache_bad_line), "gpu_tiled_cache" OFF_ON_ALT, {0}},
    {AT(cached_pools_bad_line), "gpu_cached_pools" POOL_KIND, {0}},
    {AT(uncached_pools_bad_line), "gpu_uncached_pools" POOL_KIND, {0}},
    {AT(shader_swap_bad_line),
     "shader_swap must be '[@<option>] <key> <key> [note]' (an option "
     "declared above, two different keys of 16 hex digits, at most %u lines)",
     {O2N_SHADER_SWAP_MAX}},
    {AT(shader_depth_off_bad_line),
     "shader_depth_off must be '[@<option>] <key> [note]' (an option "
     "declared above, a key of 16 hex digits no line above names, at most %u lines)",
     {O2N_SHADER_DEPTH_OFF_MAX}},
    {AT(timestamps_bad_line), "gpu_timestamps must be ns or raw", {0}},
    {AT(dither_bad_line), "gpu_ordered_dither must be keep or flat", {0}},
    {AT(bisect_bad_line),
     "gpu_bisect takes 16-digit shader keys (256 in all), gpu_bisect_ms a "
     "phase length of 100-60000 ms",
     {0}},
    {AT(marks_bad_line), "gpu_marks" ON_OFF, {0}},
    {AT(readback_bad_line), "gpu_readback" ON_OFF, {0}},
    {AT(passthrough_test_bad_line), "gpu_passthrough_test" ON_OFF, {0}},
    {AT(zalias_probe_bad_line), "zalias_probe" ON_OFF, {0}},
    {AT(present_wait_bad_line), "gpu_present_wait must be service or game", {0}},
    {AT(events_bad_line),
     "online_events must be on or off; event must be '<YYYY-MM-DD> "
     "<YYYY-MM-DD> <label>' (at most %u, the label under %u characters)",
     {O2N_EVENT_MAX, O2N_EVENT_LABEL_MAX}},
    {AT(fourth_core_bad_line), "fourth_core must be off, on or service", {0}},
    {AT(serialize_bad_line),
     "gpu_serialize must be off, lists, calls, queues, kick or own",
     {0}},
    {AT(zcull_bad_line), "gpu_zcull must be all, main or off", {0}},
    {AT(target_barrier_bad_line), "gpu_target_barrier" ON_OFF_ALT, {0}},
    {AT(l2_wait_bad_line), "gpu_l2_wait must be off, barriers or lists", {0}},
    {AT(list_split_bad_line), "gpu_list_split" ON_OFF, {0}},
    {AT(dry_fence_bad_line), "gpu_dry_fence" ON_OFF, {0}},
    {AT(replay_rare_bad_line), "gpu_replay_rare" ON_OFF, {0}},
    {AT(kick_split_bad_line), "gpu_kick_split" ON_OFF, {0}},
    {AT(skip_bad_line), "gpu_skip takes 16-digit shader keys (64 in all)", {0}},
    {AT(stall_samples_bad_line),
     "stall_samples must be two whole seconds, 5 <= first < second <= "
     "3600",
     {0}},
    {AT(caller_prio_bad_line), "caller_priority must be current or own", {0}},
    {AT(stall_dump_bad_line),
     "stall_dump must be '<module>+0x<offset> x<19..28><steps>:0x<size>' "
     "(include/o2n/peek.h), at most %u lines",
     {O2N_PEEK_MAX}},
};

#undef AT

static uint32_t faulty_line(const O2nGameInfo *gi, const Fault *f)
{
    uint32_t line;
    memcpy(&line, (const char *)gi + f->line, sizeof(line));
    return line;
}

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
                         O2N_GAME_INFO_NAME, gi->patch_bad_line, gi->patch_bad, O2N_PATCH_MAX);
    }
    for (size_t k = 0; k < O2N_ARRAY_SIZE(k_faults); k++) {
        const Fault *f = &k_faults[k];
        const uint32_t line = faulty_line(gi, f), *n = f->number;
        if (line) {
            char must[640];
            snprintf(must, sizeof(must), f->must, n[0], n[1], n[2], n[3], n[4]);
            return boot_fail("%s line %u: %s", O2N_GAME_INFO_NAME, line, must);
        }
    }
    if (gi->gone_line) {
        const char *why = "";
        const char *key = o2n_config_gone(gi->gone_key, &why);
        return boot_fail("%s line %u: %s is gone: %s; remove the line from the profile and "
                         "upload it again",
                         O2N_GAME_INFO_NAME, gi->gone_line, key, why);
    }
    const int clash = o2n_code_clash(&gi->code, gi->patch, gi->patch_count);
    if (clash >= 0) {
        return boot_fail("%s: patch cave+0x%x: a code line sets that word too",
                         O2N_GAME_INFO_NAME, gi->patch[clash].offset);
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
        O2N_INFO("%u profile patch(es) in %s", gi->patch_count, O2N_GAME_INFO_NAME);
    }
    for (uint32_t k = 0; k < gi->option_count; k++) {
        uint32_t patches = 0;
        bool chosen;
        const bool on = o2n_option_on(gi, g_boot.cfg, k, &chosen);
        for (uint32_t i = 0; i < gi->patch_count; i++) {
            patches += gi->patch[i].option == k + 1;
        }
        O2N_INFO("option %s: %s (%s), %u patch(es): %s", gi->option[k].name, on ? "on" : "off",
                 chosen ? "settings" : "default", patches, gi->option[k].label);
    }
}
