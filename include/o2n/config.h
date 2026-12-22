/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/patch.h"
#include "o2n/peek.h"
#include "o2n/pgate.h"
#include "o2n/sdroot.h"

#define O2N_PATH_MAX 512
#define O2N_NAME_MAX 128
#define O2N_ROMFS_HIDE_MAX 16
#define O2N_ROMFS_HIDE_LEN 160
#define O2N_GAME_LOG_MAX 4
#define O2N_PROBE_MAX 8
#define O2N_PROBE_SLOTS (O2N_PROBE_MAX + 3)
#define O2N_OPTION_MAX 48
#define O2N_OPTION_NAME_MAX 16
#define O2N_OPTION_LABEL_MAX 64
#define O2N_OPTION_NOTE_MAX 96
#define O2N_EVENT_MAX 32
#define O2N_EVENT_LABEL_MAX 48

#define O2N_SD_ROOT o2n_sd_root()
#define O2N_GAMES_DIR o2n_sd_games_dir()
#define O2N_LOG_DIR o2n_sd_log_dir()
#define O2N_GAME_LOG_DIR "logs"
#define O2N_DRAWDUMP_NAME "drawdump.txt"
#define O2N_MODULE_DIR "modules"
#define O2N_CSTEST_DIR o2n_sd_cstest_dir()
#define O2N_DRAWDUMP_FILE o2n_sd_drawdump_file()
#define O2N_SETTINGS_NAME "settings.ini"
#define O2N_GAME_INFO_NAME "game.ini"
#define O2N_WARM_NAME "shaders-warm.txt"

#define O2N_CONFIG_VERSION 3
#define O2N_RETRY_STOP_DEFAULT 0
#define O2N_RETRY_STOP_MAX 100000
#define O2N_FPS_LIMIT_MIN 20u
#define O2N_FPS_LIMIT_MAX 60u
#define O2N_TEXTURE_SIZE_COUNT 5u
#define O2N_VIDEO_CAPTURE_BYTES 0x6000000ull
#define O2N_LAZY_HEAP_MIB_DEFAULT 9728u
#define O2N_LAZY_HEAP_MIB_MIN 512u
#define O2N_LAZY_HEAP_MIB_MAX 30720u
#define O2N_LAZY_CHUNK_KIB_DEFAULT 64u
#define O2N_SCENE_SITE_MAX 128
#define O2N_PATCH_USE_MAX (O2N_PATCH_MAX + O2N_SCENE_SITE_MAX)
#define O2N_OUTPUT_WIDTH 1280u
#define O2N_OUTPUT_HEIGHT 720u
#define O2N_OUTPUT_DOCKED_WIDTH 1920u
#define O2N_OUTPUT_DOCKED_HEIGHT 1080u
#define O2N_SCENE_RANK_MAX 32
#define O2N_RENDER_SIZE_MAX 12
#define O2N_SHADER_SWAP_MAX 128
#define O2N_SHADER_DEPTH_OFF_MAX 64

typedef enum {
    O2N_TRACE_OFF = 0,
    O2N_TRACE_FIRST = 1,
    O2N_TRACE_ALL = 2
} O2nTraceMode;

typedef enum {
    O2N_STOP_SELFTEST = 0,
    O2N_STOP_MAP = 1,
    O2N_STOP_RUN = 2
} O2nBootStop;

typedef enum {
    O2N_MEMORY_LAZY = 0,
    O2N_MEMORY_REAL = 1
} O2nMemoryMode;

typedef enum {
    O2N_CLOCKS_RETAIL = 0,
    O2N_CLOCKS_MEMORY_1600,
    O2N_CLOCKS_SYSTEM
} O2nHandheldClocks;

enum {
    O2N_SCENE_FIXED = 0,
    O2N_SCENE_HANDHELD = 1,
    O2N_SCENE_DOCKED = 2,
    O2N_SCENE_DYN = 3,
    O2N_SCENE_FPS = 4,
    O2N_SCENE_FLOOR = 5,
    O2N_SCENE_LIVE = 6,
    O2N_SCENE_INTERVAL = 7
};

