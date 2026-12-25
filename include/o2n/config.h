/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What one game is run with. Two files feed it: settings.ini holds the
   player's choices (O2nConfig), game.ini is the game's profile (O2nGameInfo).
   A line with a bad value leaves its number in a *_bad_line member so that the
   boot can report it. */

#pragma once

/* C library types */
#include <stdbool.h>
#include <stdint.h>

/* parts of a profile with a parser of their own */
#include "o2n/patch.h"  /* O2nPatch, O2nCode */
#include "o2n/peek.h"   /* O2nPeek, O2nPeekCond */
#include "o2n/pgate.h"  /* O2N_PGATE_KEEP_MAX */
#include "o2n/sdroot.h" /* the SD card folders */

/* ---- files and folders ---- */

#define O2N_SD_ROOT          o2n_sd_root()
#define O2N_GAMES_DIR        o2n_sd_games_dir()
#define O2N_LOG_DIR          o2n_sd_log_dir()
#define O2N_DRAWDUMP_FILE    o2n_sd_drawdump_file()
#define O2N_SETTINGS_NAME    "settings.ini"      /* the player's choices */
#define O2N_GAME_INFO_NAME   "game.ini"          /* the profile */
#define O2N_WARM_NAME        "shaders-warm.txt"  /* shader warm-up list */
#define O2N_GAME_LOG_DIR     "logs"              /* inside the game's folder */
#define O2N_MODULE_DIR       "modules"           /* inside the game's folder */
#define O2N_DRAWDUMP_NAME    "drawdump.txt"      /* inside the log folder */

/* ---- sizes of strings and lists ---- */

#define O2N_PATH_MAX             512
#define O2N_NAME_MAX             128  /* a game's name */
#define O2N_ROMFS_HIDE_MAX       16   /* romfs_hide lines */
#define O2N_ROMFS_HIDE_LEN       160  /* and the length of each path */
#define O2N_OPTION_MAX           48   /* option lines */
#define O2N_OPTION_NAME_MAX      16
#define O2N_OPTION_LABEL_MAX     64
#define O2N_OPTION_NOTE_MAX      96
#define O2N_EVENT_MAX            32   /* event lines */
#define O2N_EVENT_LABEL_MAX      48
#define O2N_GAME_LOG_MAX         4    /* game_log lines */
#define O2N_PROBE_MAX            8    /* probe lines of each sort */
#define O2N_PROBE_SLOTS          (O2N_PROBE_MAX + 3) /* probes and three spares */
#define O2N_SCENE_SITE_MAX       128  /* scene_size lines */
#define O2N_PATCH_USE_MAX        (O2N_PATCH_MAX + O2N_SCENE_SITE_MAX)
#define O2N_SCENE_RANK_MAX       32
#define O2N_RENDER_SIZE_MAX      12   /* render sizes offered */
#define O2N_SHADER_SWAP_MAX      128
#define O2N_SHADER_DEPTH_OFF_MAX 64

/* ---- ranges and defaults of values ---- */

#define O2N_CONFIG_VERSION          3
#define O2N_RETRY_STOP_DEFAULT      0      /* 0: never stop */
#define O2N_RETRY_STOP_MAX          100000
/* fps_limit takes "off" or a number in this range */
#define O2N_FPS_LIMIT_MIN           20u
#define O2N_FPS_LIMIT_MAX           60u
#define O2N_VIDEO_CAPTURE_BYTES     0x6000000ull /* held back for Capture */
#define O2N_LAZY_HEAP_MIB_DEFAULT   9728u
#define O2N_LAZY_HEAP_MIB_MIN       512u
#define O2N_LAZY_HEAP_MIB_MAX       30720u
#define O2N_LAZY_CHUNK_KIB_DEFAULT  64u
#define O2N_OUTPUT_WIDTH            1280u  /* the handheld picture */
#define O2N_OUTPUT_HEIGHT           720u
#define O2N_OUTPUT_DOCKED_WIDTH     1920u  /* docked_output = 1080 */
#define O2N_OUTPUT_DOCKED_HEIGHT    1080u

