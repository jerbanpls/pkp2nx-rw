/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The IPC layer: every message the game sends to a system service is read here; some are changed, some answered by the runtime itself. */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/iface.h"
#include "o2n/sdroot.h"

#define O2N_CLOUD_CA_PATH o2n_sd_cloud_ca_path()
#define O2N_IPC_AOC_MAX 16 /* add-ons */

/* results of the file system service (module 2) */
#define O2N_FS_RC(description) (2u | (description) << 9)
#define O2N_FS_RC_TARGET_NOT_FOUND O2N_FS_RC(1002)
#define O2N_FS_RC_OUT_OF_RANGE   O2N_FS_RC(3005)
#define O2N_FS_RC_INVALID_OFFSET O2N_FS_RC(6061)
#define O2N_FS_RC_NULL_POINTER   O2N_FS_RC(6063)

/* 2010-0221, what a CMIF server says to a command it lacks; and the kernel's
   2001-0123, for a session that the service has closed. */
#define O2N_IPC_RC_UNKNOWN_COMMAND   (10u | 221u << 9)
#define O2N_IPC_KERNEL_SESSION_CLOSED (1u | 123u << 9)
/* Objects of the runtime's own are numbered from here, far from what a service
   gives out: those count from 1. */
#define O2N_IPC_LOCAL_ID_BASE 0x4F320000u

/* The name a session goes by in the log: its service's, and for a session that a command
   returned the number of that command after it. */
typedef struct {
    char text[24];
} O2nIpcName;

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
    uint32_t handles[8];             /* copies first; more are left out */
    const uint8_t *payload;          /* the raw data */
    size_t payload_size;             /* in bytes */
    uint32_t num_recv;               /* receive-static buffers */
    uint64_t recv_addr;              /* the first of them */
    uint64_t recv_size;              /* its length */
    uint8_t recv_mode;               /* how they are described */
    uint32_t recv_desc;              /* where the descriptor is */
} O2nIpcMsg;

/* How the gate sends a request, for those that the runtime makes itself while it answers
   one of the game's: they go the same way. */
typedef struct {
    uint32_t (*send)(void *ctx, uint32_t handle, void *msg, size_t cap);
    void *ctx;
    int trace;                       /* O2nTraceMode: lines about the game's request */
} O2nIpcSender;

/* One request on its way through this layer. */
typedef struct {
    uint32_t handle;                 /* the session */
    char name[sizeof(O2nIpcName)];
    /* the call and kind */
    uint8_t svc, kind; /* of the session (src/runtime/ipc_priv.h) */
    bool parsed;                     /* req is valid */
    O2nIpcMsg req;                   /* the request */
    bool sm_get;                     /* asks sm for a service */
    char sm_name[9];                 /* which one */
    int32_t sent_as;                 /* command actually sent */
    O2nIface iface;                  /* what is being talked to */
    bool local;                      /* answered by us */
    bool dump;                       /* log the raw message */
    bool aud_open;                   /* opens audio output */
    bool fs;                         /* goes to the file system, */
    bool queued;                     /* behind another request there */
    bool fs_get_size;                /* asks a file's size */
    bool told; /* the request was logged, so its answer is too */
    uint32_t local_kernel_rc;        /* result of a local answer */
    O2nIpcSender by;                 /* for requests of our own */
    uint32_t queued_us;              /* the gate: how long a queued request took */
    uint32_t result;                 /* the service's answer */
    uint32_t streak;                 /* failures in a row */
    uint64_t buf_off;                /* file offset of a read */
    uint64_t buf_addr;               /* the game's buffer */
    uint64_t buf_size;               /* and its length */
    uint64_t ldn_out;                /* output of a local play call */
    uint64_t ldn_out_size;           /* its length */
    void *scratch;                   /* memory to free after */
} O2nIpcCall;

/* Game data that the runtime serves as a storage of the file system. */
typedef struct {
    uint64_t size;                   /* bytes */
    /* reader */
    uint32_t (*read)(uint32_t slot, uint64_t offset, uint64_t addr, uint64_t size);
    uint32_t slot;                   /* handed to read */
} O2nIpcRomStorage;

typedef struct O2nIpcRoReq {
    uint32_t cmd;                    /* ro command */
    uint64_t arg[4];                 /* its arguments */
    uint64_t out;                    /* its result value */
} O2nIpcRoReq;

/* What the runtime lends this layer, and what the profile wants the game to be told. A
   function that is NULL is one the runtime does not have: the layer does without. */
