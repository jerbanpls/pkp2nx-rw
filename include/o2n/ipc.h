/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The IPC layer: every message the game sends to a system service is read here; some are changed, some answered by the runtime itself. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/iface.h"
#include "o2n/sdroot.h"

/* limits and names */
#define O2N_IPC_MAX_HANDLES 8
#define O2N_IPC_NAME_MAX 24
#define O2N_CLOUD_CA_PATH o2n_sd_cloud_ca_path()
#define O2N_IPC_AOC_MAX 16
#define O2N_KBD_GEN2_SIZE 0x530u

/* results of the file system service (module 2) */
#define O2N_FS_RC(desc) (2u | ((uint32_t)(desc) << 9))
#define O2N_FS_RC_TARGET_NOT_FOUND O2N_FS_RC(1002)
#define O2N_FS_RC_OUT_OF_RANGE O2N_FS_RC(3005)
#define O2N_FS_RC_INVALID_OFFSET O2N_FS_RC(6061)
#define O2N_FS_RC_NULLPTR_ARGUMENT O2N_FS_RC(6063)

#define O2N_IPC_LOCAL_ID_BASE 0x4F320000u /* ids of sessions we serve */
#define O2N_IPC_KERNEL_SESSION_CLOSED 0xf601u /* the other end is gone */

/* what a message buffer holds */
enum {
    O2N_IPC_REQUEST = 0,
    O2N_IPC_RESPONSE_CMIF = 1,
    O2N_IPC_RESPONSE_TIPC = 2
};

/* one decoded message */
typedef struct {
    uint32_t type;                   /* message type */
    bool tipc;                       /* protocol used */
    bool cmif;                       /* the other one */
    bool control;                    /* a request about the session */
    bool domain;                     /* sent to an object of a domain */
    uint8_t domain_cmd;              /* send or close */
    uint32_t object_id;              /* which object */
    uint32_t num_in_objects;         /* objects passed in */
    uint32_t in_objects[4];          /* their ids */
    uint32_t num_out_objects;        /* objects returned */
    uint32_t cmd;                    /* command number */
    uint32_t result;                 /* of a response */
    bool send_pid;                   /* process id attached */
    uint32_t num_copy;               /* copied handles */
    uint32_t num_move;               /* moved handles */
    uint32_t handles[O2N_IPC_MAX_HANDLES]; /* copies first */
    const uint8_t *payload;          /* the raw data */
    size_t payload_size;             /* in bytes */
    uint32_t num_recv;               /* receive-static buffers */
    uint64_t recv_addr;              /* the first of them */
    uint64_t recv_size;              /* its length */
    uint8_t recv_mode;               /* how they are described */
    uint32_t recv_desc;              /* where the descriptor is */
} O2nIpcMsg;

/* passes a message to the kernel */
typedef uint32_t (*O2nIpcSendFn)(void *ctx, uint32_t handle, void *msg, size_t cap);

typedef struct {
    uint32_t handle;                 /* the session */
    char name[O2N_IPC_NAME_MAX];     /* service name */
    /* the call and kind */
    uint8_t svc, kind; /* of the session (src/runtime/ipc_priv.h) */
    bool parsed;                     /* req is valid */
    O2nIpcMsg req;                   /* the request */
    bool sm_get;                     /* asks sm for a service */
    char sm_name[9];                 /* which one */
    int32_t sent_as;                 /* command actually sent */
    bool arg_changed;                /* we changed an argument */
    O2nIface iface;                  /* what is being talked to */
    bool local;                      /* answered by us */
    bool dump;                       /* log the raw message */
    bool aud_open;                   /* opens audio output */
    bool fs;                         /* goes to the file system */
    bool fs_get_size;                /* asks a file's size */
    bool told; /* the request was logged, so its answer is too */
    uint32_t local_kernel_rc;        /* result of a local answer */
    O2nIpcSendFn send;               /* for calls of our own */
    void *send_ctx;                  /* its argument */
    uint32_t result;                 /* the service's answer */
    uint32_t streak;                 /* failures in a row */
    uint64_t buf_off;                /* file offset of a read */
    uint64_t buf_addr;               /* the game's buffer */
    uint64_t buf_size;               /* and its length */
    uint64_t ldn_out;                /* output of a local play call */
    uint64_t ldn_out_size;           /* its length */
    void *scratch;                   /* memory to free after */
} O2nIpcCall;

typedef struct {
    uint64_t size;                   /* bytes */
    /* reader */
    uint32_t (*read)(uint32_t slot, uint64_t offset, uint64_t addr, uint64_t size);
    uint32_t slot;                   /* handed to read */
} O2nIpcRomStorage;

typedef struct {
    uint32_t cmd;                    /* ro command */
    uint64_t arg[4];                 /* its arguments */
    uint64_t out;                    /* its result value */
} O2nIpcRoReq;