/* The sizes texture_size accepts beside "full". */
#define O2N_TEXTURE_SIZE_COUNT      5u
extern const uint32_t o2n_texture_sizes[O2N_TEXTURE_SIZE_COUNT];

/* ---- the words a key takes ---- */

/* svc_trace and ipc_trace */
typedef enum { O2N_TRACE_OFF = 0, O2N_TRACE_FIRST = 1, O2N_TRACE_ALL = 2 } O2nTraceMode;
/* boot_stop */
typedef enum { O2N_STOP_SELFTEST = 0, O2N_STOP_MAP = 1, O2N_STOP_RUN = 2 } O2nBootStop;
/* memory */
typedef enum { O2N_MEMORY_LAZY = 0, O2N_MEMORY_REAL = 1 } O2nMemoryMode;
/* handheld_clocks */
typedef enum { O2N_CLOCKS_RETAIL = 0, O2N_CLOCKS_MEMORY_1600, O2N_CLOCKS_SYSTEM } O2nHandheldClocks;

/* loading_screen, see o2n/loading.h */
enum { O2N_LOADING_LIGHT, O2N_LOADING_DARK, O2N_LOADING_DITTO, O2N_LOADING_OFF, O2N_LOADING_CHOICES };
extern const char *const o2n_loading_names[O2N_LOADING_CHOICES];

/* What a scene_size line writes. */
enum {
    O2N_SCENE_FIXED,    /* its own word, always */
    O2N_SCENE_HANDHELD, /* a size for handheld play */
    O2N_SCENE_DOCKED,   /* a size for docked play */
    O2N_SCENE_DYN,      /* used while dynamic resolution runs */
    O2N_SCENE_FPS,      /* the frame rate or its budget */
    O2N_SCENE_FLOOR,    /* half of the lowest size */
    O2N_SCENE_LIVE,     /* half of the live size's address */
    O2N_SCENE_INTERVAL  /* screen refreshes per frame */
};

/* GPU and timing switches: the values of the members of the same name. A
   value named ALTERNATE takes turns between the other two, to compare them. */
enum { O2N_BARRIER_L2_OFF, O2N_BARRIER_L2_ON, O2N_BARRIER_L2_ALTERNATE };
enum { O2N_BIND_CACHE_OFF, O2N_BIND_CACHE_ON, O2N_BIND_CACHE_ALTERNATE };
enum { O2N_GS_FOLD_OFF, O2N_GS_FOLD_ON, O2N_GS_FOLD_ALTERNATE };
enum { O2N_LOCK_SPIN_OFF, O2N_LOCK_SPIN_ON, O2N_LOCK_SPIN_ALTERNATE };
enum { O2N_TILED_CACHE_OFF, O2N_TILED_CACHE_ON, O2N_TILED_CACHE_ALTERNATE };
enum { O2N_SYNC_AHEAD_OFF, O2N_SYNC_AHEAD_ON, O2N_SYNC_AHEAD_ALTERNATE };
enum { O2N_FRAME_AHEAD_OFF, O2N_FRAME_AHEAD_ON, O2N_FRAME_AHEAD_ALTERNATE };
/* (these four default to "on", which is 0) */
enum { O2N_CLEAR_SKIP_ON, O2N_CLEAR_SKIP_OFF, O2N_CLEAR_SKIP_ALTERNATE };
enum { O2N_TARGET_BARRIER_ON, O2N_TARGET_BARRIER_OFF, O2N_TARGET_BARRIER_ALTERNATE };
enum { O2N_RENDER_COND_ON, O2N_RENDER_COND_OFF, O2N_RENDER_COND_ALTERNATE };

/* nvn_command_ask */
enum { O2N_NVN_ASK_DRIVER, O2N_NVN_ASK_REMEMBER, O2N_NVN_ASK_SPILL, O2N_NVN_ASK_ALTERNATE };
/* gpu_cached_pools and gpu_uncached_pools */
enum { O2N_CACHED_POOLS_UNCACHED, O2N_CACHED_POOLS_CACHED };
/* gpu_ordered_dither */
enum { O2N_DITHER_KEEP, O2N_DITHER_FLAT };
/* gpu_timestamps */
enum { O2N_TS_NS, O2N_TS_RAW };