enum {
    O2N_BARRIER_L2_OFF = 0,
    O2N_BARRIER_L2_ON = 1,
    O2N_BARRIER_L2_ALTERNATE = 2
};

enum {
    O2N_BIND_CACHE_OFF = 0,
    O2N_BIND_CACHE_ON = 1,
    O2N_BIND_CACHE_ALTERNATE = 2
};

enum {
    O2N_GS_FOLD_OFF = 0,
    O2N_GS_FOLD_ON = 1,
    O2N_GS_FOLD_ALTERNATE = 2
};

enum {
    O2N_LOCK_SPIN_OFF = 0,
    O2N_LOCK_SPIN_ON = 1,
    O2N_LOCK_SPIN_ALTERNATE = 2
};

enum {
    O2N_NVN_ASK_DRIVER = 0,
    O2N_NVN_ASK_REMEMBER = 1,
    O2N_NVN_ASK_SPILL = 2,
    O2N_NVN_ASK_ALTERNATE = 3
};

enum {
    O2N_TILED_CACHE_OFF = 0,
    O2N_TILED_CACHE_ON = 1,
    O2N_TILED_CACHE_ALTERNATE = 2
};

enum {
    O2N_CLEAR_SKIP_ON = 0,
    O2N_CLEAR_SKIP_OFF = 1,
    O2N_CLEAR_SKIP_ALTERNATE = 2
};

enum {
    O2N_TARGET_BARRIER_ON = 0,
    O2N_TARGET_BARRIER_OFF = 1,
    O2N_TARGET_BARRIER_ALTERNATE = 2
};

enum {
    O2N_SYNC_AHEAD_OFF = 0,
    O2N_SYNC_AHEAD_ON = 1,
    O2N_SYNC_AHEAD_ALTERNATE = 2
};

enum {
    O2N_FRAME_AHEAD_OFF = 0,
    O2N_FRAME_AHEAD_ON = 1,
    O2N_FRAME_AHEAD_ALTERNATE = 2
};

enum {
    O2N_RENDER_COND_ON = 0,
    O2N_RENDER_COND_OFF = 1,
    O2N_RENDER_COND_ALTERNATE = 2
};

enum {
    O2N_CACHED_POOLS_UNCACHED = 0,
    O2N_CACHED_POOLS_CACHED = 1
};

enum {
    O2N_DITHER_KEEP = 0,
    O2N_DITHER_FLAT = 1
};

enum {
    O2N_TS_NS = 0,
    O2N_TS_RAW = 1
};

extern const uint32_t o2n_texture_sizes[O2N_TEXTURE_SIZE_COUNT];

/* loading_screen (o2n/loading.h) */
enum { O2N_LOADING_LIGHT, O2N_LOADING_DARK, O2N_LOADING_OFF, O2N_LOADING_CHOICES };
extern const char *const o2n_loading_names[O2N_LOADING_CHOICES];

typedef struct {
    int version;
    int log_level;
    O2nTraceMode svc_trace;
    O2nTraceMode ipc_trace;
    O2nBootStop boot_stop;
    uint32_t retry_stop;
    bool overlay;
    bool video_capture;
    bool system_language;
    uint32_t loading_screen; /* O2N_LOADING_* */
    uint32_t fps_limit;
    uint16_t render_w, render_h;
    bool render_set;
    char upscaling[O2N_OPTION_NAME_MAX];
    bool upscaling_set;
    bool dynamic;
    bool dynamic_set;
    uint16_t floor_w, floor_h;
    bool floor_set;
    uint32_t texture_size;
    bool texture_size_set;
    bool ram_compression;
    bool ram_compression_set;
    bool romfs_read_ahead;
    bool gpu_pool_premap;
    bool frame_gen;
    uint32_t fourth_core;
    bool fourth_core_set;
    bool online_events;
    bool online_events_set;
    uint32_t clock_date;
    char cloud_host[64];
    uint16_t cloud_time_port;
    uint32_t docked_output;
    bool diagnostics;
    bool draw_timing;
    uint8_t gpu_timing;
    bool draw_dump_sticks;
    char option_name[O2N_OPTION_MAX][O2N_OPTION_NAME_MAX];
    bool option_on[O2N_OPTION_MAX];
    uint32_t option_count;
} O2nConfig;

