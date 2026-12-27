/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What one game is run with. Two files feed it: settings.ini holds the
   player's choices (O2nConfig), game.ini is the game's profile (O2nGameInfo).
   The number of a line with a bad value is kept so that the boot can report it. */

#pragma once

/* C library types */
#include <stdbool.h>
#include <stdint.h>

/* parts of a profile with a parser of their own */
#include "o2n/bisect.h" /* O2N_BISECT_MAX */
#include "o2n/patch.h"  /* O2nPatch, O2nCode */
#include "o2n/peek.h"   /* O2nPeek, O2nPeekCond */
#include "o2n/pgate.h"  /* O2N_PGATE_KEEP_MAX */
#include "o2n/sdroot.h" /* the SD card folders */

/* ---- files and folders ---- */

#define O2N_SD_ROOT          o2n_sd_root()
#define O2N_GAMES_DIR        o2n_sd_games_dir()
#define O2N_LOG_DIR          o2n_sd_log_dir()
#define O2N_DRAWDUMP_FILE    o2n_sd_drawdump_file()
#define O2N_SETTINGS_NAME    "settings.ini"      /* in the game's folder, as all of these but the receipt */
#define O2N_GAME_INFO_NAME   "game.ini"
#define O2N_RECEIPT_SUFFIX   ".install.ini"      /* install/<Name>.install.ini, beside <Name>.nsp */
#define O2N_GAME_LOG_DIR     "logs"              /* the game's own, instead of O2N_LOG_DIR */
#define O2N_DRAWDUMP_NAME    "drawdump.txt"      /* asks for a draw dump of this game */
#define O2N_MODULE_DIR       "modules"           /* copies of the modules that the game loads as it runs */
#define O2N_WARM_NAME        "shaders-warm.txt"  /* the shaders to load ahead of their first draw */

/* ---- sizes of strings and lists ---- */

#define O2N_PATH_MAX             512  /* bytes of a path on the card, with the 0 */
#define O2N_NAME_MAX             128  /* of a game's name or its folder's */
#define O2N_OPTION_MAX           48   /* option lines */
#define O2N_OPTION_NAME_MAX      16   /* bytes with the 0, as the next two */
#define O2N_OPTION_LABEL_MAX     64
#define O2N_OPTION_NOTE_MAX      96
#define O2N_ROMFS_HIDE_MAX       16   /* romfs_hide lines */
#define O2N_ROMFS_HIDE_LEN       160
#define O2N_EVENT_MAX            32   /* event lines */
#define O2N_EVENT_LABEL_MAX      48
#define O2N_GAME_LOG_MAX         4    /* game_log lines */
#define O2N_PROBE_MAX            8    /* lines of probe, probe_if and probe_values each */
#define O2N_PROBE_SLOTS          (O2N_PROBE_MAX + 3) /* and present_gate, scene_gpu_time, frame_steps */
#define O2N_SCENE_WORD_MAX       128  /* scene_size lines */
#define O2N_PATCH_USE_MAX        (O2N_PATCH_MAX + O2N_SCENE_WORD_MAX)
#define O2N_SCENE_RANK_MAX       32   /* steps that a scene_size line can count */
#define O2N_SHADER_SWAP_MAX      128  /* shader_swap lines */
#define O2N_SHADER_DEPTH_OFF_MAX 64   /* shader_depth_off lines */
#define O2N_RENDER_SIZE_MAX      12   /* render sizes on offer */

/* ---- ranges and defaults of values ---- */

/* from lowest to highest */
enum {
    O2N_FPS_LIMIT_MIN = 20,
    O2N_FPS_LIMIT_MAX = 60, /* and "off", which is 0 */
    O2N_LAZY_HEAP_MIB_MIN = 512,
    O2N_LAZY_HEAP_MIB_DEFAULT = 9728,
    O2N_LAZY_HEAP_MIB_MAX = 30720,
    O2N_LAZY_CHUNK_KIB_DEFAULT = 64
};
#define O2N_VIDEO_CAPTURE_BYTES 0x6000000u /* the size am wants for its recording buffer */
/* The picture that the game's finished frame is drawn into; docked with docked_output = 1080. */
#define O2N_OUTPUT_WIDTH 1280u
#define O2N_OUTPUT_HEIGHT 720u
#define O2N_OUTPUT_DOCKED_WIDTH 1920u
#define O2N_OUTPUT_DOCKED_HEIGHT 1080u

