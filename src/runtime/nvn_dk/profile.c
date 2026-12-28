/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- what the boot hands over (o2n/nvn_profile.h) ----------------------------
 *
 * Once, before the game has a device. Here each part gets the options that it
 * reads all the time. Those with an "alternate" begin as `off` says, and
 * fp_alternate turns them over. */

static void profile_memory(const O2nNvnProfile *p)
{
    const O2nGameInfo *const gi = p->game;
    g_map_headroom_mib = gi->map_headroom_mib;
    g_map_quick = gi->map_quick;
    g_premap_on = p->premap;
    g_discard_pool = gi->nvn_discard_pool;
    g_pools_through_l2 = gi->uncached_pools == O2N_CACHED_POOLS_CACHED;
    /* Needs the heap as aliases: there every chunk taken passes zram.c's look
       at the GPU's blocks. */
    g_gpu_pools_on = gi->zram_pools && gi->lazy_alias;
    if (gi->shader_prefetch_mib) {
        g_pf_ents = PF_ENTS_MAX;
        g_pf_bytes = gi->shader_prefetch_mib << 20;
    }
}

static void profile_replay(const O2nGameInfo *gi)
{
    g_replay_off = (__typeof__(g_replay_off)){.split = gi->list_split_off,
                                              .dry_fence = gi->dry_fence_off,
                                              .shortcut = gi->replay_rare_off};
    g_rc.mode = gi->render_cond;
    g_serial.mode = gi->serialize;
    g_l2_wait = gi->l2_wait;
    g_kick_split = gi->kick_split_on;
    g_ts.mode = gi->timestamps;
    g_target_barrier = alt_option(gi->target_barrier, O2N_TARGET_BARRIER_OFF);
    g_barrier_l2 = alt_option(gi->barrier_l2, O2N_BARRIER_L2_OFF);
    g_cs.option = alt_option(gi->clear_skip, O2N_CLEAR_SKIP_OFF);
    cs_drop();
}

/* What finds faults: gpu_bisect, gpu_skip, gpu_marks, gpu_readback. */
static void profile_aids(const O2nGameInfo *gi)
{
    g_skip_n = gi->skip_n;
    g_mk_want = gi->marks;
    g_diag.readback = gi->readback;
    g_bisect_n = gi->bisect_n;
    if (g_bisect_n) {
        g_bisect_phases = o2n_bisect_phases(g_bisect_n);
        g_bisect_ms = gi->bisect_ms ? gi->bisect_ms : 2000;
    }
}

void o2n_nvn_use_profile(const O2nNvnProfile *p)
{
    const O2nGameInfo *const gi = p->game;
    g_profile = p;
    nvn_use_profile(p);
    profile_memory(p);
    profile_replay(gi);
    profile_aids(gi);
    g_max_aniso = p->max_anisotropy;
    g_surface_bias = p->surface_bias;
    g_frame_gen_on = p->frame_gen;
    g_fg_turns.mode = gi->fg_turns;
    g_fg_turns.now = gi->fg_turns == O2N_FG_TURNS_ALTERNATE ? O2N_FG_TURNS_OFF : gi->fg_turns;
    g_pic_timing = gi->picture_timing;
    /* Of these two "alternate" begins with off. */
    g_sa.mode = gi->sync_ahead;
    g_sa.on = gi->sync_ahead == O2N_SYNC_AHEAD_ON;
    g_fa.mode = gi->frame_ahead;
    __atomic_store_n(&g_nvn_fa.on, gi->frame_ahead == O2N_FRAME_AHEAD_ON, __ATOMIC_RELAXED);
    /* From here on queue work goes through the post thread. */
    __atomic_store_n(&g_nvn_post.on, !gi->async_submit_off, __ATOMIC_RELEASE);
}