typedef struct {
    bool enabled;
    char url[192];
} O2nUpdateConfig;

typedef struct {
    char name[O2N_OPTION_NAME_MAX];
    char label[O2N_OPTION_LABEL_MAX];
    bool default_on;
    char note[O2N_OPTION_NOTE_MAX];
} O2nOption;

typedef struct {
    O2nPatch site;
    uint8_t mode;
    uint8_t height;
    uint8_t as_float;
    uint8_t rank;
    uint8_t ranks;
    uint8_t half;
} O2nSceneSite;

typedef struct {
    bool on;
    uint16_t rw, rh;
    uint16_t pw, ph;
    uint16_t fw, fh;
    bool upscaler;
    uint16_t cap;
    uint16_t steps;
    uint16_t fps;
    uint8_t aim;
    float fps_budget;
    bool dyn;
} O2nSceneChoice;

typedef struct {
    uint16_t w, h;
} O2nSize;

typedef struct {
    uint64_t from, to;
    uint8_t option;
} O2nShaderSwap;

typedef struct {
    uint64_t key;
    uint8_t option;
} O2nShaderDepthOff;

typedef struct {
    uint64_t title_id;
    char name[O2N_NAME_MAX];
    O2nOption option[O2N_OPTION_MAX];
    uint32_t option_count;
    uint32_t option_bad_line;
    O2nPatch patch[O2N_PATCH_MAX];
    uint32_t patch_count;
    uint32_t patch_bad;
    uint32_t patch_bad_line;
    O2nCode code;
    uint32_t code_bad_line;
    O2nSceneSite scene_site[O2N_SCENE_SITE_MAX];
    uint32_t scene_site_count;
    uint16_t scene_step_w, scene_step_h;
    uint8_t scene_aim;
    uint32_t scene_bad_line;
    uint32_t size_old_line;
    O2nMemoryMode memory;
    uint32_t lazy_heap_mib;
    uint32_t lazy_chunk_kib;
    bool lazy_alias;
    bool zram_pools;
    uint32_t map_headroom_mib;
    bool map_quick;
    bool zram_hot_backoff;
    uint32_t shader_prefetch_mib;
    uint32_t reclaim_urgent_below_mib;
    bool memory_wait_wake;
    uint32_t gone_line;
    uint32_t gone_key;
    uint32_t mem_bad_line;
    O2nHandheldClocks handheld_clocks;
    uint32_t clocks_bad_line;
    char romfs_hide[O2N_ROMFS_HIDE_MAX][O2N_ROMFS_HIDE_LEN];
    uint32_t romfs_hide_count;
    uint32_t romfs_hide_bad_line;
    char language[8];
    uint32_t language_bad_line;
    O2nPeek stall_dump[O2N_PEEK_MAX];
    uint32_t stall_dump_count;
    uint32_t stall_dump_bad_line;
    uint32_t stall_sample_s[2];
    uint32_t stall_samples_bad_line;
    uint32_t nvn_discard_pool;
    uint32_t nvn_discard_bad_line;
    uint32_t barrier_l2;
    uint32_t barrier_l2_bad_line;
    uint32_t bind_cache;
    uint32_t bind_cache_bad_line;
    uint32_t gs_fold;
    uint32_t gs_fold_bad_line;
    uint32_t lock_spin;
    uint32_t lock_spin_bad_line;
    uint32_t nvn_command_ask;
    uint32_t nvn_command_ask_bad_line;
    uint32_t nvn_command_min;
    uint32_t nvn_command_min_bad_line;
    bool present_pacing;
    uint32_t present_pacing_bad_line;
    uint32_t swapchain_images;
    uint32_t swapchain_images_bad_line;
    uint32_t clear_skip;
    uint32_t clear_skip_bad_line;
    uint32_t async_submit_off;
    uint32_t async_submit_bad_line;
    uint32_t sync_ahead;
    uint32_t sync_ahead_bad_line;
    uint32_t frame_ahead;
    uint32_t frame_ahead_bad_line;
    uint32_t render_cond;
    uint32_t render_cond_bad_line;
    uint32_t tiled_cache;
    uint32_t tiled_cache_bad_line;
    uint32_t cached_pools;
    uint32_t cached_pools_bad_line;
    uint32_t uncached_pools;
    uint32_t uncached_pools_bad_line;
    uint32_t max_aniso;
    uint32_t max_aniso_bad_line;
    uint8_t max_aniso_opt[O2N_OPTION_MAX];
    uint32_t texture_size;
    uint32_t texture_size_bad_line;
    bool ram_compression;
    uint16_t render_w, render_h;
    uint32_t render_bad_line;
    uint16_t floor_w, floor_h;
    uint32_t floor_bad_line;
    bool dynamic_off;
    uint32_t dynamic_bad_line;
    uint32_t dither;
    uint32_t dither_bad_line;
    uint32_t timestamps;
    uint32_t timestamps_bad_line;
    uint64_t bisect[256];
    uint32_t bisect_n;
    uint32_t bisect_ms;
    uint32_t bisect_bad_line;
    uint64_t skip[64];
    uint32_t skip_n;
    uint32_t skip_bad_line;
    uint32_t marks;
    uint32_t marks_bad_line;
    uint32_t fourth_core;
    uint32_t fourth_core_bad_line;
    uint32_t vibration_gain;
    uint64_t local_comm_id;
    bool online_events;
    uint32_t event_start[O2N_EVENT_MAX];
    uint32_t event_end[O2N_EVENT_MAX];
    char event_label[O2N_EVENT_MAX][O2N_EVENT_LABEL_MAX];
    uint32_t event_count;
    uint32_t events_bad_line;
    uint32_t readback;
    uint32_t readback_bad_line;
    uint32_t passthrough_test;
    uint32_t passthrough_test_bad_line;
    uint32_t zalias_probe;
    uint32_t zalias_probe_bad_line;
    uint32_t present_wait;
    uint32_t present_wait_bad_line;
    uint32_t serialize;
    uint32_t serialize_bad_line;
    uint32_t zcull;
    uint32_t zcull_bad_line;
    uint32_t target_barrier;
    uint32_t target_barrier_bad_line;
    uint32_t l2_wait;
    uint32_t l2_wait_bad_line;
    uint32_t list_split_off;
    uint32_t list_split_bad_line;
    uint32_t kick_split_on;
    uint32_t kick_split_bad_line;
    uint32_t dry_fence_off;
    uint32_t dry_fence_bad_line;
    uint32_t replay_rare_off;
    uint32_t replay_rare_bad_line;
    O2nPatch game_log[O2N_GAME_LOG_MAX];
    uint32_t game_log_count;
    uint32_t game_log_bad_line;
    O2nPatch probe[O2N_PROBE_SLOTS];
    uint32_t probe_count;
    uint32_t probe_bad_line;
    O2nPatch present_gate;
    uint8_t present_gate_reg, present_gate_kmax;
    bool has_present_gate;
    uint32_t present_gate_bad_line;
    uint64_t present_gate_keep[O2N_PGATE_KEEP_MAX];
    uint32_t present_gate_keep_n;
    uint32_t present_gate_keep_bad_line;
    O2nPatch frame_steps;
    uint8_t frame_steps_reg, frame_steps_kmax;
    bool has_frame_steps;
    uint32_t frame_steps_bad_line;
    O2nPatch scene_gpu_time;
    uint8_t scene_gpu_time_reg;
    bool has_scene_gpu_time;
    uint32_t scene_gpu_time_bad_line;
    uint16_t scene_gpu_over, scene_gpu_under, scene_gpu_hold;
    uint8_t scene_gpu_over_n, scene_gpu_under_n;
    O2nPeekCond probe_if[O2N_PROBE_MAX];
    uint32_t probe_if_count;
    uint32_t probe_if_bad_line;
    O2nPeek probe_values[O2N_PROBE_MAX];
    uint32_t probe_values_count;
    uint32_t probe_values_bad_line;
    O2nShaderSwap shader_swap[O2N_SHADER_SWAP_MAX];
    uint32_t shader_swap_count;
    uint32_t shader_swap_bad_line;
    O2nShaderDepthOff shader_depth_off[O2N_SHADER_DEPTH_OFF_MAX];
    uint32_t shader_depth_off_count;
    uint32_t shader_depth_off_bad_line;
    char upscale_group[O2N_OPTION_NAME_MAX];
    char upscale_plain[O2N_OPTION_NAME_MAX];
    bool scene_upscale;
    bool upscale_always;
    bool scene_fxaa;
    uint32_t scene_fxaa_opt;
    uint32_t scene_fxaa_bad_line;
    uint32_t caller_prio_own;
    uint32_t caller_prio_bad_line;
} O2nGameInfo;

