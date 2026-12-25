/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* What the runtime remembers of the game's sessions: their names and kinds,
   the domain objects it follows, and how often each command was sent. */

#include "ipc_priv.h"

#include "o2n/spin.h"

#define SESS_MAX 512u /* a power of two */
#define OBJ_MAX 256u  /* room for the file systems and files the game holds open */
#define SEEN_MAX 128u
#define KEY_MAX 4096u /* a power of two */
#define KEY_LABEL 40

typedef struct {
    char name[sizeof(O2nIpcName)];
    /* 0: no domain. Clones of a domain session share its domain and so its
       object IDs: the game may use any of them. */
    uint32_t domain;
    uint16_t extra; /* references to it beyond the first (ipc_fs_clone) */
    uint8_t kind, svc;
} Sess;

typedef struct {
    uint32_t domain; /* 0: a free entry */
    uint32_t id;
    uint8_t iface, tag;
} Obj;

typedef struct {
    uint64_t key; /* 0: a free entry */
    uint32_t calls, fails, streak;
    uint32_t told; /* calls at the last status line */
    char label[KEY_LABEL];
} Key;

static O2nSpin g_lock = O2N_SPIN_INIT;
/* The handles lie apart from the rest, so a search reads 2 KiB at most. Most
   searches read one entry: an open handle's low bits are its place in the
   process's handle table, and g_hint has the slot last found for them. */
static uint32_t g_handle[SESS_MAX]; /* 0: a free slot */
static uint16_t g_hint[SESS_MAX];
static Sess g_sess[SESS_MAX]; /* the slots of g_handle */
static uint32_t g_domains;
static Obj g_objs[OBJ_MAX];
static uint32_t g_locals;
static uint32_t g_seen[SEEN_MAX], g_seen_n;
static Key g_keys[KEY_MAX]; /* open addressing by the key's low bits */
static uint32_t g_key_n;
static uint64_t g_calls, g_fails;

static void lock(void)
{
    o2n_spin_lock(&g_lock);
}

static void unlock(void)
{
    o2n_spin_unlock(&g_lock);
}

/* --- sessions (the lock is held) ------------------------------------------- */

static Sess *sess_find(uint32_t handle)
{
    uint16_t *hint = &g_hint[handle & (SESS_MAX - 1)];
    if (!handle) {
        return NULL;
    }
    if (g_handle[*hint] == handle) {
        return &g_sess[*hint];
    }
    for (uint32_t k = 0; k < SESS_MAX; k++) {
        if (g_handle[k] == handle) {
            *hint = (uint16_t)k;
            return &g_sess[k];
        }
    }
    return NULL;
}

/* The handle's entry, or a new empty one. NULL: the table is full. */
static Sess *sess_make(uint32_t handle)
{
    Sess *s = sess_find(handle);
    for (uint32_t k = 0; !s && k < SESS_MAX; k++) {
        if (!g_handle[k]) {
            g_handle[k] = handle;
            s = &g_sess[k];
            o2n_memset(s, 0, sizeof(*s));
        }
    }
    return s;
}

static uint32_t domain_of(uint32_t handle)
{
    const Sess *s = sess_find(handle);
    return s ? s->domain : 0;
}

static bool starts(const char *s, const char *with)
{
    return o2n_strncmp(s, with, o2n_strlen(with)) == 0;
}

static uint8_t svc_of(const char *name)
{
    static const struct {
        const char *name;
        uint8_t svc;
    } k_exact[] = {
        {"sm:", IPC_SVC_SM},
        {"audren:u", IPC_SVC_AUDREN},
        {"audren:u:0", IPC_SVC_RENDERER},
        {"audren:u:3", IPC_SVC_RENDERER},
        {"caps:su", IPC_SVC_CAPS},
        {"hid", IPC_SVC_HID},
        {"ldn:u", IPC_SVC_LDN},
    };
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_exact); k++) {
        if (o2n_strcmp(name, k_exact[k].name) == 0) {
            return k_exact[k].svc;
        }
    }
    return starts(name, "bsd:") ? IPC_SVC_BSD : starts(name, "hid") ? IPC_SVC_HID_CHILD
                                                                    : IPC_SVC_OTHER;
}