/* ---- settings.ini ---- */

/* The *_set flags tell a player's choice from a key that is not in the file,
   where the profile decides. Each member is named after its key unless the
   comment says otherwise. */
typedef struct {
    int version;
    int log_level;                  /* -1 off, then error, info, debug, trace */
    O2nTraceMode svc_trace;         /* system calls written to the log */
    O2nTraceMode ipc_trace;         /* service requests written to the log */
    O2nBootStop boot_stop;          /* end the boot early, for testing */
    uint32_t retry_stop;            /* repeated failures that end the game */
    bool overlay;                   /* status strip over the picture */
    bool video_capture;             /* keep memory for Capture recording */
    bool system_language;           /* tell the game the console's language */
    uint32_t loading_screen; /* O2N_LOADING_* */
    uint32_t fps_limit;
    uint16_t render_w, render_h;    /* render = <width>x<height> */
    bool render_set;
    char upscaling[O2N_OPTION_NAME_MAX]; /* empty: none */
    bool upscaling_set;
    bool dynamic;                   /* dynamic resolution */
    bool dynamic_set;
    uint16_t floor_w, floor_h;      /* dynamic_floor */
    bool floor_set;
    uint32_t texture_size;          /* longest texture side kept, 0 = full */
    bool texture_size_set;
    bool ram_compression;           /* keep idle memory compressed */
    bool ram_compression_set;
    bool romfs_read_ahead;
    bool gpu_pool_premap;
    bool frame_gen;
    uint32_t fourth_core;           /* off, on, service */
    bool fourth_core_set;
    bool online_events;
    bool online_events_set;
    uint32_t clock_date;            /* date told to the game, 0 = real */
    char cloud_host[64];
    uint16_t cloud_time_port;
    uint32_t docked_output;         /* 720 or 1080 */
    bool diagnostics;               /* dumps and captures on fixed frames */
    bool draw_timing;
    uint8_t gpu_timing;             /* 0 auto, 1 on, 2 off */
    bool draw_dump_sticks;          /* sticks start a draw dump */
    char option_name[O2N_OPTION_MAX][O2N_OPTION_NAME_MAX]; /* option lines */
    bool option_on[O2N_OPTION_MAX]; /* on or off, by the same index */
    uint32_t option_count;          /* option lines read */
} O2nConfig;

/* Where updates of the program come from. */
typedef struct {
    bool enabled;
    char url[192];
} O2nUpdateConfig;

/* ---- game.ini ---- */

/* option = <name> <on|off> <label>, and a note = line for it */
typedef struct {
    char name[O2N_OPTION_NAME_MAX];   /* "group:value" shares one row */
    char label[O2N_OPTION_LABEL_MAX]; /* shown in the settings app */
    bool default_on;
    char note[O2N_OPTION_NOTE_MAX];   /* help under the label */
} O2nOption;

/* One scene_size line: an instruction or word that follows the render size. */
typedef struct {
    O2nPatch site;    /* where, and the word to fill in */
    uint8_t mode;     /* O2N_SCENE_* */
    uint8_t height;   /* 1: takes the height, not the width */
    uint8_t as_float; /* the value goes in as a float */
    uint8_t rank;     /* which of several targets */
    uint8_t ranks;    /* and out of how many */
    uint8_t half;     /* 1: the upper half of the value */
} O2nSceneSite;

/* The sizes that follow from a profile and the player's settings. */
typedef struct {
    bool on;            /* the profile has scene_size lines */
    uint16_t rw, rh;    /* the 3D scene */
    uint16_t pw, ph;    /* the picture it is scaled to */
    uint16_t fw, fh;    /* the floor of dynamic resolution */
    bool upscaler;      /* an upscaler is picked */
    uint16_t cap;       /* size_step steps from scene to picture */
    uint16_t steps;     /* size_step steps from floor to picture */
    uint16_t fps;       /* the frame limit */
    uint8_t aim;        /* share of a frame to fill, percent */
    float fps_budget;   /* fps over that share */
    bool dyn;           /* dynamic resolution runs */
} O2nSceneChoice;

