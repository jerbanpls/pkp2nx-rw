/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game's requests to the console's services. The gate calls, for each one:
     o2n_ipc_request  begin: what is asked, of whom
                      translate: changes what a Switch 1 numbers or lays out otherwise
                      local: answers here what no Switch 1 service has
     o2n_ipc_end      reads the answer: follows objects and sessions, logs */

#include "ipc_priv.h"

#include "o2n/config.h"

/* --- the game's memory ----------------------------------------------------- */

O2nIpcHost g_ipc_host;

bool ipc_can_read(uint64_t addr, uint64_t size)
{
    return g_ipc_host.readable && g_ipc_host.readable(addr, size);
}

bool ipc_can_write(uint64_t addr, uint64_t size)
{
    return g_ipc_host.writable && g_ipc_host.writable(addr, size);
}

void ipc_hex(char *out, const uint8_t *b, size_t n)
{
    static const char k_digits[] = "0123456789abcdef";
    for (size_t k = 0; k < n; k++) {
        *out++ = k_digits[b[k] >> 4];
        *out++ = k_digits[b[k] & 15];
        *out++ = ' ';
    }
    *out = 0;
}

/* Beginning and answering a request are not part of its frame: each gives its stack back, as
   the game's thread may have little left of its own. */
#define NOINLINE __attribute__((noinline))

/* --- begin ----------------------------------------------------------------- */

/* sm GetServiceHandle. Logged before it is sent: sm lets a request for a
   service that does not exist wait for ever, and a game that hangs there would
   otherwise leave no trace of what it asked for. */
static void sm_begin(O2nIpcCall *c)
{
    const bool plain = c->req.cmif && !c->req.control;
    if (c->req.cmd != 1 || !(c->req.tipc || plain) || c->req.payload_size < 8) {
        return;
    }
    c->sm_get = true;
    for (int k = 0; k < 8; k++) {
        const uint8_t ch = c->req.payload[k];
        c->sm_name[k] = !ch || (ch >= 0x20 && ch <= 0x7E) ? (char)ch : '?';
    }
    c->sm_name[8] = 0;
    O2N_INFO("ipc %s: the game asks for the service \"%s\"", c->name, c->sm_name);
}

/* The first GetApplicationFunctions (IApplicationProxy 20) is logged raw with
   its answer: an example of am's, to compare the runtime's own answers with. */
static uint8_t g_raw_request[64];

static void log_raw(const char *what, const uint8_t *b)
{
    char line[16 * 9 + 1];
    for (uint32_t k = 0; k < 16; k++) {
        o2n_snprintf(line + 9 * k, 10, "%08x ", o2n_rd32(b + 4 * k));
    }
    line[16 * 9 - 1] = 0;
    O2N_INFO("ipc GetApplicationFunctions, first 64 bytes of the %s: %s", what, line);
}

static void keep_raw(O2nIpcCall *c, const void *msg, size_t cap)
{
    static uint32_t once;
    if (c->iface == O2N_IF_AM_PROXY && c->req.cmd == 20 && cap >= 64 && ipc_once(&once, 1)) {
        o2n_memcpy(g_raw_request, msg, 64);
        c->dump = true;
    }
}