typedef struct {
    /* the game's memory: may it be used, and mapping it before the kernel needs it */
    bool (*readable)(uint64_t addr, uint64_t size);
    bool (*writable)(uint64_t addr, uint64_t size);
    uint32_t (*commit)(uint64_t addr, uint64_t size);
    /* memory for as long as one request takes */
    void *(*borrow)(size_t align, size_t size);
    void (*give_back)(void *p);
    /* handles */
    uint32_t (*close)(uint32_t handle);
    uint32_t (*make_event)(bool signaled);
    /* the rest of the runtime */
    uint32_t (*ro)(O2nIpcRoReq *q);  /* does what ldr:ro would (ro.c) */
    uint64_t (*uptime_ms)(void);
    void (*focus_changed)(int focus);
    /* the profile */
    const char *language;            /* the game's; "" or NULL: the console's own */
    const char *system_language;     /* the console's, where it says another to the game */
    uint32_t rumble;                 /* percent; 0: as the game wants it */
    uint64_t local_comm_id;          /* for local wireless; 0: the game's */
} O2nIpcHost;

/* An object of a service that the game holds; handle 0: none. */
typedef struct {
    uint32_t handle, object;
} O2nIpcObject;

/* Since the start. */
typedef struct {
    uint64_t calls, failed;
    uint32_t distinct;               /* different commands */
    uint64_t fs_sent, fs_queued;     /* on the one fsp-srv session */
} O2nIpcTotals;

/* Before the game runs; everything known of an earlier one is forgotten. */
void o2n_ipc_start(const O2nIpcHost *host);

/* ---- messages ---- */
/* Takes a message apart; false if it is not one. An answer has the protocol of its request. */
bool o2n_ipc_parse_request(const void *msg, size_t cap, O2nIpcMsg *out);
bool o2n_ipc_parse_answer(const void *msg, size_t cap, bool tipc, O2nIpcMsg *out);
void o2n_ipc_set_recv_size(void *msg, const O2nIpcMsg *m, uint64_t size);
bool o2n_ipc_trim_file_read(uint32_t handle, void *msg, size_t cap); /* shorten a read */
/* Calls fn for each buffer of the message that is not empty, in the order the kernel has
   them; returns how many those were, or -1 if the message is cut short. */
typedef void O2nIpcBufferFn(void *ctx, uint64_t addr, uint64_t size);
int o2n_ipc_buffers(const void *msg, size_t cap, O2nIpcBufferFn *fn, void *ctx);

/* ---- the game's sessions ---- */
void o2n_ipc_opened(uint32_t handle, const char *name);
/* The game closes a handle. False: other references of it are left (clones of the file
   system's session share one), so it stays open. */
bool o2n_ipc_closing(uint32_t handle);
/* Hands over the handles of all sessions, at most max, and forgets them: the game is over. */
uint32_t o2n_ipc_abandon(uint32_t *handles, uint32_t max);
O2nIpcName o2n_ipc_name_of(uint32_t handle);
O2nIpcObject o2n_ipc_object_of(O2nIface iface);

/* ---- one request of the game ---- */
/* Reads it, changes what this console numbers otherwise, and answers what no service here
   has: true if so, with the answer in msg and the kernel's part in local_kernel_rc. Else
   the gate sends it. In both cases o2n_ipc_end comes next. */
bool o2n_ipc_request(O2nIpcCall *c, const O2nIpcSender *by, uint32_t handle, void *msg, size_t cap);
void o2n_ipc_end(O2nIpcCall *c, uint32_t kernel_rc, void *msg, size_t cap);

/* ---- what the runtime answers with ---- */
void o2n_ipc_set_bsd_tmem(uint32_t handle, uint64_t size);
void o2n_ipc_set_cloud_ca(const uint8_t *der, size_t size);
/* The names of the island service lead to this IPv4 address; false if it is none. */
bool o2n_ipc_set_cloud_host(const char *host);
/* the game's own files, and those of its add-ons */
void o2n_ipc_serve_rom(const O2nIpcRomStorage *rs);
void o2n_ipc_set_aoc_info(uint64_t app_id, uint64_t base_id);
void o2n_ipc_add_aoc(uint64_t data_id, const O2nIpcRomStorage *rs);

/* ---- reports ---- */
O2nIpcTotals o2n_ipc_totals(void);
/* The status lines: what was busiest since the last ones, the sessions if they changed, and
   how requests queued on the file system's. One thread. */
void o2n_ipc_log_status(void);
bool o2n_ipc_docked(void); /* what the game was last told */
