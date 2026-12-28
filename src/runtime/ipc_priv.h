/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Shared by the ipc_*.c units: the game's requests to the console's services.
     ipc.c        one request from begin to end, and who answers it
     ipc_msg.c    the message format: reading it, buffers, writing answers
     ipc_table.c  sessions, domain objects, counts
     ipc_am.c     am: library applets, messages, language, save sizes
     ipc_media.c  sound, album, vibration, fonts
     ipc_fs.c     game files: RomFS, add-ons, read sizes, shared session, ldr:ro
     ipc_net.c    local wireless, sockets, account and certificates
     ipc_dns.c    the island server's names
   All of it runs on game threads: no SIMD, no lock held over a send, and no C
   library, so no large initialised local either (it becomes a memset call). */
#pragma once

#include "o2n/ipc.h"
#include "o2n/log.h"
#include "o2n/util.h"

#define IPC_TLS_BYTES 0x100u /* a thread's message buffer */

/* --- log helpers ----------------------------------------------------------- */

/* True the first time for each bit. */
static inline bool ipc_once(uint32_t *seen, uint32_t bit)
{
    if (__atomic_load_n(seen, __ATOMIC_RELAXED) & bit) {
        return false;
    }
    return !(__atomic_fetch_or(seen, bit, __ATOMIC_RELAXED) & bit);
}

/* True for the first `most` calls. */
static inline bool ipc_few(uint32_t *n, uint32_t most)
{
    return __atomic_load_n(n, __ATOMIC_RELAXED) < most &&
           __atomic_fetch_add(n, 1, __ATOMIC_RELAXED) < most;
}

/* --- messages (ipc_msg.c) -------------------------------------------------- */

/* Buffer kinds in the order they have in a message. */
enum { IPC_X = 0, IPC_A, IPC_B, IPC_W, IPC_C, IPC_KINDS };

/* Where everything in a message is. Only the header (and the special header's
   first word) is known to lie inside the message. */
typedef struct {
    uint32_t type;
    bool pid;
    uint8_t copies, moves;
    uint8_t count[IPC_KINDS];
    uint32_t handles;       /* offset of the handles */
    uint32_t at[IPC_KINDS]; /* offset of each kind's first descriptor */
    uint32_t data, data_end;
} IpcShape;

typedef struct {
    uint64_t addr, size;
    uint8_t mode;
} IpcBuf;

bool ipc_shape(const void *msg, size_t cap, IpcShape *s);
/* Reads descriptor n of a kind; *at gets its offset. False if there is none,
   or if it does not fit in the message. */
bool ipc_buf(const void *msg, size_t cap, const IpcShape *s, unsigned kind, unsigned n,
             IpcBuf *out, uint32_t *at);
/* Points the A, B or W descriptor at d to other memory; its mode stays. */
void ipc_buf_move(uint8_t *d, uint64_t addr, uint64_t size);
/* o2n_ipc_buffers for the kinds first..last. */
int ipc_walk(const void *msg, size_t cap, unsigned first, unsigned last,
             O2nIpcBufferFn *fn, void *ctx);

/* A request's arguments, if it parses and has at least `least` bytes of them. */
static inline bool ipc_args(const void *msg, size_t cap, O2nIpcMsg *m, size_t least)
{
    return o2n_ipc_parse_request(msg, cap, m) && m->payload &&
           m->payload_size >= least;
}

/* The same bytes, writable. */
static inline uint8_t *ipc_payload(void *msg, const O2nIpcMsg *m)
{
    return (uint8_t *)msg + (m->payload - (const uint8_t *)msg);
}

/* What an answer carries. Handles: copies first, then moves. */
typedef struct {
    uint32_t result;
    const void *data;
    uint32_t size; /* a multiple of 4 */
    const uint32_t *handles;
    uint32_t copies, moves;
} IpcAnswer;

bool ipc_answer(void *msg, size_t cap, const IpcAnswer *a);
bool ipc_answer_domain(void *msg, size_t cap, uint32_t result, const void *data, uint32_t size,
                       uint32_t object);
/* Adds a copied handle to what ipc_answer_domain wrote. */
void ipc_answer_handle(void *msg, uint32_t handle);