typedef struct {
    uint16_t w, h;      /* pixels */
} O2nSize;

/* shader_swap: the shader with key `from` is drawn with `to` */
typedef struct {
    uint64_t from, to;  /* shader keys */
    uint8_t option;     /* 0: always, else option index + 1 */
} O2nShaderSwap;

/* shader_depth_off */
typedef struct {
    uint64_t key;
    uint8_t option;     /* as above */
} O2nShaderDepthOff;

typedef struct {
    /* the title and its options */
    uint64_t title_id;                   /* 0 rejects the profile */
    char name[O2N_NAME_MAX];
    O2nOption option[O2N_OPTION_MAX];
    uint32_t option_count;               /* entries of option[] */
    uint32_t option_bad_line;            /* also upscale and flag lines */

    /* changes to the game's code */
    O2nPatch patch[O2N_PATCH_MAX];       /* patch = lines */
    uint32_t patch_count;                /* entries of patch[] */
    uint32_t patch_bad;                  /* patch lines refused */
    uint32_t patch_bad_line;             /* the first of them */
    O2nCode code;                        /* code = lines */
    uint32_t code_bad_line;              /* first bad code line */

    /* the scene's size */
    O2nSceneSite scene_site[O2N_SCENE_SITE_MAX];
    uint32_t scene_site_count;           /* entries of scene_site[] */
    uint16_t scene_step_w, scene_step_h; /* size_step */
    uint8_t scene_aim;                   /* 50 to 100, 0 = unset */
    uint32_t scene_bad_line;             /* any of the three keys */
    uint32_t size_old_line;              /* the retired size = key */

    /* memory */
    O2nMemoryMode memory;                /* how the heap is backed */
    uint32_t lazy_heap_mib;              /* size of the lazy heap */
    uint32_t lazy_chunk_kib;             /* committed at a time */
    bool lazy_alias;                     /* default on */
    bool zram_pools;                     /* default on */
    uint32_t map_headroom_mib;           /* gpu_map_headroom_mib */
    bool map_quick;                      /* gpu_map_quick */
    bool zram_hot_backoff;               /* zram_hot_backoff */
    uint32_t shader_prefetch_mib;        /* shaders read ahead */
    uint32_t reclaim_urgent_below_mib;   /* reclaim faster below this */
    bool memory_wait_wake;               /* memory_wait_wake */
    uint32_t gone_line;                  /* first line with a retired key */
    uint32_t gone_key;                   /* for o2n_config_gone() */
    uint32_t mem_bad_line;               /* any key of this group */

    O2nHandheldClocks handheld_clocks;   /* clocks in handheld play */
    uint32_t clocks_bad_line;

    /* files and language */
    char romfs_hide[O2N_ROMFS_HIDE_MAX][O2N_ROMFS_HIDE_LEN]; /* paths */
    uint32_t romfs_hide_count;           /* entries of romfs_hide[] */
    uint32_t romfs_hide_bad_line;
    char language[8];                    /* language code for the game */
    uint32_t language_bad_line;

    /* stall reports */
    O2nPeek stall_dump[O2N_PEEK_MAX];    /* memory to print */
    uint32_t stall_dump_count;           /* stall_dump lines */
    uint32_t stall_dump_bad_line;
    uint32_t stall_sample_s[2];          /* stall_samples, two times in s */
    uint32_t stall_samples_bad_line;

    /* GPU and timing switches, each with its bad line */
    uint32_t nvn_discard_pool;           /* 1 to 7 */
    uint32_t nvn_discard_bad_line;
    uint32_t barrier_l2;                 /* gpu_barrier_l2 */
    uint32_t barrier_l2_bad_line;
    uint32_t bind_cache;                 /* gpu_bind_cache */
    uint32_t bind_cache_bad_line;
    uint32_t gs_fold;                    /* gpu_gs_fold, default on */
    uint32_t gs_fold_bad_line;
    uint32_t lock_spin;                  /* lock_spin */
    uint32_t lock_spin_bad_line;
    uint32_t nvn_command_ask;            /* O2N_NVN_ASK_* */
    uint32_t nvn_command_ask_bad_line;
    uint32_t nvn_command_min;            /* bytes, a power of two */
    uint32_t nvn_command_min_bad_line;
    bool present_pacing;                 /* start frames later */
    uint32_t present_pacing_bad_line;
    uint32_t swapchain_images;           /* 2 to 4, 0 = the game's */
    uint32_t swapchain_images_bad_line;
    uint32_t clear_skip;                 /* gpu_clear_skip */
    uint32_t clear_skip_bad_line;
    uint32_t async_submit_off;           /* gpu_async_submit */
    uint32_t async_submit_bad_line;
    uint32_t sync_ahead;                 /* gpu_sync_ahead */
    uint32_t sync_ahead_bad_line;
    uint32_t frame_ahead;                /* gpu_frame_ahead */
    uint32_t frame_ahead_bad_line;
    uint32_t render_cond;                /* gpu_render_condition */
    uint32_t render_cond_bad_line;
    uint32_t tiled_cache;                /* gpu_tiled_cache */
    uint32_t tiled_cache_bad_line;
    uint32_t cached_pools;               /* gpu_cached_pools */
    uint32_t cached_pools_bad_line;
    uint32_t uncached_pools;             /* gpu_uncached_pools */
    uint32_t uncached_pools_bad_line;
    uint32_t max_aniso;                  /* gpu_max_anisotropy, 0 = unset */
    uint32_t max_aniso_bad_line;
    uint8_t max_aniso_opt[O2N_OPTION_MAX]; /* the same, per option */
    uint32_t texture_size;               /* the profile's default */
    uint32_t texture_size_bad_line;
    bool ram_compression;                /* the profile's default */
    uint16_t render_w, render_h;         /* default render size */
    uint32_t render_bad_line;
    uint16_t floor_w, floor_h;           /* default dynamic floor */
    uint32_t floor_bad_line;
    bool dynamic_off;                    /* dynamic = off */
    uint32_t dynamic_bad_line;
    uint32_t dither;                     /* O2N_DITHER_* */
    uint32_t dither_bad_line;
    uint32_t timestamps;                 /* O2N_TS_* */
    uint32_t timestamps_bad_line;
    uint64_t bisect[256];                /* gpu_bisect shader keys */
    uint32_t bisect_n;                   /* how many */
    uint32_t bisect_ms;                  /* gpu_bisect_ms */
    uint32_t bisect_bad_line;
    uint64_t skip[64];                   /* gpu_skip shader keys */
    uint32_t skip_n;                     /* how many */
    uint32_t skip_bad_line;
    uint32_t marks;                      /* gpu_marks */
    uint32_t marks_bad_line;
    uint32_t fourth_core;                /* as in settings.ini */
    uint32_t fourth_core_bad_line;
    uint32_t vibration_gain;             /* 10 to 1000 */
    uint64_t local_comm_id;              /* id for local play */

    /* in-game events by date */
    bool online_events;                  /* the profile's default */
    uint32_t event_start[O2N_EVENT_MAX]; /* first day */
    uint32_t event_end[O2N_EVENT_MAX];   /* last day */
    char event_label[O2N_EVENT_MAX][O2N_EVENT_LABEL_MAX]; /* its name */
    uint32_t event_count;                /* event lines */
    uint32_t events_bad_line;            /* also online_events */

    /* more switches and tests */
    uint32_t readback;                   /* gpu_readback */
    uint32_t readback_bad_line;
    uint32_t passthrough_test;           /* gpu_passthrough_test */
    uint32_t passthrough_test_bad_line;
    uint32_t zalias_probe;               /* zalias_probe */
    uint32_t zalias_probe_bad_line;
    uint32_t present_wait;               /* gpu_present_wait */
    uint32_t present_wait_bad_line;
    uint32_t serialize;                  /* gpu_serialize */
    uint32_t serialize_bad_line;
    uint32_t zcull;                      /* gpu_zcull: all, main, off */
    uint32_t zcull_bad_line;
    uint32_t target_barrier;             /* gpu_target_barrier */
    uint32_t target_barrier_bad_line;
    uint32_t l2_wait;                    /* gpu_l2_wait */
    uint32_t l2_wait_bad_line;
    uint32_t list_split_off;             /* gpu_list_split */
    uint32_t list_split_bad_line;
    uint32_t kick_split_on;              /* gpu_kick_split */
    uint32_t kick_split_bad_line;
    uint32_t dry_fence_off;              /* gpu_dry_fence */
    uint32_t dry_fence_bad_line;
    uint32_t replay_rare_off;            /* gpu_replay_rare */
    uint32_t replay_rare_bad_line;

    /* hooks into the game's code */
    O2nPatch game_log[O2N_GAME_LOG_MAX]; /* the game's messages */
    uint32_t game_log_count;             /* game_log lines */
    uint32_t game_log_bad_line;
    O2nPatch probe[O2N_PROBE_SLOTS];     /* calls to count and print */
    uint32_t probe_count;                /* probe lines */
    uint32_t probe_bad_line;
    O2nPatch present_gate;               /* drop frames over the limit */
    uint8_t present_gate_reg, present_gate_kmax; /* register, max<k> */
    bool has_present_gate;
    uint32_t present_gate_bad_line;
    uint64_t present_gate_keep[O2N_PGATE_KEEP_MAX]; /* compute shaders kept */
    uint32_t present_gate_keep_n;        /* how many */
    uint32_t present_gate_keep_bad_line;
    O2nPatch frame_steps;                /* several game steps per frame */
    uint8_t frame_steps_reg, frame_steps_kmax; /* as above */
    bool has_frame_steps;
    uint32_t frame_steps_bad_line;
    O2nPatch scene_gpu_time;             /* tells the game the GPU time */
    uint8_t scene_gpu_time_reg;          /* holds the value */
    bool has_scene_gpu_time;
    uint32_t scene_gpu_time_bad_line;
    uint16_t scene_gpu_over, scene_gpu_under, scene_gpu_hold; /* 0.1 % */
    uint8_t scene_gpu_over_n, scene_gpu_under_n; /* frames in a row */
    O2nPeekCond probe_if[O2N_PROBE_MAX]; /* conditions of probes */
    uint32_t probe_if_count;             /* probe_if lines */
    uint32_t probe_if_bad_line;
    O2nPeek probe_values[O2N_PROBE_MAX]; /* values probes print */
    uint32_t probe_values_count;         /* probe_values lines */
    uint32_t probe_values_bad_line;

    /* replaced shaders */
    O2nShaderSwap shader_swap[O2N_SHADER_SWAP_MAX];
    uint32_t shader_swap_count;          /* entries of shader_swap[] */
    uint32_t shader_swap_bad_line;
    O2nShaderDepthOff shader_depth_off[O2N_SHADER_DEPTH_OFF_MAX];
    uint32_t shader_depth_off_count;     /* entries of the above */
    uint32_t shader_depth_off_bad_line;

    /* upscaling */
    char upscale_group[O2N_OPTION_NAME_MAX]; /* option group of upscalers */
    char upscale_plain[O2N_OPTION_NAME_MAX]; /* its option for none */
    bool scene_upscale;                  /* the 3D scene only */
    bool upscale_always;                 /* picture always full size */
    bool scene_fxaa;                     /* FXAA on the scene */
    uint32_t scene_fxaa_opt;             /* 0 or option index + 1 */
    uint32_t scene_fxaa_bad_line;

    uint32_t caller_prio_own;            /* caller_priority */
    uint32_t caller_prio_bad_line;
} O2nGameInfo;