/* --- sessions -------------------------------------------------------------- */

void o2n_ipc_opened(uint32_t handle, const char *name)
{
    if (!handle) {
        return;
    }
    lock();
    Sess *s = sess_make(handle);
    if (s) {
        /* Known already: its close was not seen, and this is another session. */
        o2n_memset(s, 0, sizeof(*s));
        o2n_strlcpy(s->name, name, sizeof(s->name));
        s->svc = svc_of(s->name);
    }
    unlock();
}

void ipc_sess_get(uint32_t handle, IpcSess *out)
{
    lock();
    const Sess *s = sess_find(handle);
    if (s) {
        o2n_memcpy(out->name, s->name, sizeof(out->name));
        out->svc = s->svc;
        out->kind = s->kind;
    }
    unlock();
    if (!s) {
        o2n_snprintf(out->name, sizeof(out->name), "h%x", handle);
        out->svc = IPC_SVC_OTHER;
        out->kind = SESS_PLAIN;
    }
}

O2nIpcName o2n_ipc_name_of(uint32_t handle)
{
    IpcSess s;
    O2nIpcName name;
    ipc_sess_get(handle, &s);
    o2n_memcpy(name.text, s.name, sizeof(name.text));
    return name;
}

void ipc_sess_set_kind(uint32_t handle, uint8_t kind)
{
    lock();
    Sess *s = sess_find(handle);
    if (s) {
        s->kind = kind;
    }
    unlock();
}

uint8_t ipc_sess_kind(uint32_t handle)
{
    lock();
    const Sess *s = sess_find(handle);
    const uint8_t kind = s ? s->kind : SESS_PLAIN;
    unlock();
    return kind;
}

bool ipc_sess_share(uint32_t handle, uint32_t *extra)
{
    lock();
    Sess *s = sess_find(handle);
    const bool ok = s && s->extra < UINT16_MAX;
    if (ok) {
        *extra = ++s->extra;
    }
    unlock();
    return ok;
}

uint32_t ipc_sess_shared(uint32_t handle)
{
    lock();
    const Sess *s = sess_find(handle);
    const uint32_t extra = s ? s->extra : 0;
    unlock();
    return extra;
}

uint32_t ipc_sess_sm(void)
{
    uint32_t handle = 0;
    lock();
    for (uint32_t k = 0; k < SESS_MAX && !handle; k++) {
        if (g_handle[k] && g_sess[k].svc == IPC_SVC_SM) {
            handle = g_handle[k];
        }
    }
    unlock();
    return handle;
}

uint32_t ipc_sess_domain(uint32_t handle)
{
    lock();
    const uint32_t domain = domain_of(handle);
    unlock();
    return domain;
}

bool ipc_domain_open(uint32_t domain)
{
    bool open = false;
    lock();
    for (uint32_t k = 0; k < SESS_MAX && domain && !open; k++) {
        open = g_handle[k] && g_sess[k].domain == domain;
    }
    unlock();
    return open;
}

uint32_t ipc_domain_make(uint32_t handle)
{
    uint32_t domain = 0;
    lock();
    Sess *s = sess_make(handle);
    if (s) {
        if (!s->name[0]) {
            o2n_snprintf(s->name, sizeof(s->name), "h%x", handle); /* as ipc_sess_get */
        }
        if (!s->domain) {
            s->domain = ++g_domains;
        }
        domain = s->domain;
    }
    unlock();
    return domain;
}

void ipc_domain_share(uint32_t parent, uint32_t clone)
{
    lock();
    const uint32_t domain = domain_of(parent);
    Sess *s = sess_find(clone);
    if (s && domain) {
        s->domain = domain;
    }
    unlock();
}

