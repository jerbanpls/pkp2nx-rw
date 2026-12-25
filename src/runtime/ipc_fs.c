/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's files and modules: its one fsp-srv session, reads cut to what a
   file holds, the RomFS, add-on content (aoc:u) and ldr:ro. */

#include "ipc_priv.h"

#include "o2n/spin.h"

#define LU(x) ((unsigned long)(x))

/* --- one fsp-srv session --------------------------------------------------- */

/* Atmosphere's ams.mitm takes at most 61 fsp-srv sessions for all programs it
   sits in front of, and aborts when it cannot take one more; sm then waits
   for it and the console freezes. The Switch 2 SDK clones its session four
   times, which together with the launcher's leaves too few for hbmenu to
   start over the album. So clones of it get the same handle here: they would
   share its domain anyway, and the kernel queues requests from several threads
   on one session. The session counts these references. A close drops one, and
   the last one closes it. */
bool ipc_fs_clone(O2nIpcCall *c, void *msg, size_t cap)
{
    uint32_t extra = 0;
    if (cap < 64 || !ipc_sess_share(c->handle, &extra)) {
        return false;
    }
    ipc_answer(msg, cap, &(IpcAnswer){.handles = &c->handle, .moves = 1}); /* 48 bytes */
    c->local = true;
    if (ipc_first(O2N_IF_NONE, c->req.cmd, 8)) {
        O2N_INFO("ipc %s: clone (control %u) answered with the same session, so the game holds "
                 "one fsp-srv session in ams.mitm, not one per clone (%u extra references now)",
                 c->name, c->req.cmd, extra);
    }
    return true;
}

/* How often a request found another one on that session. */
static uint64_t g_sent, g_waited;
static uint32_t g_busy, g_wait_max_us;

bool o2n_ipc_fs_enter(void)
{
    const bool wait = __atomic_fetch_add(&g_busy, 1, __ATOMIC_RELAXED) > 0;
    __atomic_fetch_add(&g_sent, 1, __ATOMIC_RELAXED);
    if (wait) {
        __atomic_fetch_add(&g_waited, 1, __ATOMIC_RELAXED);
    }
    return wait;
}

void o2n_ipc_fs_leave(uint32_t waited_us)
{
    __atomic_fetch_sub(&g_busy, 1, __ATOMIC_RELAXED);
    uint32_t most = __atomic_load_n(&g_wait_max_us, __ATOMIC_RELAXED);
    while (most < waited_us &&
           !__atomic_compare_exchange_n(&g_wait_max_us, &most, waited_us, true, __ATOMIC_RELAXED,
                                        __ATOMIC_RELAXED)) {
    }
}

void o2n_ipc_fs_stats(uint64_t *sent, uint64_t *waited, uint32_t *longest_us)
{
    *longest_us = __atomic_exchange_n(&g_wait_max_us, 0, __ATOMIC_RELAXED);
    *waited = __atomic_load_n(&g_waited, __ATOMIC_RELAXED);
    *sent = __atomic_load_n(&g_sent, __ATOMIC_RELAXED);
}

/* --- reads into a buffer larger than the file ------------------------------ */

/* With lazy memory the gate maps every page of a request's buffers before the
   kernel sees them. A game may read a small file into a very large buffer:
   Pokopia reads its save into one sized for the largest save it allows, and
   the gate would map hundreds of MiB that the service never writes, at the
   moment the game's memory is fullest.
   The game asks a file its size (IFile GetSize, 4) before it reads. Those
   answers are kept per IFile object, and a Read (0) whose buffer is larger
   than what the file holds from its offset is told that smaller size, in the
   descriptor and in the argument. The service writes the same bytes and
   answers the same count.
   A kept size goes when its object is closed or its ID is handed out again.
   All go when the game writes to or resizes any file, as two objects may be
   the same file. A read with no size known stays as it is. */
#define SIZES 32u
#define TRIM_MIN (1u << 20) /* smaller buffers are mapped as they are */
#define READ_ARGS 24u       /* u32 option, u32 pad, s64 offset, s64 size */

typedef struct {
    uint32_t domain; /* 0: a free entry */
    uint32_t id;
    uint64_t size;
} FileSize;

static O2nSpin g_lock = O2N_SPIN_INIT;
static FileSize g_sizes[SIZES];
static uint32_t g_oldest;

static FileSize *size_find(uint32_t domain, uint32_t id)
{
    for (uint32_t k = 0; domain && k < SIZES; k++) {
        if (g_sizes[k].domain == domain && g_sizes[k].id == id) {
            return &g_sizes[k];
        }
    }
    return NULL;
}