/* ---- the files ---- */

void o2n_config_defaults(O2nConfig *cfg);
/* A missing file leaves the defaults and counts as success. */
bool o2n_config_load(O2nConfig *cfg, const char *path);
bool o2n_config_save(const O2nConfig *cfg, const char *path);
/* False without a file, or without a title_id in it. */
bool o2n_game_info_load(O2nGameInfo *gi, const char *path);
void o2n_update_load(O2nUpdateConfig *out, const char *path);
bool o2n_update_save(const O2nUpdateConfig *cfg, const char *path);

/* Settings as the profile wants them, and writing those over the file. */
void o2n_config_game_defaults(O2nConfig *cfg, const O2nGameInfo *gi);
bool o2n_config_reset(O2nConfig *cfg, const O2nGameInfo *gi, const char *path);

/* ---- options and values ---- */

bool o2n_config_set_option(O2nConfig *cfg, const char *name, bool on);
/* How option k of the profile stands: by its default, or as the player chose. */
typedef struct {
    bool on;
    bool chosen;
} O2nOptionState;
O2nOptionState o2n_option_state(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k);
static inline bool o2n_option_on(const O2nGameInfo *gi, const O2nConfig *cfg, uint32_t k)
{
    return o2n_option_state(gi, cfg, k).on;
}
/* The group in a "group:value" name: its length, and whether two share it. */
size_t o2n_option_group_len(const char *name);
bool o2n_option_same_group(const char *a, const char *b);
bool o2n_parse_date(const char *v, uint32_t *out);