/* The lock is held. */
static void sess_remove(Sess *s)
{
    const uint32_t domain = s->domain;
    g_handle[s - g_sess] = 0;
    s->domain = 0;
    bool last = domain != 0;
    for (uint32_t k = 0; k < SESS_MAX && last; k++) {
        last = !(g_handle[k] && g_sess[k].domain == domain);
    }
    for (uint32_t k = 0; k < OBJ_MAX && last; k++) {
        if (g_objs[k].domain == domain) {
            g_objs[k].domain = 0;
        }
    }
}

void ipc_sess_drop(uint32_t handle)
{
    lock();
    Sess *s = sess_find(handle);
    if (s) {
        sess_remove(s);
    }
    unlock();
}

bool o2n_ipc_closing(uint32_t handle)
{
    lock();
    Sess *s = sess_find(handle);
    const bool shared = s && s->extra;
    if (shared) {
        s->extra--;
    } else if (s) {
        sess_remove(s);
    }
    unlock();
    return !shared;
}

uint32_t o2n_ipc_abandon(uint32_t *handles, uint32_t max)
{
    uint32_t n = 0;
    lock();
    for (uint32_t k = 0; k < SESS_MAX && n < max; k++) {
        if (g_handle[k]) {
            handles[n++] = g_handle[k];
            g_handle[k] = 0;
        }
    }
    o2n_memset(g_objs, 0, sizeof(g_objs));
    unlock();
    return n;
}

/* The length of a session's name without the ":<command>" parts that name
   clones and the sessions that commands return ("audren:u:0" is "audren:u"). */
static size_t service_len(const char *name)
{
    size_t len = o2n_strlen(name), k = len;
    while (k > 1) {
        const char c = name[--k];
        if (c == ':' && k + 1 < len) {
            len = k;
        } else if (c < '0' || c > '9') {
            break;
        }
    }
    return len;
}

/* How many sessions the game holds with each service, as text; returns how many in all. */
static uint32_t census(char *out, size_t size)
{
    enum { NAMES = 64 };
    static struct {
        char name[sizeof(O2nIpcName)];
        uint32_t n;
    } svc[NAMES];
    uint32_t used = 0, all = 0, more = 0;
    lock();
    for (uint32_t k = 0; k < SESS_MAX; k++) {
        if (!g_handle[k]) {
            continue;
        }
        char name[sizeof(O2nIpcName)];
        o2n_strlcpy(name, g_sess[k].name, sizeof(name));
        name[service_len(name)] = 0;
        all++;
        uint32_t i = 0;
        while (i < used && o2n_strcmp(svc[i].name, name) != 0) {
            i++;
        }
        if (i == NAMES) {
            more++;
            continue;
        }
        if (i == used) {
            o2n_strlcpy(svc[used].name, name, sizeof(name));
            svc[used++].n = 0;
        }
        svc[i].n++;
    }
    unlock();
    size_t at = 0;
    out[0] = 0;
    for (uint32_t i = 0; i < used && at + 1 < size; i++) {
        at += (size_t)o2n_snprintf(out + at, size - at, "%s%s %u", i ? ", " : "", svc[i].name,
                                   svc[i].n);
    }
    if (more && at + 1 < size) {
        o2n_snprintf(out + at, size - at, ", %u more", more);
    }
    return all;
}

/* --- objects --------------------------------------------------------------- */

bool ipc_local_id(uint32_t id)
{
    return id > O2N_IPC_LOCAL_ID_BASE && id <= O2N_IPC_LOCAL_ID_BASE + 0xFFFFu;
}

uint32_t ipc_local_new(void)
{
    const uint32_t n = __atomic_add_fetch(&g_locals, 1, __ATOMIC_RELAXED) & 0xFFFFu;
    return O2N_IPC_LOCAL_ID_BASE + (n ? n : 1);
}

/* An object by its ID; the runtime's own IDs are the same in every domain.
   The lock is held. */