/* What texture_size can be, by number: 0 is "full", then 2048 halves down to 128.
   The size is 0 for full and for a number that is none of these. */
enum { O2N_TEXTURE_CHOICES = 6 };
static inline uint32_t o2n_texture_size(uint32_t choice)
{
    return choice && choice < O2N_TEXTURE_CHOICES ? 4096u >> choice : 0;
}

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

/* The settings whose value is one word of a list. */
typedef enum {
    O2N_WORDS_LOG_LEVEL,
    O2N_WORDS_TRACE,       /* both traces */
    O2N_WORDS_BOOT_STOP,
    O2N_WORDS_LOADING,
    O2N_WORDS_FOURTH_CORE, /* O2N_CORE3_* */
    O2N_WORDS_GPU_TIMING,
    O2N_WORDS_FAN          /* O2N_FAN_*, see o2n/fan.h */
} O2nWordList;
/* The word for a value as settings.ini has it; "?" for a value without one. */
const char *o2n_setting_word(O2nWordList list, int value);

/* What stands in a word that a scene_size line names. */
typedef enum {
    O2N_SCENE_FIXED,    /* the profile's own word, always */
    O2N_SCENE_DYN,      /* the same, but only while dynamic resolution runs */
    O2N_SCENE_WIDTH,    /* of the picture or of a step down from it */
    O2N_SCENE_HEIGHT,
    O2N_SCENE_FPS,      /* the frame rate, or as a float its budget */
    O2N_SCENE_INTERVAL, /* screen refreshes per frame */
    O2N_SCENE_FLOOR_LO, /* the lowest scale, a float in two halves */
    O2N_SCENE_FLOOR_HI,
    O2N_SCENE_LIVE_LO,  /* where the live size is kept, in two halves */
    O2N_SCENE_LIVE_HI
} O2nSceneValue;

/* GPU and timing switches: the values of the members of the same name. A
   value named ALTERNATE takes turns between the other two, to compare them. */
/* frame_gen_turns: how each of frame generation's two pictures gets a refresh of its own:
   the second is handed over after the first was taken, and the next present waits for that
   (patient, the usual one); the same with a shorter wait (hold); nothing done for it (off).
   alternate: the three in turns, to compare. */
enum { O2N_FG_TURNS_PATIENT, O2N_FG_TURNS_HOLD, O2N_FG_TURNS_OFF, O2N_FG_TURNS_ALTERNATE };
enum { O2N_BARRIER_L2_OFF, O2N_BARRIER_L2_ON, O2N_BARRIER_L2_ALTERNATE };
enum { O2N_BIND_CACHE_OFF, O2N_BIND_CACHE_ON, O2N_BIND_CACHE_ALTERNATE };
enum { O2N_GS_FOLD_OFF, O2N_GS_FOLD_ON, O2N_GS_FOLD_ALTERNATE };
enum { O2N_CORE3_OFF, O2N_CORE3_ON, O2N_CORE3_SERVICE, O2N_CORE3_SHARED, O2N_CORE3_SHARED_ALTERNATE };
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

typedef struct {
    uint16_t w, h;      /* pixels */
} O2nSize;

/* The settings that the profile, or a better default of a later version, decides while the
   player has not: a bit is set in O2nConfig.chosen once the setting is taken from
   settings.ini or changed. Whoever changes one of them sets its bit, or it is not saved. */