static NOINLINE void begin(O2nIpcCall *c, const O2nIpcSender *by, uint32_t handle, const void *msg,
                           size_t cap)
{
    IpcSess s;
    o2n_memset(c, 0, sizeof(*c));
    ipc_sess_get(handle, &s);
    o2n_memcpy(c->name, s.name, sizeof(c->name));
    c->by = *by;
    c->handle = handle;
    c->svc = s.svc;
    c->kind = s.kind;
    c->sent_as = -1;
    c->parsed = o2n_ipc_parse_request(msg, cap, &c->req);
    if (c->parsed) {
        if (c->svc == IPC_SVC_SM) {
            sm_begin(c);
        }
        if (c->req.domain && !c->req.control) {
            c->iface = ipc_obj_get(handle, c->req.object_id, NULL);
            if (c->req.domain_cmd == 1) {
                keep_raw(c, msg, cap);
                ipc_am_begin(c, msg, cap);
            } else if (c->req.domain_cmd == 2 && !ipc_local_id(c->req.object_id)) {
                /* Before it is sent: once the service has closed the object, the
                   next one, of another thread perhaps, can have its number. */
                ipc_obj_drop(handle, c->req.object_id);
            }
            ipc_fs_begin(c, msg);
        }
        ipc_net_begin(c, msg, cap);
        if (c->svc == IPC_SVC_HID || c->svc == IPC_SVC_HID_CHILD) {
            ipc_vib_begin(c, (void *)(uintptr_t)msg, cap);
        }
    }
    c->req.payload = NULL; /* msg changes from here on */
}

/* --- translate ------------------------------------------------------------- */

static void translate(O2nIpcCall *c, void *msg, size_t cap)
{
    if (c->sm_get) {
        if (o2n_strcmp(c->sm_name, "aud:u") == 0) {
            ipc_aud_open(c, msg, cap);
        }
        return;
    }
    if (c->svc == IPC_SVC_AUDREN || c->svc == IPC_SVC_RENDERER) {
        ipc_aud_translate(c, msg, cap);
    } else if (c->svc == IPC_SVC_CAPS) {
        ipc_caps_translate(c, msg, cap);
    } else {
        ipc_net_translate(c, msg, cap);
        if (ipc_is_command(c) && c->req.domain && c->req.domain_cmd == 1) {
            ipc_am_translate(c, msg, cap);
        }
    }
}

/* --- local answers: domain objects ----------------------------------------- */

/* What a domain object's command gets from here. The game's stack holds it, so it stays
   small. */
typedef struct {
    uint8_t data[16];
    uint32_t size;   /* of data */
    uint32_t result;
    uint32_t object; /* a new local object's ID; 0: none */
    uint32_t handle; /* for the game, which closes it; 0: none */
    O2nIface iface;  /* what that object is */
    uint8_t tag;     /* and which add-on */
} Answer;

static uint32_t command_sent(const O2nIpcCall *c)
{
    return c->sent_as >= 0 ? (uint32_t)c->sent_as : c->req.cmd;
}

/* Which fsp-srv open commands the game uses for its data, once each. */
static void log_fs_open(const O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap)
{
    O2nIpcMsg m;
    if (c->iface != O2N_IF_FS_PROXY || cmd < 200 || cmd >= 300 || !ipc_first(c->iface, cmd, 7)) {
        return;
    }
    if (ipc_args(msg, cap, &m, 16)) {
        O2N_INFO("ipc %s.%u fsp-srv command %u, arguments 0x%lx 0x%lx", c->name, c->req.object_id,
                 cmd, (unsigned long)o2n_rd64(m.payload), (unsigned long)o2n_rd64(m.payload + 8));
    } else {
        O2N_INFO("ipc %s.%u fsp-srv command %u", c->name, c->req.object_id, cmd);
    }
}

/* A command on an object that only the runtime has. */
static void local_object(const O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap, Answer *a)
{
    O2nIpcMsg m;
    bool done = false;
    if (ipc_args(msg, cap, &m, 0) && m.cmif) {
        uint32_t rc = 0;
        if (c->iface == O2N_IF_FS_ROM_STORAGE) {
            done = ipc_rom_command(c, cmd, &m, a->data, &a->size, &rc);
        } else if (c->iface == O2N_IF_AM_GFX_SCALING) {
            done = ipc_am_scaling(c, cmd, &m, a->data, &a->size);
        } else if (c->iface == O2N_IF_ACC_HOME_ASYNC) {
            done = ipc_cloud_async(cmd, a->data, &a->size, &a->handle);
        }
        if (done) {
            a->result = rc;
        }
    }
    if (!done && ipc_first(c->iface, cmd, 1)) {
        O2N_INFO("ipc %s.%u %s command %u: the runtime's own object does not know it (or its "
                 "arguments are wrong); answered with 0x%x",
                 c->name, c->req.object_id, o2n_iface(c->iface)->name, cmd, a->result);
    }
}