/* A plain CMIF request (type 4) or control request (type 5). */
void ipc_ask(void *msg, uint32_t type, uint32_t cmd, const uint32_t *arg);
/* Sends msg on the session and reads the answer: 0, or the kernel's or the
   service's result. c->by.send must be set. */
uint32_t ipc_call(const O2nIpcCall *c, uint32_t session, void *msg, size_t cap, bool tipc,
                  O2nIpcMsg *answer);

/* --- sessions and objects (ipc_table.c) ------------------------------------ */

/* Which service a session's name stands for; set when the session is named. */
typedef enum {
    IPC_SVC_OTHER = 0,
    IPC_SVC_SM,         /* "sm:" */
    IPC_SVC_AUDREN,     /* "audren:u", the renderer manager */
    IPC_SVC_RENDERER,   /* "audren:u:0", "audren:u:3": a renderer */
    IPC_SVC_CAPS,       /* "caps:su" */
    IPC_SVC_HID,        /* "hid" */
    IPC_SVC_HID_CHILD,  /* any other name that starts with "hid" */
    IPC_SVC_BSD,        /* "bsd:..." */
    IPC_SVC_LDN,        /* "ldn:u" */
} IpcSvc;

/* Sessions whose commands are (partly) answered here. Clones keep the kind. */
enum {
    SESS_PLAIN = 0,
    SESS_AUD, /* "aud:u", the Switch 2 audio entry */
    SESS_RO,  /* "ldr:ro" */
    SESS_PL,  /* "pl:u" */
    SESS_FS,  /* "fsp-srv" */
    SESS_AOC, /* "aoc:u", with add-ons installed */
    SESS_LDN, /* the local wireless service */
    SESS_DNS, /* "sfdnsres", with a home server set */
};

typedef struct {
    char name[sizeof(O2nIpcName)];
    uint8_t svc;  /* IpcSvc */
    uint8_t kind; /* SESS_* */
} IpcSess;

void ipc_sess_get(uint32_t handle, IpcSess *out);
/* A session that is gone. A domain's objects go with the last that shares it. */
void ipc_sess_drop(uint32_t handle);
void ipc_sess_reset(void); /* and the counts */
void ipc_sess_set_kind(uint32_t handle, uint8_t kind);
uint8_t ipc_sess_kind(uint32_t handle);
uint32_t ipc_sess_domain(uint32_t handle);
/* References to a session beyond the first (ipc_fs.c). */
bool ipc_sess_share(uint32_t handle, uint32_t *extra);
uint32_t ipc_sess_shared(uint32_t handle);
/* The game's sm session, or 0. */
uint32_t ipc_sess_sm(void);
/* The session became a domain: its token, a new one the first time. */
uint32_t ipc_domain_make(uint32_t handle);
/* Whether a session of it is left; 0 is no domain. */
bool ipc_domain_open(uint32_t domain);
void ipc_domain_share(uint32_t parent, uint32_t clone);

bool ipc_local_id(uint32_t id);
/* A new ID for an object that only the runtime knows. */
uint32_t ipc_local_new(void);
void ipc_obj_set(uint32_t handle, uint32_t id, O2nIface iface, uint8_t tag);
O2nIface ipc_obj_get(uint32_t handle, uint32_t id, uint8_t *tag);
void ipc_obj_drop(uint32_t handle, uint32_t id);

/* True the first time for this (interface, command, what); what < 16. */
bool ipc_first(O2nIface iface, uint32_t cmd, uint32_t what);

typedef struct {
    uint32_t calls, fails; /* before this one */
    uint32_t streak;       /* failures in a row, this one included */
} IpcCount;
IpcCount ipc_count(const O2nIpcCall *c, bool fail);

/* --- what the runtime lends (ipc.c) ----------------------------------------- */

extern O2nIpcHost g_ipc_host; /* set once, before the game runs */

/* --- the game's memory ----------------------------------------------------- */

bool ipc_can_read(uint64_t addr, uint64_t size);
bool ipc_can_write(uint64_t addr, uint64_t size);
/* "xx xx ..." with a space after each byte; out holds 3 * n + 1. */
void ipc_hex(char *out, const uint8_t *b, size_t n);