bool o2n_parse_date(const char *v, uint32_t *out);
void o2n_update_load(O2nUpdateConfig *out, const char *path);
bool o2n_update_save(const O2nUpdateConfig *cfg, const char *path);
void o2n_config_defaults(O2nConfig *cfg);
bool o2n_config_load(O2nConfig *cfg, const char *path);
bool o2n_config_save(const O2nConfig *cfg, const char *path);
bool o2n_config_set_option(O2nConfig *cfg, const char *name, bool on);
bool o2n_game_info_load(O2nGameInfo *gi, const char *path);
bool o2n_option_on(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k, bool *chosen);
size_t o2n_option_group_len(const char *name);
bool o2n_option_same_group(const char *a, const char *b);
uint32_t o2n_render_sizes(const O2nGameInfo *gi, O2nSize *out, uint32_t cap);
uint32_t o2n_render_size_index(const O2nGameInfo *gi, uint32_t w, uint32_t h);
int o2n_upscaling_member(const O2nGameInfo *gi, const O2nConfig *cfg);
uint32_t o2n_present_upscale(const O2nGameInfo *gi, const O2nConfig *cfg);
uint32_t o2n_scene_upscale(const O2nGameInfo *gi, const O2nConfig *cfg);
bool o2n_scene_fxaa(const O2nGameInfo *gi, const O2nConfig *cfg);
bool o2n_scene_dynamic(const O2nGameInfo *gi);
bool o2n_scene_live(const O2nGameInfo *gi);
bool o2n_scene_interval(const O2nGameInfo *gi);
void o2n_scene_set_live_addr(uint64_t addr);
bool o2n_scene_choice(const O2nGameInfo *gi, const O2nConfig *cfg, O2nSceneChoice *choice);
void o2n_config_game_defaults(O2nConfig *cfg, const O2nGameInfo *gi);
bool o2n_config_reset(O2nConfig *cfg, const O2nGameInfo *gi, const char *path);
const char *o2n_config_gone(uint32_t key, const char **why);
int o2n_scene_patches(const O2nGameInfo *gi, const O2nConfig *cfg,
                      O2nSceneChoice *choice, O2nPatch *out, uint32_t cap,
                      char *err, size_t errsz);
int o2n_patch_plan(const O2nGameInfo *gi, const O2nConfig *cfg,
                   O2nSceneChoice *choice, O2nPatch *out, uint32_t cap,
                   uint32_t *scene_words, char *err, size_t errsz);
const char *o2n_trace_name(O2nTraceMode m);
const char *o2n_stop_name(O2nBootStop s);
const char *o2n_level_name(int level);