static void size_keep(uint32_t session, uint32_t id, uint64_t size)
{
    const uint32_t domain = ipc_sess_domain(session);
    if (!domain) {
        return;
    }
    o2n_spin_lock(&g_lock);
    FileSize *e = size_find(domain, id);
    for (uint32_t k = 0; !e && k < SIZES; k++) {
        e = g_sizes[k].domain ? NULL : &g_sizes[k];
    }
    if (!e) {
        e = &g_sizes[g_oldest++ % SIZES];
    }
    *e = (FileSize){domain, id, size};
    o2n_spin_unlock(&g_lock);
}

static bool size_get(uint32_t session, uint32_t id, uint64_t *size)
{
    const uint32_t domain = ipc_sess_domain(session);
    o2n_spin_lock(&g_lock);
    const FileSize *e = size_find(domain, id);
    if (e) {
        *size = e->size;
    }
    o2n_spin_unlock(&g_lock);
    return e != NULL;
}

static void size_drop(uint32_t session, uint32_t id)
{
    const uint32_t domain = ipc_sess_domain(session);
    o2n_spin_lock(&g_lock);
    FileSize *e = size_find(domain, id);
    if (e) {
        e->domain = 0;
    }
    o2n_spin_unlock(&g_lock);
}

/* Before the request is sent, so before the file changes. */
void ipc_fs_begin(O2nIpcCall *c, const void *msg)
{
    if (c->iface != O2N_IF_FS_FILE || !ipc_is_command(c) || c->req.domain_cmd != 1) {
        return;
    }
    if (c->req.cmd == 4) {
        IpcShape s; /* a GetSize has nothing but the CMIF arguments */
        c->fs_get_size = ipc_shape(msg, 0x10, &s) && s.data == 8;
    } else if (c->req.cmd == 1 || c->req.cmd == 3) { /* Write, SetSize */
        o2n_spin_lock(&g_lock);
        o2n_memset(g_sizes, 0, sizeof(g_sizes));
        o2n_spin_unlock(&g_lock);
    }
}

/* resp: NULL if there is no answer to read. */
void ipc_fs_reply(const O2nIpcCall *c, uint32_t kernel_rc, const O2nIpcMsg *resp, uint32_t result)
{
    if (kernel_rc || c->local || c->kind != SESS_FS || !c->parsed || !c->req.domain) {
        return;
    }
    if (c->req.domain_cmd == 2) {
        size_drop(c->handle, c->req.object_id);
        return;
    }
    if (!resp || result || !ipc_is_command(c) || !resp->payload) {
        return;
    }
    if (resp->num_out_objects && resp->payload_size >= 4) {
        /* A new object under this ID. If it is not one the runtime follows (a
           directory, a storage) it must not be taken for the IFile that had
           the ID before, whose close may not have been seen. */
        const uint32_t id = o2n_rd32(resp->payload);
        size_drop(c->handle, id);
        const uint32_t cmd = c->sent_as >= 0 ? (uint32_t)c->sent_as : c->req.cmd;
        if (o2n_iface_cmd(c->iface, cmd).opens == O2N_IF_NONE) {
            ipc_obj_drop(c->handle, id);
        }
    } else if (c->fs_get_size && resp->payload_size >= 8) {
        const uint64_t size = o2n_rd64(resp->payload);
        if (!(size >> 63)) {
            size_keep(c->handle, c->req.object_id, size);
        }
    }
}

bool o2n_ipc_trim_file_read(uint32_t handle, void *msg, size_t cap)
{
    static uint32_t trims;
    O2nIpcMsg m;
    uint64_t file;
    if (ipc_sess_kind(handle) != SESS_FS || !ipc_args(msg, cap, &m, READ_ARGS) || !m.cmif ||
        m.control || m.domain_cmd != 1 || m.cmd != 0 || m.num_recv != 1 ||
        m.recv_size < TRIM_MIN || ipc_obj_get(handle, m.object_id, NULL) != O2N_IF_FS_FILE ||
        !size_get(handle, m.object_id, &file)) {
        return false;
    }
    uint8_t *arg = ipc_payload(msg, &m);
    const uint64_t offset = o2n_rd64(arg + 8), size = o2n_rd64(arg + 16);
    /* A file's size is below 2^63, so a negative offset fails here too. */
    if (size != m.recv_size || offset >= file || file - offset >= size) {
        return false;
    }
    const uint64_t held = file - offset;
    o2n_ipc_set_recv_size(msg, &m, held);
    o2n_wr64(arg + 16, held);
    const uint32_t n = __atomic_add_fetch(&trims, 1, __ATOMIC_RELAXED);
    if (n <= 8 || n % 256 == 0) {
        char name[O2N_IPC_NAME_MAX];
        o2n_ipc_handle_name(handle, name, sizeof(name));
        O2N_INFO("ipc %s.%u file read at 0x%lx: buffer of %lu KiB, the file holds %lu bytes "
                 "from there; only those are mapped (%u reads so far)",
                 name, m.object_id, LU(offset), LU(size >> 10), LU(held), n);
    }
    return true;
}