enum {
    O2N_CHOSE_RENDER = 1 << 0,
    O2N_CHOSE_UPSCALING = 1 << 1,
    O2N_CHOSE_DYNAMIC = 1 << 2,
    O2N_CHOSE_FLOOR = 1 << 3,
    O2N_CHOSE_TEXTURE_SIZE = 1 << 4,
    O2N_CHOSE_RAM_COMPRESSION = 1 << 5,
    O2N_CHOSE_FOURTH_CORE = 1 << 6,
    O2N_CHOSE_ONLINE_EVENTS = 1 << 7,
    O2N_CHOSE_FPS_LIMIT = 1 << 8,
    O2N_CHOSE_ALL = (1 << 9) - 1
};

/* Each member is named after its key unless the comment says otherwise. */
typedef struct {
    uint32_t chosen;                /* O2N_CHOSE_* */
    int log_level;                  /* -1 off to 3 trace */
    O2nTraceMode svc_trace;         /* system calls written to the log */
    O2nTraceMode ipc_trace;         /* service requests written to the log */
    O2nBootStop boot_stop;          /* end the boot early, for testing */
    uint32_t retry_stop;            /* repeated failures that end the game */
    bool overlay;                   /* status strip over the picture */
    bool video_capture;             /* keep memory for Capture recording */
    bool system_language;           /* tell the game the console's language */
    uint32_t loading_screen; /* O2N_LOADING_* */
    uint32_t fps_limit;
    O2nSize render;                 /* <width>x<height> */
    char upscaling[O2N_OPTION_NAME_MAX]; /* an upscaler's name, "" = none */
    bool custom_picture;            /* the player picked Custom; only the settings app reads it */
    bool dynamic;                   /* dynamic resolution */
    O2nSize floor;                  /* dynamic_floor */
    uint32_t texture_size;          /* longest texture side kept, 0 = full */
    bool ram_compression;           /* keep idle memory compressed */
    bool extra_memory;              /* use more than a 4 GB console has */
    bool romfs_read_ahead;
    bool gpu_pool_premap;
    bool frame_gen;
    uint32_t fourth_core;           /* O2N_CORE3_* */
    uint32_t fan;                   /* O2N_FAN_* */
    bool online_events;
    uint32_t clock_date;            /* date told to the game, 0 = real */
    char cloud_host[64];
    uint16_t cloud_time_port;
    uint32_t docked_output;         /* 720 or 1080 */
    bool diagnostics;               /* dumps and captures on fixed frames */
    bool draw_timing;               /* GPU time of each draw */
    uint8_t gpu_timing;             /* 0 auto, 1 on, 2 off */
    bool draw_dump_sticks;          /* sticks start a draw dump */
    /* the option lines: the player's choices, by the profile's names */
    char option_name[O2N_OPTION_MAX][O2N_OPTION_NAME_MAX];
    bool option_on[O2N_OPTION_MAX];
    uint32_t option_count;          /* option lines read */
} O2nConfig;

/* Where updates of the program come from. */
typedef struct {
    bool enabled;
    char url[192];
} O2nUpdateConfig;

/* ---- the receipt of a title in install/ ---- */

/* The desktop app writes it after the title it packed (scripts/sdftp_game.py, receipt_text). */
typedef struct {
    char file[O2N_NAME_MAX + 8]; /* the title's file, beside the receipt */
    uint64_t size;               /* of that file */
    uint8_t sha256[32];          /* of that file */
    uint64_t title_id;
    char version[32];            /* of PKP2NX in the title; may be empty */
} O2nReceipt;

/* ---- game.ini ---- */

/* option = <name> <on|off> <label>, and a note = line for it */
typedef struct {
    char name[O2N_OPTION_NAME_MAX];      /* one of a group has "<group>:<value>" */
    char label[O2N_OPTION_LABEL_MAX];    /* what the settings app calls it */
    char note[O2N_OPTION_NOTE_MAX];      /* the line below it there, or empty */
    bool default_on;
} O2nOption;

/* One scene_size line: an instruction or word that follows the render size. */
typedef struct {
    O2nPatch place;      /* and the word to fill in */
    O2nSceneValue value;
    bool as_float;       /* the value goes in as a float */
    uint8_t rank, ranks; /* which of how many steps from the scene's size to the
                            floor; 0 of 0: the picture's size */
} O2nSceneWord;