/* The words for the enum values, for logs. */
const char *o2n_trace_name(O2nTraceMode m);
const char *o2n_stop_name(O2nBootStop s);
const char *o2n_level_name(int level);
/* A key that profiles no longer have, and what took over. */
typedef struct {
    const char *name;
    const char *why;
} O2nGoneKey;
const O2nGoneKey *o2n_config_gone(uint32_t key);

/* ---- render size and upscaling ---- */

/* The sizes offered, largest first; the count, and the index of a size. */
uint32_t o2n_render_sizes(const O2nGameInfo *gi, O2nSize *out, uint32_t cap);
uint32_t o2n_render_size_index(const O2nGameInfo *gi, uint32_t w, uint32_t h);
/* The option of the upscale group that cfg->upscaling names, or -1. */
int o2n_upscaling_member(const O2nGameInfo *gi, const O2nConfig *cfg);
/* The upscaler of the finished picture, and of the 3D scene alone. */
uint32_t o2n_present_upscale(const O2nGameInfo *gi, const O2nConfig *cfg);
bool o2n_scene_fxaa(const O2nGameInfo *gi, const O2nConfig *cfg);
uint32_t o2n_scene_upscale(const O2nGameInfo *gi, const O2nConfig *cfg);

/* What the profile's scene_size lines make possible. */
bool o2n_scene_dynamic(const O2nGameInfo *gi);
/* (sizes the game reads while running; a frame interval) */
bool o2n_scene_live(const O2nGameInfo *gi);
bool o2n_scene_interval(const O2nGameInfo *gi);
/* Where the size is kept that live sites read. */
void o2n_scene_set_live_addr(uint64_t addr);
/* Fills *choice; false when the profile has no scene_size lines. */
bool o2n_scene_choice(const O2nGameInfo *gi, const O2nConfig *cfg, O2nSceneChoice *choice);
/* The words to write for that choice; -1 with err on a value that does not
   fit. o2n_patch_plan() adds the profile's patches. */
int o2n_scene_patches(const O2nGameInfo *gi, const O2nConfig *cfg,
                      O2nSceneChoice *choice, O2nPatch *out, uint32_t cap,
                      char *err, size_t errsz);
int o2n_patch_plan(const O2nGameInfo *gi, const O2nConfig *cfg,
                   O2nSceneChoice *choice, O2nPatch *out, uint32_t cap,
                   uint32_t *scene_words, char *err, size_t errsz);