/* --- add-on content -------------------------------------------------------- */

static uint64_t g_app_id, g_aoc_base;
static struct {
    uint64_t id;
    const O2nIpcRomStorage *data;
} g_aoc[O2N_IPC_AOC_MAX];
static uint32_t g_aoc_n;

void o2n_ipc_set_aoc_info(uint64_t app_id, uint64_t base_id)
{
    g_app_id = app_id;
    g_aoc_base = base_id;
}

void o2n_ipc_add_aoc(uint64_t data_id, const O2nIpcRomStorage *rs)
{
    const uint32_t n = g_aoc_n;
    if (rs && n < O2N_IPC_AOC_MAX) {
        g_aoc[n].id = data_id;
        g_aoc[n].data = rs;
        __atomic_store_n(&g_aoc_n, n + 1, __ATOMIC_RELEASE);
    }
}

bool ipc_aoc_any(void)
{
    return __atomic_load_n(&g_aoc_n, __ATOMIC_ACQUIRE) != 0;
}

void ipc_aoc_reset(void)
{
    g_aoc_n = 0;
    g_app_id = g_aoc_base = 0;
}

static uint32_t (*g_event_maker)(bool signaled);

void o2n_ipc_set_event_maker(uint32_t (*make)(bool signaled))
{
    g_event_maker = make;
}

/* The game's list (a B buffer of u32): the add-ons from index `from`, as
   numbers above the base ID. Returns how many. */
static uint32_t aoc_list(const O2nIpcMsg *m, uint32_t have, uint32_t from, uint32_t most)
{
    uint32_t n = 0;
    if (!m->num_recv || !m->recv_addr || m->recv_size < 4) {
        return 0;
    }
    uint8_t *list = (uint8_t *)(uintptr_t)m->recv_addr;
    const uint64_t room = m->recv_size / 4;
    o2n_memset(list, 0, m->recv_size);
    for (uint64_t k = from; k < have && n < most && n < room; k++, n++) {
        o2n_wr32(list + 4 * n, (uint32_t)(g_aoc[k].id - g_aoc_base));
    }
    return n;
}

/* aoc:u, when the game has add-ons. The list never changes while it runs. */
bool ipc_aoc_command(O2nIpcCall *c, void *msg, size_t cap)
{
    O2nIpcMsg m;
    if (!ipc_args(msg, cap, &m, 0) || !m.cmif) {
        return false;
    }
    const uint8_t *arg = m.payload;
    const uint32_t cmd = m.cmd;
    uint8_t out[8] = {0};
    uint32_t event = 0;
    IpcAnswer a = {.data = out, .handles = &event};
    /* 0, 1 and 4 name the application first. */
    const uint32_t need = cmd == 0 ? 8 : cmd == 1 ? 16 : cmd == 3 || cmd == 4 ? 8 : 0;
    if (m.payload_size < need) {
        a.result = O2N_IPC_RC_UNKNOWN_COMMAND;
    } else {
        const uint32_t have = cmd <= 1 && o2n_rd64(arg) != g_app_id ? 0 : g_aoc_n;
        switch (cmd) {
        case 0: /* CountAddOnContentByApplicationId */
        case 2: /* CountAddOnContent */
            o2n_wr32(out, have);
            a.size = 4;
            break;
        case 1: /* ListAddOnContentByApplicationId */
            o2n_wr32(out, aoc_list(&m, have, o2n_rd32(arg + 8), o2n_rd32(arg + 12)));
            a.size = 4;
            break;
        case 3: /* ListAddOnContent */
            o2n_wr32(out, aoc_list(&m, have, o2n_rd32(arg), o2n_rd32(arg + 4)));
            a.size = 4;
            break;
        case 4: /* GetAddOnContentBaseIdByApplicationId */
            o2n_wr64(out, o2n_rd64(arg) + 0x1000);
            a.size = 8;
            break;
        case 5: /* GetAddOnContentBaseId */
            o2n_wr64(out, g_aoc_base);
            a.size = 8;
            break;
        case 6:   /* PrepareAddOnContentByApplicationId */
        case 7:   /* PrepareAddOnContent */
        case 11:  /* NotifyMountAddOnContent */
        case 12:  /* NotifyUnmountAddOnContent */
        case 50:  /* CheckAddOnContentMountStatus */
        case 200: /* SetRequiredAddOnContentsOnContentsAvailabilityTransition */
            break;
        case 8:  /* GetAddOnContentListChangedEvent */
        case 10: /* GetAddOnContentListChangedEventWithProcessId */
            event = g_event_maker ? g_event_maker(false) : 0;
            if (!event) {
                return false; /* the console's service answers */
            }
            a.copies = 1;
            break;
        case 9: /* GetAddOnContentLostErrorCode: none */
            a.size = 8;
            break;
        case 13: /* IsAddOnContentMountedForDebug: no */
            a.size = 4;
            break;
        default:
            /* The SDK also sends 100, 101, 110 (the shop's purchase events,
               the contents service) and 300 to 302: the console's service has
               them on this session. */
            if (ipc_first(O2N_IF_NONE, cmd, 8)) {
                O2N_INFO("ipc %s: aoc:u command %u goes to the console's service", c->name, cmd);
            }
            return false;
        }
    }
    if (ipc_first(O2N_IF_NONE, cmd, 9)) {
        O2N_INFO("ipc %s: aoc:u command %u answered here (%u add-on(s)): 0x%x", c->name, cmd,
                 g_aoc_n, a.result);
    }
    c->local = ipc_answer(msg, cap, &a);
    return c->local;
}