/* An instruction that leads into the runtime (present_gate and its like). */
typedef struct {
    bool on;             /* the profile has the line */
    O2nPatch place;
    uint8_t reg;         /* the register it works on */
    uint8_t kmax;        /* max<k>, 0 without */
} O2nGameHook;

/* A shader that is not drawn as the game has it. */
typedef struct {
    uint64_t key;
    uint64_t instead;    /* shader_swap: the key of the one to load */
    uint8_t option;      /* 0: always, else option index + 1 */
    uint8_t also;        /* shader_swap: a second option that must be on too, the same way */
} O2nShaderRule;

/* What can be wrong in game.ini: a key, or a few keys with one message. */
typedef enum {
    O2N_BAD_PASSED_OVER, /* a mistake that nobody is told */
    /* the game does not start with one of these */
    O2N_BAD_PATCH, O2N_BAD_OPTION, O2N_BAD_CODE, O2N_BAD_SIZE_KEY, O2N_BAD_SCENE,
    O2N_BAD_ROMFS_HIDE, O2N_BAD_LANGUAGE, O2N_BAD_GAME_LOG, O2N_BAD_PROBE, O2N_BAD_PROBE_IF,
    O2N_BAD_PROBE_VALUES, O2N_BAD_PRESENT_GATE, O2N_BAD_PRESENT_GATE_KEEP,
    O2N_BAD_FRAME_STEPS, O2N_BAD_SCENE_GPU_TIME, O2N_BAD_NVN_DISCARD, O2N_BAD_TEXTURE_SIZE,
    O2N_BAD_RENDER, O2N_BAD_DYNAMIC, O2N_BAD_FLOOR, O2N_BAD_MAX_ANISO, O2N_BAD_SCENE_FXAA,
    O2N_BAD_BARRIER_L2, O2N_BAD_BIND_CACHE, O2N_BAD_GS_FOLD, O2N_BAD_LOCK_SPIN,
    O2N_BAD_NVN_COMMAND_ASK, O2N_BAD_SWAPCHAIN_IMAGES, O2N_BAD_PRESENT_PACING,
    O2N_BAD_NVN_COMMAND_MIN, O2N_BAD_CLEAR_SKIP, O2N_BAD_ASYNC_SUBMIT, O2N_BAD_FRAME_AHEAD,
    O2N_BAD_SYNC_AHEAD, O2N_BAD_RENDER_COND, O2N_BAD_TILED_CACHE, O2N_BAD_CACHED_POOLS,
    O2N_BAD_UNCACHED_POOLS, O2N_BAD_SHADER_SWAP, O2N_BAD_SHADER_DEPTH_OFF,
    O2N_BAD_TIMESTAMPS, O2N_BAD_DITHER, O2N_BAD_BISECT, O2N_BAD_MARKS, O2N_BAD_READBACK,
    O2N_BAD_PASSTHROUGH_TEST, O2N_BAD_ZALIAS_PROBE, O2N_BAD_PRESENT_WAIT, O2N_BAD_EVENTS,
    O2N_BAD_FOURTH_CORE, O2N_BAD_SERIALIZE, O2N_BAD_ZCULL, O2N_BAD_TARGET_BARRIER,
    O2N_BAD_L2_WAIT, O2N_BAD_LIST_SPLIT, O2N_BAD_DRY_FENCE, O2N_BAD_REPLAY_RARE,
    O2N_BAD_KICK_SPLIT, O2N_BAD_SKIP, O2N_BAD_STALL_SAMPLES, O2N_BAD_CALLER_PRIO,
    O2N_BAD_STALL_DUMP, O2N_BAD_FG_TURNS, O2N_BAD_PIC_TIMING,
    O2N_BAD_GONE_KEY,    /* a key that profiles no longer have */
    /* with these it starts on defaults */
    O2N_BAD_MEMORY, O2N_BAD_CLOCKS,
    O2N_BAD_COUNT
} O2nProfileFault;