/* The command's answer is an object of the runtime's own. */
static void new_object(Answer *a)
{
    a->object = ipc_local_new();
    a->result = 0;
}

/* A command that the service has, but the runtime serves itself (the game's
   own RomFS). False: it goes to the service. */
static bool runtime_command(const O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap,
                            Answer *a)
{
    const char *iface = o2n_iface(c->iface)->name;
    uint32_t error = 0;
    if (ipc_rom_open(cmd, msg, cap, &a->tag, &error)) {
        new_object(a);
        O2N_INFO("ipc %s.%u %s command %u: answered by the runtime, local %s object 0x%x", c->name,
                 c->req.object_id, iface, cmd, o2n_iface(a->iface)->name, a->object);
        return true;
    }
    if (error) {
        a->result = error;
        return true;
    }
    if (ipc_first(c->iface, cmd, 5)) {
        O2N_INFO("ipc %s.%u %s command %u: the runtime has nothing to serve it with; sending it",
                 c->name, c->req.object_id, iface, cmd);
    }
    return false;
}

/* A command that only a Switch 2 has. */
static void switch2_command(const O2nIpcCall *c, uint32_t cmd, Answer *a)
{
    const char *iface = o2n_iface(c->iface)->name;
    const O2nIfaceDesc *opened = o2n_iface(a->iface);
    if (c->iface == O2N_IF_LDN_USER && cmd == 106) { /* as ipc_ldn_command */
        a->result = 0;
        if (ipc_first(c->iface, cmd, 0)) {
            O2N_INFO("ipc %s.%u local wireless command 106 (SetProtocol, Switch 2 "
                     "only): answered here",
                     c->name, c->req.object_id);
        }
    } else if (opened->local) {
        new_object(a);
        O2N_INFO("ipc %s.%u %s command %u is Switch 2 only: answered with a local %s object 0x%x", c->name,
                 c->req.object_id, iface, cmd, opened->name, a->object);
    } else if (ipc_first(c->iface, cmd, 0)) {
        O2N_INFO("ipc %s.%u %s command %u is Switch 2 only; not sent, answered with 0x%x", c->name,
                 c->req.object_id, iface, cmd, a->result);
    }
}

/* False: the request goes to the service. */
static bool object_command(const O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap,
                           Answer *a)
{
    const bool local = ipc_local_id(c->req.object_id);
    bool passes_local = false;
    for (uint32_t k = 0; k < c->req.num_in_objects && k < O2N_ARRAY_SIZE(c->req.in_objects); k++) {
        passes_local |= ipc_local_id(c->req.in_objects[k]);
    }
    log_fs_open(c, cmd, msg, cap);
    if (passes_local && !local) {
        if (ipc_first(c->iface, cmd, 3)) {
            O2N_ERR("ipc %s.%u %s command %u hands the service an object that only the runtime "
                    "has; not sent, answered with 0x%x",
                    c->name, c->req.object_id, o2n_iface(c->iface)->name, cmd, a->result);
        }
        return true;
    }
    if (local || o2n_iface(c->iface)->local) {
        local_object(c, cmd, msg, cap, a);
        return true;
    }
    if (c->iface == O2N_IF_NONE) {
        return false;
    }
    const O2nIfaceCmd known = o2n_iface_cmd(c->iface, cmd);
    a->iface = known.opens;
    switch (known.whose) {
    case O2N_CMD_RUNTIME:
        return runtime_command(c, cmd, msg, cap, a);
    case O2N_CMD_SWITCH2:
        switch2_command(c, cmd, a);
        return true;
    case O2N_CMD_UNCLASSIFIED:
        if (ipc_first(c->iface, cmd, 2)) {
            O2N_INFO("ipc %s.%u %s command %u is in none of the runtime's lists; sent as the "
                     "game made it",
                     c->name, c->req.object_id, o2n_iface(c->iface)->name, cmd);
        }
        return false;
    default:
        return false;
    }
}