/* --- the services ---------------------------------------------------------- */

/* A domain request with a command, for a followed object. */
static inline bool ipc_is_command(const O2nIpcCall *c)
{
    return c->parsed && c->req.cmif && !c->req.control;
}

/* ipc_am.c */
void ipc_am_languages(const char *game, const char *console);
void ipc_am_begin(O2nIpcCall *c, const void *msg, size_t cap);
void ipc_am_translate(O2nIpcCall *c, void *msg, size_t cap);
bool ipc_am_scaling(const O2nIpcCall *c, uint32_t cmd, const O2nIpcMsg *m, uint8_t *out,
                    uint32_t *size);
void ipc_am_reply(const O2nIpcCall *c, void *msg, const O2nIpcMsg *resp, uint32_t result);
void ipc_am_end(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result);

/* ipc_media.c */
void ipc_aud_open(O2nIpcCall *c, void *msg, size_t cap);
void ipc_aud_translate(O2nIpcCall *c, void *msg, size_t cap);
bool ipc_aud_command(O2nIpcCall *c, void *msg, size_t cap);
void ipc_caps_translate(O2nIpcCall *c, void *msg, size_t cap);
void ipc_caps_done(O2nIpcCall *c);
void ipc_vib_begin(const O2nIpcCall *c, void *msg, size_t cap);
void ipc_vib_end(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result, bool trace);
bool ipc_pl_command(O2nIpcCall *c, void *msg, size_t cap);

/* ipc_fs.c */
/* Around a request that goes to fsp-srv: true if another one is there already, and then how
   long it took. */
bool ipc_fs_enter(void);
void ipc_fs_leave(uint32_t queued_us);
void ipc_fs_count(O2nIpcTotals *t);
uint32_t ipc_fs_take_longest(void); /* microseconds, since the last call */
void ipc_fs_begin(O2nIpcCall *c, const void *msg);
void ipc_fs_reply(const O2nIpcCall *c, uint32_t kernel_rc, const O2nIpcMsg *resp,
                  uint32_t result);
bool ipc_fs_clone(O2nIpcCall *c, void *msg, size_t cap);
/* Can fsp-srv 200 (tag 0) or 202 (tag: the add-on's) be served here? Returns
   false if not; *result is then set if the answer is an error. */
bool ipc_rom_open(uint32_t cmd, const void *msg, size_t cap, uint8_t *tag, uint32_t *result);
bool ipc_rom_command(const O2nIpcCall *c, uint32_t cmd, const O2nIpcMsg *m, uint8_t *out,
                     uint32_t *size, uint32_t *result);
bool ipc_aoc_any(void);
void ipc_aoc_reset(void);
bool ipc_aoc_command(O2nIpcCall *c, void *msg, size_t cap);
bool ipc_ro_command(O2nIpcCall *c, void *msg, size_t cap);

/* ipc_dns.c */
bool ipc_dns_on(void); /* a home server is set */
bool ipc_dns_command(O2nIpcCall *c, void *msg, size_t cap);

/* ipc_net.c */
void ipc_net_begin(O2nIpcCall *c, const void *msg, size_t cap);
void ipc_net_translate(O2nIpcCall *c, void *msg, size_t cap);
bool ipc_ldn_command(O2nIpcCall *c, void *msg, size_t cap);
/* Rewrites an account or certificate answer in msg; then sets *result. */
bool ipc_cloud_fix(O2nIpcCall *c, void *msg, size_t cap, const O2nIpcMsg *resp, uint32_t *result);
/* A command of the runtime's IAsyncContext, which is done from the start. */
bool ipc_cloud_async(uint32_t cmd, uint8_t *out, uint32_t *size, uint32_t *handle);
void ipc_net_reply(O2nIpcCall *c, const void *msg, size_t cap, const O2nIpcMsg *resp,
                   uint32_t result);
/* Before a new ssl context goes to the game. True if msg was used (and put
   back). */
bool ipc_ssl_context(O2nIpcCall *c, void *msg, size_t cap, uint32_t context);