typedef struct {
    uint32_t bad_line[O2N_BAD_COUNT];    /* first line with each fault, 0: none */

    /* the title and its options */
    uint64_t title_id;                   /* 0 rejects the profile */
    char name[O2N_NAME_MAX];             /* the title's, for people */
    O2nOption option[O2N_OPTION_MAX];    /* in the order of the lines */
    uint32_t option_count;               /* entries of option[] */

    /* changes to the game's code */
    O2nPatch patch[O2N_PATCH_MAX];       /* patch lines */
    uint32_t patch_count;                /* entries of patch[] */
    uint32_t patch_bad;                  /* patch lines refused */
    O2nCode code;                        /* code = lines */

    /* the scene's size */
    O2nSceneWord scene_word[O2N_SCENE_WORD_MAX];
    uint32_t scene_word_count;           /* scene_size lines */
    O2nSize scene_step;                  /* size_step */
    uint8_t scene_aim;                   /* 50 to 100, 0 = unset */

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
    uint32_t gone_key;                   /* for o2n_config_gone() */

    O2nHandheldClocks handheld_clocks;   /* clocks in handheld play */

    /* files and language */
    char romfs_hide[O2N_ROMFS_HIDE_MAX][O2N_ROMFS_HIDE_LEN]; /* paths in the RomFS */
    uint32_t romfs_hide_count;           /* entries of romfs_hide[] */
    char language[8];                    /* language code for the game */

    /* stall reports */
    O2nPeek stall_dump[O2N_PEEK_MAX];    /* memory shown when the game stalls */
    uint32_t stall_dump_count;           /* stall_dump lines */
    uint32_t stall_sample_s[2];          /* stall_samples, two times in s */

    /* GPU and timing switches, each with its bad line */
    uint32_t nvn_discard_pool;           /* pool that is not drawn, 0 = none */
    uint32_t barrier_l2;                 /* gpu_barrier_l2 */
    uint32_t bind_cache;                 /* gpu_bind_cache */
    uint32_t gs_fold;                    /* gpu_gs_fold, default on */
    uint32_t lock_spin;                  /* lock_spin */
    uint32_t nvn_command_ask;            /* O2N_NVN_ASK_* */
    uint32_t nvn_command_min;            /* bytes to ask the game for, 0 = unset */
    bool present_pacing;                 /* start frames later */
    uint32_t swapchain_images;           /* 2 to 4, 0 = the game's */
    uint32_t clear_skip;                 /* gpu_clear_skip */
    uint32_t async_submit_off;           /* gpu_async_submit */
    uint32_t sync_ahead;                 /* gpu_sync_ahead */
    uint32_t frame_ahead;                /* gpu_frame_ahead */
    uint32_t render_cond;                /* gpu_render_condition */
    uint32_t tiled_cache;                /* gpu_tiled_cache */
    uint32_t cached_pools;               /* gpu_cached_pools */
    uint32_t uncached_pools;             /* gpu_uncached_pools */
    uint32_t max_aniso;                  /* gpu_max_anisotropy, 0 = unset */
    uint8_t max_aniso_opt[O2N_OPTION_MAX]; /* the same while an option is on */
    uint32_t texture_size;               /* the profile's default */
    bool ram_compression;                /* the profile's default */
    O2nSize render;                      /* default render size */
    O2nSize floor;                       /* default dynamic floor */
    bool dynamic_off;                    /* dynamic = off */
    uint32_t dither;                     /* O2N_DITHER_* */
    uint32_t timestamps;                 /* O2N_TS_* */
    uint64_t bisect[O2N_BISECT_MAX];     /* gpu_bisect shader keys */
    uint32_t bisect_n;                   /* how many */
    uint32_t bisect_ms;                  /* gpu_bisect_ms */
    uint64_t skip[64];                   /* gpu_skip shader keys */
    uint32_t skip_n;                     /* how many */
    uint32_t marks;                      /* gpu_marks */
    uint32_t fg_turns;                   /* frame_gen_turns */
    uint32_t picture_timing;             /* picture_timing */
    uint32_t fourth_core;                /* as in settings.ini */
    uint32_t vibration_gain;             /* 10 to 1000 */
    uint64_t local_comm_id;              /* id for local play */

    /* in-game events by date */
    bool online_events;                  /* the profile's default */
    uint32_t event_start[O2N_EVENT_MAX]; /* first day */
    uint32_t event_end[O2N_EVENT_MAX];   /* last day */
    char event_label[O2N_EVENT_MAX][O2N_EVENT_LABEL_MAX]; /* its name */
    uint32_t event_count;                /* event lines */

    /* more switches and tests */
    uint32_t readback;                   /* gpu_readback */
    uint32_t passthrough_test;           /* gpu_passthrough_test */
    uint32_t zalias_probe;               /* zalias_probe */
    uint32_t present_wait;               /* gpu_present_wait */
    uint32_t serialize;                  /* gpu_serialize */
    uint32_t zcull;                      /* gpu_zcull: all, main, off */
    uint32_t target_barrier;             /* gpu_target_barrier */
    uint32_t l2_wait;                    /* gpu_l2_wait */
    uint32_t list_split_off;             /* gpu_list_split */
    uint32_t kick_split_on;              /* gpu_kick_split */
    uint32_t dry_fence_off;              /* gpu_dry_fence */
    uint32_t replay_rare_off;            /* gpu_replay_rare */

    /* hooks into the game's code */
    O2nPatch game_log[O2N_GAME_LOG_MAX]; /* the game's own log functions */
    uint32_t game_log_count;             /* game_log lines */
    O2nPatch probe[O2N_PROBE_MAX];       /* instructions to watch */
    uint32_t probe_count;                /* probe lines */
    O2nGameHook present_gate;            /* drop frames over the limit */
    uint64_t present_gate_keep[O2N_PGATE_KEEP_MAX]; /* compute shaders that run all the same */
    uint32_t present_gate_keep_n;        /* how many */
    O2nGameHook frame_steps;             /* several game steps per frame */
    O2nGameHook scene_gpu_time;          /* tells the game the GPU time */
    /* its limits: tenths of a percent of a frame, and for how many frames in a row */
    uint16_t scene_gpu_over, scene_gpu_under, scene_gpu_hold;
    uint8_t scene_gpu_over_n, scene_gpu_under_n; /* 0: the line has no limits */
    O2nPeekCond probe_if[O2N_PROBE_MAX]; /* when a probe counts */
    uint32_t probe_if_count;             /* probe_if lines */
    O2nPeek probe_values[O2N_PROBE_MAX]; /* what a probe shows */
    uint32_t probe_values_count;         /* probe_values lines */

    /* replaced shaders */
    O2nShaderRule shader_swap[O2N_SHADER_SWAP_MAX];
    uint32_t shader_swap_count;          /* entries of shader_swap[] */
    O2nShaderRule shader_depth_off[O2N_SHADER_DEPTH_OFF_MAX];
    uint32_t shader_depth_off_count;     /* entries of the above */

    /* upscaling */
    char upscale_group[O2N_OPTION_NAME_MAX]; /* the options that are upscalers, "" = none */
    char upscale_plain[O2N_OPTION_NAME_MAX]; /* the one of them for upscaling = none */
    bool scene_upscale;                  /* the 3D scene only */
    bool upscale_always;                 /* picture always full size */
    bool scene_fxaa;                     /* FXAA on the scene */
    uint32_t scene_fxaa_opt;             /* 0 or option index + 1 */

    uint32_t caller_prio_own;            /* caller_priority */
} O2nGameInfo;