/* --- the RomFS ------------------------------------------------------------- */

static const O2nIpcRomStorage *g_rom;

void o2n_ipc_set_rom_storage(const O2nIpcRomStorage *rs)
{
    __atomic_store_n(&g_rom, rs, __ATOMIC_RELEASE);
}

bool ipc_rom_open(uint32_t cmd, const void *msg, size_t cap, uint8_t *tag, uint32_t *result)
{
    O2nIpcMsg m;
    if (cmd == 200) { /* OpenDataStorageByCurrentProcess */
        *tag = 0;
        return __atomic_load_n(&g_rom, __ATOMIC_ACQUIRE) != NULL;
    }
    if (cmd != 202 || !ipc_aoc_any() || !ipc_args(msg, cap, &m, 16) || !m.cmif) {
        return false;
    }
    /* OpenDataStorageByDataId: u8 storage, 7 bytes, u64 data ID */
    const uint64_t id = o2n_rd64(m.payload + 8);
    for (uint32_t k = 0; k < g_aoc_n; k++) {
        if (g_aoc[k].id == id) {
            *tag = (uint8_t)(k + 1);
            return true;
        }
    }
    *result = O2N_FS_RC_TARGET_NOT_FOUND;
    return false;
}

/* IStorage of a RomFS. The image's read function may use the thread's message
   buffer, so nothing is read from the request after it. */
bool ipc_rom_command(const O2nIpcCall *c, uint32_t cmd, const O2nIpcMsg *m, uint8_t *out,
                     uint32_t *size, uint32_t *result)
{
    static uint32_t lines;
    uint8_t tag;
    ipc_obj_get(c->handle, c->req.object_id, &tag);
    const O2nIpcRomStorage *rom = tag == 0          ? __atomic_load_n(&g_rom, __ATOMIC_ACQUIRE)
                                  : tag <= g_aoc_n ? g_aoc[tag - 1].data
                                                    : NULL;
    if (!rom) {
        return false;
    }
    if (cmd == 4) { /* GetSize */
        o2n_wr64(out, rom->size);
        *size = 8;
        return true;
    }
    if (cmd == 2) { /* Flush: nothing to write back */
        return true;
    }
    if (cmd != 0 || m->payload_size < 16) {
        return false;
    }
    /* Read: s64 offset, s64 size */
    const uint64_t off = o2n_rd64(m->payload), asked = o2n_rd64(m->payload + 8);
    const uint64_t to = m->recv_addr, room = m->num_recv ? m->recv_size : 0;
    const uint64_t n = asked < room ? asked : room;
    const uint32_t mode = m->recv_mode;
    if (!m->num_recv || !to) {
        *result = O2N_FS_RC_NULLPTR_ARGUMENT;
    } else if (off >> 63) {
        *result = O2N_FS_RC_INVALID_OFFSET;
    } else if (off > rom->size || n > rom->size - off) {
        *result = O2N_FS_RC_OUT_OF_RANGE;
    } else if (n) {
        *result = rom->read(rom->slot, off, to, n);
    }
    if (ipc_few(&lines, 16) || *result) {
        O2N_INFO("ipc %s.%u IStorage (RomFS) Read(0x%lx, 0x%lx) into 0x%lx (buffer 0x%lx, "
                 "mode %u) -> 0x%x",
                 c->name, c->req.object_id, LU(off), LU(n), LU(to), LU(room), mode, *result);
    }
    return true;
}