/* True only with the answer in the message. */
static bool answer_object(const O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = command_sent(c);
    Answer a = {.result = O2N_IPC_RC_UNKNOWN_COMMAND};
    if (c->req.domain_cmd == 2) {
        /* A local object closes here. A real one is off the table (begin) and
           goes to the service. */
        if (!ipc_local_id(c->req.object_id)) {
            return false;
        }
        ipc_obj_drop(c->handle, c->req.object_id);
        a.result = 0;
    } else if (c->req.domain_cmd != 1 || !c->req.cmif || !object_command(c, cmd, msg, cap, &a)) {
        return false;
    }
    if (!ipc_answer_domain(msg, cap, a.result, a.data, a.size, a.object)) {
        return false;
    }
    if (a.handle) {
        ipc_answer_handle(msg, a.handle);
    }
    if (a.object) {
        ipc_obj_set(c->handle, a.object, a.iface, a.tag);
    }
    /* Sent for real, the moved handles would now be the service's. */
    for (uint32_t end = c->req.num_copy + c->req.num_move, k = c->req.num_copy; k < end; k++) {
        if (k < O2N_ARRAY_SIZE(c->req.handles)) {
            ipc_sess_drop(c->req.handles[k]);
            g_ipc_host.close(c->req.handles[k]);
        }
    }
    return true;
}

/* --- local answers --------------------------------------------------------- */

static NOINLINE bool local(O2nIpcCall *c, void *msg, size_t cap)
{
    if (!c->parsed) {
        return false;
    }
    if (c->req.type == 2) {
        /* Closing a shared session leaves it open for the other references
           (ipc_fs_clone). The game gets what a real close ends with. */
        c->local = ipc_sess_shared(c->handle) != 0;
        c->local_kernel_rc = c->local ? O2N_IPC_KERNEL_SESSION_CLOSED : 0;
        return c->local;
    }
    const bool cmif = c->req.cmif && !c->req.tipc, command = cmif && !c->req.control;
    const bool plain = command && !c->req.domain;
    c->fs = cmif && c->kind == SESS_FS;
    switch (cmif ? c->kind : SESS_PLAIN) {
    case SESS_FS:
        if (c->req.control && (c->req.cmd == 2 || c->req.cmd == 4)) { /* as in follow_session */
            return ipc_fs_clone(c, msg, cap);
        }
        break;
    case SESS_RO:
        if (plain) {
            return ipc_ro_command(c, msg, cap);
        }
        break;
    case SESS_PL:
        if (plain && c->req.cmd >= 2000) {
            return ipc_pl_command(c, msg, cap);
        }
        break;
    case SESS_AOC:
        if (plain) {
            return ipc_aoc_command(c, msg, cap);
        }
        break;
    case SESS_LDN:
        if (plain) {
            return ipc_ldn_command(c, msg, cap);
        }
        if (command) {
            if (ipc_first(O2N_IF_NONE, 106, 12)) {
                O2N_ERR("ipc %s: the game made its local wireless session a domain; the "
                        "runtime's Switch 2 answers there expect a plain one",
                        c->name);
            }
            return false;
        }
        break;
    case SESS_DNS:
        if (plain) {
            return ipc_dns_command(c, msg, cap);
        }
        if (command && ipc_first(O2N_IF_NONE, 0, 15)) {
            O2N_ERR("ipc %s: the game made its name lookup session a domain; the home server's "
                    "address there needs lines in the hosts file",
                    c->name);
        }
        break;
    case SESS_AUD:
        if (plain) {
            return ipc_aud_command(c, msg, cap);
        }
        if (c->req.control && c->req.cmd == 0 && ipc_first(O2N_IF_NONE, 0, 6)) {
            O2N_ERR("ipc %s: the game made its aud:u session a domain; the runtime's answers "
                    "there expect a plain one, so sound may be missing",
                    c->name);
        }
        break;
    default:
        break;
    }
    if (c->req.control || c->req.tipc || !c->req.domain) {
        return false;
    }
    c->local = answer_object(c, msg, cap);
    return c->local;
}