/* runs a function on another thread, with a time limit */
typedef uint32_t (*O2nIpcFn)(void *ctx);
typedef uint32_t (*O2nIpcRunFn)(O2nIpcFn fn, void *ctx, uint32_t timeout_ms);

typedef struct {
    uint8_t utf8;                    /* text encoding */
    uint8_t newline;                 /* line breaks allowed */
    uint8_t blur;                    /* blurred background */
    uint8_t text_check;              /* the game checks the text */
    uint32_t text_off;               /* initial text */
    uint32_t text_len;               /* its length */
    uint32_t dict_entries;           /* user words */
} O2nKbdFix;

/* ---- messages ---- */
int o2n_ipc_parse(const void *msg, size_t cap, int mode, O2nIpcMsg *out);
void o2n_ipc_set_recv_size(void *msg, const O2nIpcMsg *m, uint64_t size);
bool o2n_ipc_trim_file_read(uint32_t handle, void *msg, size_t cap); /* shorten a read */
int o2n_ipc_buffers(const void *msg, size_t cap,
                    void (*fn)(void *ctx, uint64_t addr, uint64_t size), void *ctx);
/* ---- sessions and handles ---- */
void o2n_ipc_reset(void);
void o2n_ipc_set_bsd_tmem(uint32_t handle, uint64_t size);
void o2n_ipc_set_cloud_ca(const uint8_t *der, size_t size);
/* names kept for the log */
void o2n_ipc_name_handle(uint32_t handle, const char *name);
void o2n_ipc_forget(uint32_t handle);
uint32_t o2n_ipc_take_all(uint32_t *out, uint32_t max);
/* ---- one call of the game ---- */
void o2n_ipc_translate(O2nIpcCall *c, void *msg, size_t cap);
bool o2n_ipc_local(O2nIpcCall *c, void *msg, size_t cap,
                   uint32_t *close_out, uint32_t *n_close);
/* sessions sharing a handle */
bool o2n_ipc_release_alias(uint32_t handle);
void o2n_ipc_session_census(char *out, size_t outsz, uint32_t *total);
/* file system calls under way */
bool o2n_ipc_fs_enter(void);
void o2n_ipc_fs_leave(uint32_t waited_us);
void o2n_ipc_fs_stats(uint64_t *sent, uint64_t *waited, uint32_t *longest_us);
/* ---- what the runtime answers with ---- */
void o2n_ipc_set_rom_storage(const O2nIpcRomStorage *rs);
void o2n_ipc_set_aoc_info(uint64_t app_id, uint64_t base_id);
void o2n_ipc_add_aoc(uint64_t data_id, const O2nIpcRomStorage *rs);
/* how to make events, and the ro service */
void o2n_ipc_set_event_maker(uint32_t (*make)(bool signaled));
void o2n_ipc_set_ro(O2nIpcFn serve, O2nIpcRunFn run, uint32_t timeout_ms);
/* language, vibration and local play */
void o2n_ipc_set_language(const char *code);
void o2n_ipc_set_system_language(const char *code);
void o2n_ipc_set_vibration_gain(uint32_t percent);
void o2n_ipc_set_local_comm_id(uint64_t id);
/* how the game's memory is checked and backed */
void o2n_ipc_set_readable(bool (*fn)(uint64_t addr, uint64_t size));
void o2n_ipc_set_writable(bool (*fn)(uint64_t addr, uint64_t size));
/* temporary memory */
void o2n_ipc_set_scratch(void *(*alloc)(size_t align, size_t size),
                         void (*release)(void *p));
void o2n_ipc_set_commit(uint32_t (*fn)(uint64_t addr, uint64_t size));
void o2n_ipc_album_scale(const uint8_t *src, uint8_t *dst); /* a smaller picture */
/* repair the software keyboard's config */
bool o2n_ipc_kbd_config_fix(uint8_t *cfg, uint64_t size, O2nKbdFix *f);
/* ---- reports ---- */
void o2n_ipc_set_clock(uint64_t (*ms)(void));
void o2n_ipc_set_focus_hook(void (*fn)(int focus));
/* an object by interface, and a handle's name */
bool o2n_ipc_find_object(O2nIface iface, uint32_t *handle, uint32_t *object_id);
void o2n_ipc_handle_name(uint32_t handle, char *out, size_t outsz);
/* the slowest request of a frame */
void o2n_ipc_frame_longest(uint64_t *ticks, uint32_t *handle, uint32_t *cmd);
/* before and after the kernel */
void o2n_ipc_begin(O2nIpcCall *c, uint32_t handle, const void *msg, size_t cap);
void o2n_ipc_end(O2nIpcCall *c, uint32_t kernel_rc, void *msg, size_t cap, int trace_mode);
/* totals */
void o2n_ipc_stats(uint32_t *keys, uint64_t *calls, uint64_t *failures);
void o2n_ipc_log_busiest(void);
int o2n_ipc_operation_mode(void);