static Obj *obj_find(uint32_t domain, uint32_t id)
{
    const bool local = ipc_local_id(id);
    for (uint32_t k = 0; k < OBJ_MAX; k++) {
        Obj *o = &g_objs[k];
        if (o->id == id && o->domain && (local || o->domain == domain)) {
            return o;
        }
    }
    return NULL;
}

void ipc_obj_set(uint32_t handle, uint32_t id, O2nIface iface, uint8_t tag)
{
    if (iface == O2N_IF_NONE) {
        return;
    }
    lock();
    const uint32_t domain = domain_of(handle);
    Obj *o = domain ? obj_find(domain, id) : NULL;
    for (uint32_t k = 0; domain && !o && k < OBJ_MAX; k++) {
        o = g_objs[k].domain ? NULL : &g_objs[k];
    }
    if (o) {
        *o = (Obj){domain, id, (uint8_t)iface, tag};
    }
    unlock();
    if (domain && !o) {
        O2N_ERR("ipc: all %u places for domain objects are taken; object %u (%s) is not followed, "
                "and Switch 2 commands to it go out unchanged",
                OBJ_MAX, id,
                o2n_iface(iface)->name);
    }
}

O2nIface ipc_obj_get(uint32_t handle, uint32_t id, uint8_t *tag)
{
    lock();
    const Obj *o = obj_find(domain_of(handle), id);
    const O2nIface iface = o ? (O2nIface)o->iface : O2N_IF_NONE;
    if (tag) {
        *tag = o ? o->tag : 0;
    }
    unlock();
    return iface;
}

void ipc_obj_drop(uint32_t handle, uint32_t id)
{
    lock();
    Obj *o = obj_find(domain_of(handle), id);
    if (o) {
        o->domain = 0;
    }
    unlock();
}

O2nIpcObject o2n_ipc_object_of(O2nIface iface)
{
    O2nIpcObject found = {0, 0};
    lock();
    for (uint32_t k = 0; k < OBJ_MAX && !found.handle; k++) {
        const Obj *o = &g_objs[k];
        if (!o->domain || o->iface != iface || ipc_local_id(o->id)) {
            continue;
        }
        for (uint32_t s = 0; s < SESS_MAX && !found.handle; s++) {
            if (g_handle[s] && g_sess[s].domain == o->domain) {
                found = (O2nIpcObject){g_handle[s], o->id};
            }
        }
    }
    unlock();
    return found;
}

/* --- counts ---------------------------------------------------------------- */

bool ipc_first(O2nIface iface, uint32_t cmd, uint32_t what)
{
    const uint32_t key = (uint32_t)iface << 24 | what << 20 | (cmd & 0xFFFFFu);
    bool first = true;
    lock();
    for (uint32_t k = 0; k < g_seen_n && first; k++) {
        first = g_seen[k] != key;
    }
    if (first && g_seen_n < SEEN_MAX) {
        g_seen[g_seen_n++] = key;
    }
    unlock();
    return first;
}

/* A command of one session name (and object). Never 0. */
static uint64_t key_of(const char *name, const O2nIpcMsg *req)
{
    const uint64_t odd = 0x9E3779B97F4A7C15ull;
    uint64_t h = (uint64_t)req->cmd << 32 | (req->domain ? req->object_id : UINT32_MAX);
    h = (h ^ h >> 29) * odd;
    h ^= req->type | (uint64_t)req->tipc << 32 | (uint64_t)req->control << 33;
    for (; *name; name++) {
        h = (h ^ h >> 32) * odd + (uint8_t)*name;
    }
    h ^= h >> 32;
    return h ? h : 1;
}

/* The entry of a key, a new one if needed. NULL: the table is as full as it
   may get. The lock is held. */