/* --- the request ----------------------------------------------------------- */

bool o2n_ipc_request(O2nIpcCall *c, const O2nIpcSender *by, uint32_t handle, void *msg, size_t cap)
{
    begin(c, by, handle, msg, cap);
    translate(c, msg, cap);
    if (local(c, msg, cap)) {
        return true;
    }
    if (c->fs) {
        c->queued = ipc_fs_enter();
    }
    return false;
}

/* --- end: what the answer hands out ---------------------------------------- */

static uint8_t kind_for(const O2nIpcCall *c)
{
    static const struct {
        const char *name;
        uint8_t kind;
    } k_kinds[] = {
        {"ldr:ro", SESS_RO}, {"pl:u", SESS_PL}, {"fsp-srv", SESS_FS}, {"aoc:u", SESS_AOC},
        {"sfdnsres", SESS_DNS}};
    if (c->aud_open) {
        return SESS_AUD;
    }
    for (unsigned k = 0; k < O2N_ARRAY_SIZE(k_kinds); k++) {
        if (o2n_strcmp(c->sm_name, k_kinds[k].name) == 0) {
            const uint8_t kind = k_kinds[k].kind;
            return (kind == SESS_AOC && !ipc_aoc_any()) || (kind == SESS_DNS && !ipc_dns_on())
                       ? SESS_PLAIN
                       : kind;
        }
    }
    return SESS_PLAIN;
}

/* A new session: named after the service, or "<parent>:<command>". */
static void follow_session(const O2nIpcCall *c, const O2nIpcMsg *resp)
{
    if (!resp->num_move) {
        return;
    }
    const uint32_t first = resp->num_copy < O2N_ARRAY_SIZE(resp->handles) ? resp->num_copy : 0;
    const uint32_t handle = resp->handles[first];
    if (c->sm_get) {
        o2n_ipc_opened(handle, c->sm_name);
        ipc_sess_set_kind(handle, kind_for(c));
        return;
    }
    if (resp->domain) {
        return;
    }
    char name[sizeof(O2nIpcName)];
    o2n_snprintf(name, sizeof(name), "%s:%u", c->name, c->req.cmd);
    o2n_ipc_opened(handle, name);
    if (!c->req.control) {
        if (c->svc == IPC_SVC_LDN && c->req.cmd == 0) {
            /* CreateUserLocalCommunicationService */
            ipc_sess_set_kind(handle, SESS_LDN);
        }
    } else if (c->req.cmd == 2 || c->req.cmd == 4) { /* CloneCurrentObject, ...Ex */
        ipc_domain_share(c->handle, handle);
        ipc_sess_set_kind(handle, c->kind);
    }
}

/* ConvertCurrentObjectToDomain: the answer is the ID that the session's own
   object has from now on. */
static void follow_root(const O2nIpcCall *c, const O2nIpcMsg *resp)
{
    const O2nIface iface = o2n_iface_root(c->name);
    const uint32_t domain = ipc_domain_make(c->handle), root = o2n_rd32(resp->payload);
    ipc_obj_set(c->handle, root, iface, 0);
    if (iface != O2N_IF_NONE) {
        O2N_INFO("ipc %s: domain %u, root object %u (%s)", c->name, domain, root,
                 o2n_iface(iface)->name);
    }
}