/* --- ldr:ro ---------------------------------------------------------------- */

/* The game's own modules. The SDK sends plain CMIF requests, each with the
   process ID and, as the first argument, 8 bytes in its place:
     0  MapManualLoadModuleMemory(nro, its size, bss, its size) -> address
     1  UnmapManualLoadModuleMemory(address)
     2  RegisterModuleInfo(nrr, its size)
     3  UnregisterModuleInfo(nrr)
     4  RegisterProcessHandle(copy handle: the process)
     10 RegisterProcessModuleInfo(nrr, its size, copy handle)
   The runtime's own loader (ro.c) serves them. The copied handles stay the
   game's, as nothing is sent. */
static const struct {
    uint8_t cmd, args;
    const char *name;
} k_ro[] = {
    {0, 4, "MapManualLoadModuleMemory"}, {1, 1, "UnmapManualLoadModuleMemory"},
    {2, 2, "RegisterModuleInfo"},        {3, 1, "UnregisterModuleInfo"},
    {4, 0, "RegisterProcessHandle"},     {10, 2, "RegisterProcessModuleInfo"},
};

static O2nIpcFn g_ro_serve;
static O2nIpcRunFn g_ro_run;
static uint32_t g_ro_timeout_ms;

void o2n_ipc_set_ro(O2nIpcFn serve, O2nIpcRunFn run, uint32_t timeout_ms)
{
    g_ro_run = run;
    g_ro_timeout_ms = timeout_ms;
    __atomic_store_n(&g_ro_serve, serve, __ATOMIC_RELEASE);
}

/* Fills q from the request and serves it. Returns why it cannot, or NULL. */
static const char *ro_serve(const O2nIpcCall *c, void *msg, size_t cap, int known, O2nIpcRoReq *q,
                            uint32_t *result)
{
    O2nIpcMsg m;
    if (known < 0) {
        return "a command ldr:ro does not have";
    }
    const uint32_t args = k_ro[known].args;
    if (!ipc_args(msg, cap, &m, 8 + 8 * args) || !m.send_pid) {
        return "the request lacks the process ID or arguments";
    }
    for (uint32_t k = 0; k < args; k++) {
        q->arg[k] = o2n_rd64(m.payload + 8 + 8 * k);
    }
    if (q->cmd == 4) {
        /* Nothing to do; one request goes to the system's ro all the same:
           control 3, QueryPointerBufferSize, which changes nothing there. */
        if (c->send && cap >= 0x40) {
            ipc_ask(msg, 5, 3, NULL);
            c->send(c->send_ctx, c->handle, msg, cap);
        }
        *result = 0;
        return NULL;
    }
    const O2nIpcFn serve = __atomic_load_n(&g_ro_serve, __ATOMIC_ACQUIRE);
    if (!serve || !g_ro_run) {
        return "no ldr:ro in the runtime";
    }
    *result = g_ro_run(serve, q, g_ro_timeout_ms);
    return NULL;
}

bool ipc_ro_command(O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t told;
    const uint32_t cmd = c->req.cmd;
    int known = -1;
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_ro); k++) {
        if (k_ro[k].cmd == cmd) {
            known = (int)k;
        }
    }
    const char *name = known < 0 ? "unknown" : k_ro[known].name;
    O2nIpcRoReq q;
    o2n_memset(&q, 0, sizeof(q));
    q.cmd = cmd;
    uint32_t rc = O2N_IPC_RC_UNKNOWN_COMMAND;
    const char *why = ro_serve(c, msg, cap, known, &q, &rc);
    uint8_t out[8];
    o2n_wr64(out, q.out);
    if (!ipc_answer(msg, cap,
                    &(IpcAnswer){.result = rc, .data = out, .size = cmd == 0 && !rc ? 8 : 0})) {
        return false;
    }
    c->local = true;
    if (!ipc_once(&told, 1u << (cmd < 31 ? cmd : 31)) && !rc) {
        return true;
    }
    if (why) {
        O2N_ERR("ipc %s command %u (%s): %s; answered with 0x%x", c->name, cmd, name, why, rc);
    } else {
        O2N_INFO("ipc %s command %u (%s, 0x%lx 0x%lx 0x%lx 0x%lx): answered by the runtime's "
                 "ldr:ro -> 0x%x%s",
                 c->name, cmd, name, LU(q.arg[0]), LU(q.arg[1]), LU(q.arg[2]), LU(q.arg[3]), rc,
                 cmd == 4 ? " (after one round trip to the system's ro)" : "");
    }
    return true;
}