static Key *key_find(uint64_t key, const O2nIpcCall *c)
{
    Key *e = &g_keys[key & (KEY_MAX - 1)];
    while (e->key && e->key != key) {
        e = e + 1 < g_keys + KEY_MAX ? e + 1 : g_keys;
    }
    if (e->key) {
        return e;
    }
    if (g_key_n >= KEY_MAX / 4 * 3) {
        return NULL;
    }
    e->key = key;
    g_key_n++;
    const char *form = c->req.tipc ? "tipc " : c->req.control && !c->req.domain ? "control " : "";
    if (c->req.domain) {
        o2n_snprintf(e->label, sizeof(e->label), "%s.%u %s%u", c->name, c->req.object_id, form,
                     c->req.cmd);
    } else {
        o2n_snprintf(e->label, sizeof(e->label), "%s %s%u", c->name, form, c->req.cmd);
    }
    return e;
}

IpcCount ipc_count(const O2nIpcCall *c, bool fail)
{
    const uint64_t key = key_of(c->name, &c->req);
    IpcCount was = {UINT32_MAX, UINT32_MAX, 0}; /* no room: as if seen before */
    lock();
    g_calls++;
    g_fails += fail;
    Key *e = key_find(key, c);
    if (e) {
        e->streak = fail ? e->streak + 1 : 0;
        was = (IpcCount){e->calls, e->fails, e->streak};
        e->calls++;
        e->fails += fail;
    }
    unlock();
    return was;
}

O2nIpcTotals o2n_ipc_totals(void)
{
    O2nIpcTotals t;
    lock();
    t.calls = g_calls;
    t.failed = g_fails;
    t.distinct = g_key_n;
    unlock();
    ipc_fs_count(&t);
    return t;
}

static void log_busiest(void)
{
    enum { TOP = 3 };
    struct {
        char label[KEY_LABEL];
        uint32_t n;
    } top[TOP + 1]; /* the last one only makes room for a shift */
    uint32_t total = 0;
    for (int i = 0; i <= TOP; i++) {
        o2n_strlcpy(top[i].label, i ? "-" : "", sizeof(top[i].label));
        top[i].n = 0;
    }
    lock();
    for (uint32_t k = 0; k < KEY_MAX; k++) {
        Key *e = &g_keys[k];
        const uint32_t n = e->calls - e->told;
        if (!n) {
            continue;
        }
        e->told = e->calls;
        total += n;
        int at = TOP;
        for (; at > 0 && n > top[at - 1].n; at--) {
            top[at].n = top[at - 1].n;
            o2n_memcpy(top[at].label, top[at - 1].label, KEY_LABEL);
        }
        top[at].n = n;
        o2n_memcpy(top[at].label, e->label, KEY_LABEL);
    }
    unlock();
    if (!total) {
        O2N_INFO("status: the game sent no service requests since the last line");
        return;
    }
    O2N_INFO("status: %u service requests since the last line, most of them: %s (%u), %s (%u), "
             "%s (%u)",
             total, top[0].label, top[0].n, top[1].n ? top[1].label : "-", top[1].n,
             top[2].n ? top[2].label : "-", top[2].n);
}

void o2n_ipc_log_status(void)
{
    static char census0[512];
    static uint64_t sent0;
    char now[sizeof(census0)];
    log_busiest();
    const uint32_t open = census(now, sizeof(now));
    if (o2n_strcmp(now, census0) != 0) {
        o2n_strlcpy(census0, now, sizeof(census0));
        O2N_INFO("status: game sessions: %u open: %s", open, now);
    }
    O2nIpcTotals t;
    ipc_fs_count(&t);
    const uint32_t longest = ipc_fs_take_longest();
    if (t.fs_sent != sent0) {
        sent0 = t.fs_sent;
        O2N_INFO("status: file system session: %lu requests so far, %lu of them had to queue "
                 "behind another one (the longest of those took %u us since the "
                 "last line)",
                 (unsigned long)t.fs_sent, (unsigned long)t.fs_queued, longest);
    }
}

void ipc_sess_reset(void)
{
    lock();
    o2n_memset(g_handle, 0, sizeof(g_handle));
    o2n_memset(g_objs, 0, sizeof(g_objs));
    o2n_memset(g_keys, 0, sizeof(g_keys));
    g_domains = g_locals = g_seen_n = g_key_n = 0;
    g_calls = g_fails = 0;
    unlock();
}