/* The objects that known commands return. They return nothing else, so the ID
   is the first word. One of the runtime's own is known already. A real object
   never gets an interface of the runtime's own: then the service answered what the runtime could not (fsp-srv 200
   without a RomFS), and the object is the service's. */
static void follow_object(const O2nIpcCall *c, const O2nIpcMsg *resp)
{
    const O2nIface child = o2n_iface_cmd(c->iface, command_sent(c)).opens;
    if (!o2n_iface(child)->local && !ipc_local_id(o2n_rd32(resp->payload))) {
        ipc_obj_set(c->handle, o2n_rd32(resp->payload), child, 0);
    }
}

/* --- end: the log ---------------------------------------------------------- */

static const char *form_of(const O2nIpcMsg *r)
{
    return r->tipc ? "tipc" : r->control ? "ctrl" : r->type == 2 ? "close" : r->cmif ? "cmif"
                                                                                     : "hipc";
}

/* The session, or the object behind it and what that is. */
static void who_answers(const O2nIpcCall *c, char *out, size_t size)
{
    const char *kind = c->iface != O2N_IF_NONE ? o2n_iface(c->iface)->name : "";
    if (c->req.domain) {
        o2n_snprintf(out, size, "%s.%u%s%s", c->name, c->req.object_id, *kind ? " " : "", kind);
    } else {
        o2n_strlcpy(out, c->name, size);
    }
}

/* A service that closes the session ends the close request with the kernel's
   "connection closed", which is no failure. The game still gets that result. */
static bool closed_as_asked(const O2nIpcCall *c, uint32_t kernel_rc)
{
    return c->parsed && c->req.type == 2 && kernel_rc == O2N_IPC_KERNEL_SESSION_CLOSED;
}

static void log_call(const O2nIpcCall *c, uint32_t kernel_rc, const O2nIpcMsg *resp, int level)
{
    char who[80], note[48] = "", got[48] = "";
    const bool drop = c->req.domain_cmd == 2;
    who_answers(c, who, sizeof(who));
    if (closed_as_asked(c, kernel_rc)) {
        o2n_log(level, "ipc %s close: the service closed the session, as asked (kernel 0x%x)",
                who, kernel_rc);
        return;
    }
    if (c->local) {
        o2n_strlcpy(note, drop ? " (close object, local)" : " (local)", sizeof(note));
    } else if (c->sent_as >= 0) {
        o2n_snprintf(note, sizeof(note), " (sent as %d)", c->sent_as);
    } else if (c->sm_get) {
        o2n_snprintf(note, sizeof(note), " \"%s\"", c->sm_name);
    } else if (drop) {
        o2n_strlcpy(note, " (close object)", sizeof(note));
    }
    const char *form = form_of(&c->req);
    if (kernel_rc) {
        o2n_log(level, "ipc %s %s %u%s: kernel 0x%x", who, form, c->req.cmd, note, kernel_rc);
    } else if (!resp) {
        o2n_log(level, "ipc %s %s %u%s: done (type %u)", who, form, c->req.cmd, note, c->req.type);
    } else {
        if (resp->num_copy || resp->num_move || resp->num_out_objects) {
            o2n_snprintf(got, sizeof(got), " [copy %u move %u obj %u]", resp->num_copy,
                         resp->num_move, resp->num_out_objects);
        }
        o2n_log(level, "ipc %s %s %u%s -> 0x%x%s", who, form, c->req.cmd, note, c->result, got);
    }
}

/* --- end ------------------------------------------------------------------- */

/* The answer in msg, or NULL if there is none that can be read. */
static const O2nIpcMsg *read_answer(const O2nIpcCall *c, const void *msg, size_t cap, O2nIpcMsg *r)
{
    return o2n_ipc_parse_answer(msg, cap, c->req.tipc, r) && (r->cmif || r->tipc) ? r : NULL;
}