/* ---- the files ---- */

void o2n_config_defaults(O2nConfig *cfg);
/* A missing file leaves the defaults and counts as success. False: there is one that cannot be
   read, and saving would lose what it says. */
bool o2n_config_load(O2nConfig *cfg, const char *path);
/* Changes the lines of the file and adds one for each setting that the player chose or that
   is not at its default. All other lines stay, those this version does not know as well. */
bool o2n_config_save(const O2nConfig *cfg, const char *path);
/* Reads a profile and says whose it is: its title ID, or 0 for one that cannot be used
   (no file, or no title_id in it). */
uint64_t o2n_profile_load(O2nGameInfo *gi, const char *path);
void o2n_update_load(O2nUpdateConfig *out, const char *path);
bool o2n_update_save(const O2nUpdateConfig *cfg, const char *path);
/* False when one of its lines is missing or cannot be read (the version may be missing). */
bool o2n_receipt_load(O2nReceipt *out, const char *path);

/* Fills in what the player left open as the profile wants it, which chooses nothing; and
   settings without a file, so that all of them are open again. */
void o2n_config_game_defaults(O2nConfig *cfg, const O2nGameInfo *gi);
/* The profile may be NULL. False: the file is still there, and nothing changed. */
bool o2n_config_reset(O2nConfig *cfg, const O2nGameInfo *gi, const char *path);