/* A service's answer to the game: fixed where the game needs it otherwise,
   and what it hands out is followed. */
static const O2nIpcMsg *service_answer(O2nIpcCall *c, void *msg, size_t cap, O2nIpcMsg *r)
{
    const O2nIpcMsg *resp = r;
    const bool ok = !r->result, word = r->payload && r->payload_size >= 4;
    ipc_net_reply(c, msg, cap, resp, r->result);
    if (ok && r->domain && r->num_out_objects && word) {
        if (c->iface == O2N_IF_SSL_ROOT && ipc_is_command(c) &&
            (c->req.cmd == 0 || c->req.cmd == 100) &&
            ipc_ssl_context(c, msg, cap, o2n_rd32(r->payload))) {
            resp = read_answer(c, msg, cap, r);
        }
        if (resp) {
            follow_object(c, resp);
        }
    }
    return resp;
}

/* Every request of the game comes to an end here, whoever has answered it, with what the
   kernel said to the send (or the local answer in its place). */
void o2n_ipc_end(O2nIpcCall *c, uint32_t kernel_rc, void *msg, size_t cap)
{
    O2nIpcMsg r;
    const O2nIpcMsg *resp = NULL;
    if (c->fs && !c->local) {
        ipc_fs_leave(c->queued ? c->queued_us : 0);
    }
    ipc_caps_done(c); /* the send was all that a borrowed buffer was for */
    c->result = kernel_rc;
    if (!kernel_rc && c->parsed && c->req.type != 2) {
        resp = read_answer(c, msg, cap, &r);
        if (resp) {
            c->result = resp->result;
            if (ipc_cloud_fix(c, msg, cap, resp, &c->result)) {
                resp = read_answer(c, msg, cap, &r);
            }
        }
    }
    const uint32_t result = c->result;
    ipc_vib_end(c, resp, result, c->by.trace != O2N_TRACE_OFF);
    if (resp && !result && c->req.control && c->req.cmd == 0 && resp->payload &&
        resp->payload_size >= 4) {
        follow_root(c, resp);
    }
    if (resp && !c->local) {
        resp = service_answer(c, msg, cap, &r);
    }
    ipc_fs_reply(c, kernel_rc, resp, result);
    ipc_am_reply(c, msg, resp, result);
    if (c->dump) {
        log_raw("request", g_raw_request);
        if (!kernel_rc) {
            log_raw("response", msg);
        }
    }
    if (resp && !result && !c->local) {
        follow_session(c, resp);
    }
    if (!kernel_rc) {
        ipc_am_end(c, resp, result);
    }

    const bool fail = result && !closed_as_asked(c, kernel_rc);
    const IpcCount was = ipc_count(c, fail);
    c->streak = was.streak;
    if (c->by.trace != O2N_TRACE_OFF &&
        (c->by.trace == O2N_TRACE_ALL || was.calls < 3 || (fail && was.fails < 6))) {
        /* The first use of a command always shows. */
        log_call(c, kernel_rc, resp,
                 fail || was.calls == 0 ? O2N_LOG_INFO : O2N_LOG_DEBUG);
    }
}

/* --- the start ------------------------------------------------------------- */

void o2n_ipc_start(const O2nIpcHost *host)
{
    g_ipc_host = *host;
    if (!host->rumble) {
        g_ipc_host.rumble = 100;
    }
    ipc_sess_reset();
    ipc_aoc_reset();
    ipc_am_languages(host->language, host->system_language);
    if (g_ipc_host.rumble != 100) {
        O2N_INFO("vibration: rumble strength x%u.%02u (vibration_gain %u%%), capped at full",
                 g_ipc_host.rumble / 100, g_ipc_host.rumble % 100, g_ipc_host.rumble);
    }
    if (host->local_comm_id) {
        O2N_INFO("local wireless: LocalCommunicationId 0x%016lx in place of the default",
                 (unsigned long)host->local_comm_id);
    }
}