/* ---- options and values ---- */

/* The player's choice for an option of that name. False: it is no name, or there is no room. */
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
/* Whether two options of the profile are one choice: the same one, or both of a group. */
bool o2n_option_same_choice(const O2nGameInfo *gi, uint32_t a, uint32_t b);
/* What an option's name says behind "<group>:", or NULL if it is not in that group. */
const char *o2n_option_value(const char *name, const char *group);
bool o2n_parse_date(const char *v, uint32_t *out);

/* A key that profiles no longer have, and what took over. */
typedef struct {
    const char *name;
    const char *why;
} O2nGoneKey;
const O2nGoneKey *o2n_config_gone(uint32_t key);

/* ---- render size and upscaling ---- */

typedef struct {
    uint32_t count; /* at least 1 */
    O2nSize size[O2N_RENDER_SIZE_MAX]; /* the largest first */
} O2nSizeList;
O2nSizeList o2n_sizes_offered(const O2nGameInfo *gi);
/* The number of the largest that is no wider or higher than this, else of the smallest. */
uint32_t o2n_size_within(const O2nSizeList *offered, O2nSize room);

/* What upscales and smooths a game with these settings. Without settings nothing is
   chosen. */
typedef struct {
    int member;       /* the option of the game's upscale group that is picked, or -1 */
    uint32_t picture; /* O2N_UP_*: the runtime's upscaler for the finished picture */
    uint32_t scene;   /* the same for the 3D scene alone */
    bool fxaa;        /* the runtime's FXAA on the scene */
} O2nSmoothing;
O2nSmoothing o2n_smoothing(const O2nGameInfo *gi, const O2nConfig *cfg);

/* The sizes that follow from a profile and the settings (NULL: those the profile wants). */
typedef struct {
    bool on;          /* the profile has scene_size lines; without, all of this is 0 */
    bool can_change;  /* the game can change its size while it runs */
    bool live;        /* it reads the size from the runtime */
    bool dynamic;     /* dynamic resolution runs */
    bool upscaled;    /* an upscaler is picked */
    O2nSize scene;    /* the 3D scene */
    O2nSize picture;  /* what it is scaled to */
    O2nSize floor;    /* the lowest dynamic resolution goes to */
    uint16_t fps;     /* the frame limit */
    uint8_t aim;      /* share of a frame to fill, percent */
} O2nScene;
O2nScene o2n_scene(const O2nGameInfo *gi, const O2nConfig *cfg);

/* The words to write into the game's code: the profile's patches whose option is on, then
   those that follow from the scene's sizes. */
typedef struct {
    O2nPatch *patch;
    uint32_t room;        /* of patch[]; this and patch are the caller's */
    uint32_t count;       /* all of them */
    uint32_t scene_count; /* the last ones, from scene_size lines */
} O2nPatchPlan;
/* live_size: where the runtime keeps the size that the game reads. False, with err, when a
   value does not fit its word, a word is written twice or there is no room. */
bool o2n_patch_plan(const O2nGameInfo *gi, const O2nConfig *cfg, const O2nScene *scene,
                    uint64_t live_size, O2nPatchPlan *plan, char *err, size_t errsz);
