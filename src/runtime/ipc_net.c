/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Playing together: local wireless (ldn), sockets (bsd) and the account and
   certificate answers a self-hosted Cloud Islands server needs. */

#include "ipc_priv.h"

#define LU(x) ((unsigned long)(x))
#define NO_ANSWER 0xFFFFFFFFu

/* A request of our own goes out in the game's message buffer, whose contents
   come back afterwards. */
typedef struct {
    uint8_t b[IPC_TLS_BYTES];
    uint32_t n;
} Saved;

static void save_msg(Saved *s, const void *msg, size_t cap)
{
    s->n = cap < sizeof(s->b) ? (uint32_t)cap : (uint32_t)sizeof(s->b);
    o2n_memcpy(s->b, msg, s->n);
}

static void restore_msg(const Saved *s, void *msg)
{
    o2n_memcpy(msg, s->b, s->n);
}

/* Sends msg on the game's session. *rc: the service's result, NO_ANSWER if
   there is none. Returns the kernel's result. */
static uint32_t send_ours(const O2nIpcCall *c, void *msg, size_t cap, O2nIpcMsg *r, uint32_t *rc)
{
    const uint32_t kernel = c->by.send(c->by.ctx, c->handle, msg, cap);
    const bool ok = !kernel && o2n_ipc_parse_answer(msg, cap, false, r) && r->cmif;
    *rc = ok ? r->result : NO_ANSWER;
    return kernel;
}

/* --- local wireless -------------------------------------------------------- */

/* The commands whose arguments and answers say who finds whom: GetNetworkInfo,
   Scan, ScanPrivate, CreateNetwork, CreateNetworkPrivate, SetAdvertiseData,
   Connect, ConnectPrivate. Each is logged a few times. */
static bool ldn_is_logged(uint32_t cmd)
{
    return cmd == 1 || cmd == 102 || cmd == 103 || cmd == 202 || cmd == 203 || cmd == 206 ||
           cmd == 302 || cmd == 303;
}

/* The network info the game's buffer holds: network ID, address, name,
   channel, link level, type. */
static void ldn_log_network(const O2nIpcCall *c)
{
    char line[3 * 32 + 1];
    if (c->ldn_out_size < 0x60 || !ipc_can_read(c->ldn_out, 0x60)) {
        return;
    }
    for (uint32_t at = 0; at < 0x60; at += 32) {
        ipc_hex(line, (const uint8_t *)(uintptr_t)c->ldn_out + at, 32);
        O2N_INFO("ipc   network info +0x%02x: %s", at, line);
    }
}

static void ldn_buffer(void *ctx, uint64_t addr, uint64_t size)
{
    O2nIpcCall *c = ctx;
    O2N_INFO("ipc %s: buffer of 0x%lx bytes", c->name, LU(size));
    if (size > c->ldn_out_size) {
        c->ldn_out = addr;
        c->ldn_out_size = size;
    }
}

static void ldn_log(O2nIpcCall *c, const void *msg, size_t cap, bool reply)
{
    static uint32_t lines[512];
    const uint32_t cmd = c->req.cmd;
    O2nIpcMsg m;
    /* About six calls of each: a request and its answer both count. */
    if (!ldn_is_logged(cmd) || !ipc_few(&lines[cmd], 12) ||
        !(reply ? o2n_ipc_parse_answer(msg, cap, false, &m)
                : o2n_ipc_parse_request(msg, cap, &m)) ||
        !m.payload) {
        return;
    }
    const uint32_t n = m.payload_size < 0xC0 ? (uint32_t)m.payload_size : 0xC0;
    O2N_INFO("ipc %s local wireless command %u %s, 0x%lx bytes of arguments:", c->name, cmd,
             reply ? "reply" : "request", LU(m.payload_size));
    for (uint32_t at = 0; at < n; at += 32) {
        char line[3 * 32 + 1];
        ipc_hex(line, m.payload + at, n - at < 32 ? n - at : 32);
        O2N_INFO("ipc   +0x%02x: %s", at, line);
    }
    if (!reply) {
        o2n_ipc_buffers(msg, cap, ldn_buffer, c);
    }
    if (reply ? cmd == 1 || cmd == 102 : cmd == 302) {
        ldn_log_network(c);
    }
}

/* A Switch 2 build leaves the default ID (all ones) in the filter of Scan and
   ScanPrivate and in CreateNetwork's settings; a Switch 1 game puts its own
   there. Written in here, both sides name the same one and find each other. */
static void ldn_put_id(const O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t lines;
    const uint32_t cmd = c->req.cmd;
    const uint32_t at = cmd == 102 || cmd == 103 ? 0x08 : cmd == 202 ? 0x78 : 0;
    O2nIpcMsg m;
    if (!g_ipc_host.local_comm_id || !at || !ipc_args(msg, cap, &m, at + 8) ||
        o2n_rd64(m.payload + at) != UINT64_MAX) {
        return;
    }
    o2n_wr64(ipc_payload(msg, &m) + at, g_ipc_host.local_comm_id);
    if (ipc_few(&lines, 20)) {
        O2N_INFO("ipc %s: local wireless command %u: default ID replaced by 0x%016lx", c->name,
                 cmd, LU(g_ipc_host.local_comm_id));
    }
}

/* To join, the Switch 2 SDK scans, closes the station (301), opens it again
   (300) and connects (302). A Switch 1 wants a Scan in the same station
   session (else 2203-0065). So a Connect with no Scan since the OpenStation
   is preceded by the game's last Scan, whose answer goes to a buffer of ours. */
static Saved g_scan; /* n: 0 before the first Scan */
static bool g_need_scan;
static uint8_t g_scan_out[0x6C00] __attribute__((aligned(0x1000)));

/* Points a request's output buffers at g_scan_out. Returns how many. */
static int scan_to_ours(uint8_t *msg, size_t cap)
{
    const uint64_t to = (uint64_t)(uintptr_t)g_scan_out;
    IpcShape s;
    IpcBuf buf;
    uint32_t at;
    int n = 0;
    if (!ipc_shape(msg, cap, &s)) {
        return -1;
    }
    for (uint32_t k = 0; k < s.count[IPC_B]; k++) {
        if (!ipc_buf(msg, cap, &s, IPC_B, k, &buf, &at)) {
            return -1;
        }
        if (buf.size) {
            ipc_buf_move(msg + at, to, buf.size < sizeof(g_scan_out) ? buf.size
                                                                    : sizeof(g_scan_out));
            n++;
        }
    }
    for (uint32_t k = 0; k < s.count[IPC_C]; k++) {
        if (!ipc_buf(msg, cap, &s, IPC_C, k, &buf, &at)) {
            return -1;
        }
        if (buf.size) {
            const uint64_t size = buf.size < sizeof(g_scan_out) ? buf.size : sizeof(g_scan_out);
            o2n_wr32(msg + at, (uint32_t)to);
            o2n_wr32(msg + at + 4, (uint32_t)(to >> 32 & 0xFFFFu) | (uint32_t)size << 16);
            n++;
        }
    }
    return n;
}

static void ldn_scan_first(const O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd;
    if (cmd == 300) {
        g_need_scan = true;
    } else if (cmd == 102) {
        save_msg(&g_scan, msg, cap);
        g_need_scan = false;
    }
    if (cmd != 302 || !g_need_scan || !g_scan.n || !c->by.send || cap < g_scan.n) {
        return;
    }
    g_need_scan = false;
    Saved connect;
    save_msg(&connect, msg, cap);
    restore_msg(&g_scan, msg);
    uint32_t kernel = NO_ANSWER, rc = NO_ANSWER, found = 0;
    const int moved = scan_to_ours(msg, g_scan.n);
    if (moved > 0) {
        O2nIpcMsg r;
        kernel = send_ours(c, msg, cap, &r, &rc);
        if (rc != NO_ANSWER && r.payload_size >= 2) {
            found = r.payload[0] | (uint32_t)r.payload[1] << 8;
        }
    }
    restore_msg(&connect, msg);
    O2N_INFO("ipc %s: local wireless Connect after OpenStation with no Scan since: scanned "
             "again first (%d buffer(s) moved, kernel 0x%x, result 0x%x, %u network(s))",
             c->name, moved, kernel, rc, found);
}

/* The plain form of the local wireless service. The Switch 2 SDK's Initialize
   sends SetProtocol (106) and gives up if it fails. Switch 1 firmware has no
   such command, and one protocol: success. The rest goes to the console. */
bool ipc_ldn_command(O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd;
    if (ipc_first(O2N_IF_NONE, cmd, 13)) {
        O2N_INFO("ipc %s: local wireless command %u%s", c->name, cmd,
                 cmd == 106 ? " (SetProtocol, Switch 2 only): answered here" : "");
    }
    c->local = cmd == 106 && ipc_answer(msg, cap, &(IpcAnswer){0});
    return c->local;
}

/* --- sockets --------------------------------------------------------------- */

#define BSD_LINES 24u

static uint32_t g_bsd_lines[32];
static uint32_t g_bsd_tmem; /* transfer memory for the socket client; 0: none */
static uint64_t g_bsd_tmem_size;

void o2n_ipc_set_bsd_tmem(uint32_t handle, uint64_t size)
{
    g_bsd_tmem = handle;
    g_bsd_tmem_size = size;
}

/* Socket, RecvFrom, Send, SendTo, Bind, Connect, SetSockOpt: logged a few
   times each, with the start of their buffers (addresses). */
static bool bsd_is_logged(const O2nIpcCall *c)
{
    const uint32_t logged = 1u << 2 | 1u << 9 | 1u << 10 | 1u << 11 | 1u << 13 | 1u << 14 |
                            1u << 21;
    return c->svc == IPC_SVC_BSD && ipc_is_command(c) && c->req.cmd < 32 &&
           (logged >> c->req.cmd & 1);
}

static void bsd_buffer(void *ctx, uint64_t addr, uint64_t size)
{
    const O2nIpcCall *c = ctx;
    const uint32_t n = size < 16 ? (uint32_t)size : 16;
    char line[3 * 16 + 1];
    line[0] = 0;
    if (ipc_can_read(addr, n)) {
        ipc_hex(line, (const uint8_t *)(uintptr_t)addr, n);
    }
    O2N_INFO("ipc %s socket %u buffer 0x%lx bytes: %s", c->name, c->req.cmd, LU(size), line);
}

static void bsd_log_request(O2nIpcCall *c, const void *msg, size_t cap)
{
    char line[3 * 16 + 1];
    /* RecvFrom is only logged when something arrived. */
    if (!bsd_is_logged(c) || c->req.cmd == 9 || !c->req.payload ||
        !ipc_few(&g_bsd_lines[c->req.cmd], BSD_LINES)) {
        return;
    }
    c->told = true;
    ipc_hex(line, c->req.payload, c->req.payload_size < 16 ? c->req.payload_size : 16);
    O2N_INFO("ipc %s socket command %u request: %s", c->name, c->req.cmd, line);
    o2n_ipc_buffers(msg, cap, bsd_buffer, c);
}

static void bsd_log_reply(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result)
{
    if (!bsd_is_logged(c) || !resp->payload || resp->payload_size < 8) {
        return;
    }
    const int ret = (int)o2n_rd32(resp->payload), err = (int)o2n_rd32(resp->payload + 4);
    if (c->req.cmd == 9 ? ret > 0 && ipc_few(&g_bsd_lines[9], BSD_LINES) : c->told) {
        O2N_INFO("ipc %s socket command %u reply: result 0x%x, ret %d, errno %d", c->name,
                 c->req.cmd, result, ret, err);
    }
}

/* The Switch 2 SDK registers its socket client with command 36. On a Switch 1
   that is a stub which returns 0: the client has no buffers and SendTo fails
   with EMSGSIZE. So a session's first 36 is preceded by the Switch 1's own
   RegisterClient (0) on the same object, as a Switch 1 game sends it: private
   transfer memory, so that a fixed UDP port does not collide with the
   system's sockets. The game's 36 then goes out unchanged. A refused one is
   tried again at the next 36, and so is one for a new session once that of the
   registered client is closed: the memory is only one client's at a time. */
static void bsd_register(const O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t client; /* the domain that is registered; 0: none */
    const uint32_t domain_id = ipc_sess_domain(c->handle);
    O2nIpcMsg m;
    IpcShape s;
    if (c->req.cmd != 36 || !c->by.send || cap < 0x80 || !ipc_args(msg, cap, &m, 0) ||
        !m.send_pid || !ipc_shape(msg, cap, &s) || m.num_in_objects ||
        ipc_domain_open(__atomic_load_n(&client, __ATOMIC_RELAXED))) {
        return;
    }
    const uint32_t version = m.payload_size >= 4 ? o2n_rd32(m.payload) : 0;
    if (!g_bsd_tmem || !version) {
        O2N_ERR("ipc %s: socket client: no transfer memory or config version (0x%x); not "
                "registered, game sockets will not send",
                c->name, version);
        return;
    }
    /* LibraryConfigData: version, TCP send and receive buffers and their
       limits, UDP send and receive buffers, socket buffer efficiency; then 8
       bytes for the process ID and the memory's size. */
    const uint32_t config[8] = {version, 0x8000, 0x10000, 0, 0, 0x2400, 0xA500, 2};
    Saved game;
    save_msg(&game, msg, cap);
    const uint8_t *domain = game.b + (m.payload - (const uint8_t *)msg) - 32;
    uint8_t *b = msg;
    o2n_memset(b, 0, 0x80);
    o2n_wr32(b, s.type);
    o2n_wr32(b + 4, 1u << 31 | 24); /* data words: 16 bytes of alignment + 80 */
    o2n_wr32(b + 8, 1 | 1 << 1);    /* the process ID (12 to 19) and one copy handle */
    o2n_wr32(b + 20, g_bsd_tmem);
    o2n_memcpy(b + 32, domain, 32); /* the game's domain and CMIF headers */
    b[34] = 16 + 0x30;
    b[35] = 0;
    o2n_wr32(b + 56, 0); /* RegisterClient */
    o2n_memcpy(b + 64, config, sizeof(config));
    o2n_wr64(b + 104, g_bsd_tmem_size);
    O2nIpcMsg r;
    uint32_t rc;
    const uint32_t kernel = send_ours(c, msg, cap, &r, &rc);
    const uint32_t out = rc != NO_ANSWER && r.payload_size >= 4 ? o2n_rd32(r.payload) : NO_ANSWER;
    restore_msg(&game, msg);
    if (!kernel && !rc && !out) {
        __atomic_store_n(&client, domain_id, __ATOMIC_RELAXED);
        O2N_INFO("ipc %s: socket client registered with Switch 1 command 0 (config version "
                 "%u, own transfer memory 0x%lx bytes)",
                 c->name, version, LU(g_bsd_tmem_size));
    } else {
        O2N_ERR("ipc %s: socket client: Switch 1 command 0 refused (kernel 0x%x, result 0x%x, "
                "out %d); game sockets will not send",
                c->name, kernel, rc, (int)out);
    }
}

/* --- Cloud Islands: whose account ---------------------------------------- */

static uint64_t g_account; /* 0: not asked yet */
static uint64_t g_user;    /* made from the user whose account the game opened */

/* GetBaasAccountManagerForApplication (101): the user's 16 bytes. */
static void note_user(const O2nIpcCall *c)
{
    if (c->iface == O2N_IF_ACC_ROOT && ipc_is_command(c) && c->req.cmd == 101 && c->req.payload &&
        c->req.payload_size >= 16) {
        g_user = o2n_fnv64(O2N_FNV64_INIT, c->req.payload, 16);
    }
}

/* --- both: before and after a send ----------------------------------------- */

void ipc_net_begin(O2nIpcCall *c, const void *msg, size_t cap)
{
    if (c->iface == O2N_IF_LDN_USER && c->req.cmif) {
        ldn_log(c, msg, cap, false);
    }
    note_user(c);
    bsd_log_request(c, msg, cap);
}

void ipc_net_translate(O2nIpcCall *c, void *msg, size_t cap)
{
    if (!ipc_is_command(c)) {
        return;
    }
    if (c->iface == O2N_IF_LDN_USER) {
        ldn_put_id(c, msg, cap);
        ldn_scan_first(c, msg, cap);
    } else if (c->svc == IPC_SVC_BSD && c->req.domain_cmd == 1) {
        bsd_register(c, msg, cap);
    }
}

void ipc_net_reply(O2nIpcCall *c, const void *msg, size_t cap, const O2nIpcMsg *resp,
                   uint32_t result)
{
    if (c->iface == O2N_IF_LDN_USER && ipc_is_command(c) && c->req.cmd != 206) {
        ldn_log(c, msg, cap, true);
    }
    bsd_log_reply(c, resp, result);
}

/* --- Cloud Islands: the account -------------------------------------------- */

/* On a console that cannot reach the maker's servers, fetching an account's ID
   token fails (2123-0011) and the game's online menus stop there. A server on
   the home network needs no such token, only something that tells consoles
   apart. So the failed fetches report success, the token is an unsigned one
   whose "sub" is this console's own account ID (GetAccountId), and the
   membership check says 1. A profile with no account linked has no such ID:
   it gets one that is made from the console's own ID of that user, and so
   stays the same.
   Only with the home server's certificate on the card: without it the account
   answers are the console's own, whatever they are. */
#define CLOUD_LINES 4u

static uint32_t base64_url(const uint8_t *in, uint32_t n, char *out)
{
    static const char k_digits[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    uint32_t held = 0, bits = 0, len = 0;
    for (uint32_t k = 0; k < n; k++) {
        held = held << 8 | in[k];
        for (bits += 8; bits >= 6; bits -= 6) {
            out[len++] = k_digits[held >> (bits - 6) & 63];
        }
    }
    if (bits) {
        out[len++] = k_digits[held << (6 - bits) & 63];
    }
    return len;
}

/* {"alg":"none","typ":"JWT"} . {"sub":"<account>"} . (no signature) */
static uint32_t account_token(char out[96])
{
    static const char k_header[] = "eyJhbGciOiJub25lIiwidHlwIjoiSldUIn0.";
    char claims[32];
    const int n = o2n_snprintf(claims, sizeof(claims), "{\"sub\":\"%016lx\"}", LU(g_account));
    uint32_t len = sizeof(k_header) - 1;
    o2n_memcpy(out, k_header, len);
    len += base64_url((const uint8_t *)claims, (uint32_t)n, out + len);
    out[len++] = '.';
    return len;
}

/* Answers with success and, if wanted, one word. */
static bool cloud_answer(void *msg, size_t cap, uint32_t *result, const uint32_t *word)
{
    *result = 0;
    return ipc_answer_domain(msg, cap, 0, word, word ? 4 : 0, 0);
}

/* Asks for the account's ID on the game's own object; 0: there is none. msg
   comes back as it was. */
static uint64_t ask_account(const O2nIpcCall *c, void *msg, size_t cap)
{
    uint64_t id = 0;
    if (!c->by.send || cap < 0x60) {
        return 0;
    }
    Saved game;
    O2nIpcMsg r;
    uint32_t rc;
    save_msg(&game, msg, cap);
    uint8_t *b = msg;
    ipc_ask(b + 16, 0, 1, NULL); /* for its CMIF header, here at 32 */
    o2n_memset(b, 0, 32);
    o2n_wr32(b, c->req.type & 0xFu);
    o2n_wr32(b + 4, 12); /* data words: 16 bytes of alignment and two headers */
    b[16] = 1;           /* a command for the object, with the CMIF header */
    b[18] = 16;
    o2n_wr32(b + 20, c->req.object_id);
    if (!send_ours(c, msg, cap, &r, &rc) && !rc && r.payload && r.payload_size >= 8) {
        id = o2n_rd64(r.payload);
    }
    restore_msg(&game, msg);
    return id;
}

static bool fix_manager(const O2nIpcCall *c, void *msg, size_t cap, const O2nIpcMsg *resp,
                        uint32_t *result)
{
    static uint32_t lines, checks;
    const uint32_t cmd = c->req.cmd, was = *result;
    if (cmd == 0 && was) { /* CheckAvailability */
        const uint64_t linked = ask_account(c, msg, cap), id = linked ? linked : g_user;
        if (!id) {
            O2N_ERR("Cloud Islands: neither the account nor the user is known; the console's "
                    "answer 0x%x stands",
                    was);
            return false;
        }
        g_account = id;
        if (ipc_few(&checks, CLOUD_LINES)) {
            O2N_INFO("Cloud Islands: network service account check 0x%x -> success (%s)", was,
                     linked ? "linked account" : "no linked account: an ID from the console's user");
        }
        return cloud_answer(msg, cap, result, NULL);
    }
    if (cmd == 1) { /* GetAccountId */
        if (!was && resp->payload && resp->payload_size >= 8) {
            g_account = o2n_rd64(resp->payload);
        } else if (was && g_user) {
            g_account = g_user;
            *result = 0;
            return ipc_answer_domain(msg, cap, 0, &g_user, sizeof(g_user), 0);
        }
    }
    if ((cmd == 2 || cmd == 170) && was && g_account) {
        /* EnsureIdTokenCacheAsync, and the membership's: refused without a
           linked account, and the game would ask for ever. */
        const uint32_t object = ipc_local_new();
        ipc_obj_set(c->handle, object, O2N_IF_ACC_HOME_ASYNC, 0);
        if (ipc_few(&lines, CLOUD_LINES)) {
            O2N_INFO("Cloud Islands: account command %u (console 0x%x) -> own object 0x%x", cmd,
                     was, object);
        }
        *result = 0;
        return ipc_answer_domain(msg, cap, 0, NULL, 0, object);
    }
    if (cmd != 3 && cmd != 4) {
        return false;
    }
    /* LoadIdTokenCache; 4 is its Switch 2 form, which a Switch 1 refuses
       (0x35e7c). The game asks again and again unless both have a token. */
    char token[96];
    const uint32_t n = account_token(token);
    if (!g_account || !c->req.num_recv || c->req.recv_size < n) {
        O2N_ERR("Cloud Islands: ID token: buffer 0x%lx bytes, account ID %s; console's answer "
                "0x%x kept",
                LU(c->req.recv_size), g_account ? "known" : "unknown", was);
        return false;
    }
    o2n_memcpy((void *)(uintptr_t)c->req.recv_addr, token, n);
    if (ipc_few(&lines, CLOUD_LINES)) {
        O2N_INFO("Cloud Islands: ID token (command %u, console 0x%x) -> unsigned token for "
                 "account %016lx, %lu bytes",
                 cmd, was, LU(g_account), LU(n));
    }
    return cloud_answer(msg, cap, result, &n);
}

bool ipc_cloud_async(uint32_t cmd, uint8_t *out, uint32_t *size, uint32_t *handle)
{
    switch (cmd) {
    case 0: /* GetSystemEvent */
        *handle = g_ipc_host.make_event ? g_ipc_host.make_event(true) : 0;
        return *handle != 0;
    case 1: /* Cancel */
    case 3: /* GetResult */
        return true;
    case 2:   /* HasDone */
    case 100: /* GetNetworkServiceLicenseKind: a member */
        o2n_wr32(out, 1);
        *size = 4;
        return true;
    default:
        return false;
    }
}

/* --- Cloud Islands: certificates ------------------------------------------- */

static const uint8_t *g_ca; /* the home server's, DER; NULL: none */
static size_t g_ca_size;

void o2n_ipc_set_cloud_ca(const uint8_t *der, size_t size)
{
    g_ca = der;
    g_ca_size = size;
}

/* ISslService GetCertificates (2) and GetCertificateBufSize (3): one built-in
   certificate, the home server's. An entry is u32 ID, u32 status, u64 size,
   u64 offset; the data follows. */
#define CERT_ENTRY 0x18u

static bool fix_certificates(const O2nIpcCall *c, void *msg, size_t cap, uint32_t *result)
{
    const uint32_t need = CERT_ENTRY + (uint32_t)g_ca_size, one = 1, was = *result;
    if (c->req.cmd == 3) {
        O2N_INFO("Cloud Islands: certificate buffer size (console 0x%x) -> 0x%x", was, need);
        return cloud_answer(msg, cap, result, &need);
    }
    if (!c->req.num_recv || c->req.recv_size < need) {
        O2N_ERR("Cloud Islands: certificates: buffer 0x%lx bytes < 0x%x; console's answer kept",
                LU(c->req.recv_size), need);
        return false;
    }
    uint8_t *b = (uint8_t *)(uintptr_t)c->req.recv_addr;
    o2n_wr32(b, 1);
    o2n_wr32(b + 4, 1); /* enabled and trusted */
    o2n_wr64(b + 8, g_ca_size);
    o2n_wr64(b + 16, CERT_ENTRY);
    o2n_memcpy(b + CERT_ENTRY, g_ca, g_ca_size);
    O2N_INFO("Cloud Islands: built-in certificates (console 0x%x) -> the home server's CA", was);
    return cloud_answer(msg, cap, result, &one);
}

bool ipc_cloud_fix(O2nIpcCall *c, void *msg, size_t cap, const O2nIpcMsg *resp, uint32_t *result)
{
    static uint32_t lines;
    const uint32_t cmd = c->req.cmd, was = *result, one = 1;
    if (!g_ca || c->local || !ipc_is_command(c)) {
        return false;
    }
    switch (c->iface) {
    case O2N_IF_ACC_MANAGER:
        return fix_manager(c, msg, cap, resp, result);
    case O2N_IF_ACC_ASYNC:
    case O2N_IF_ACC_LICENSE_ASYNC:
        if (cmd == 3 && was) { /* GetResult */
            if (ipc_few(&lines, CLOUD_LINES)) {
                O2N_INFO("Cloud Islands: %s result 0x%x -> success",
                         c->iface == O2N_IF_ACC_ASYNC ? "ID token fetch" : "licence fetch", was);
            }
            return cloud_answer(msg, cap, result, NULL);
        }
        if (cmd == 100 && c->iface == O2N_IF_ACC_LICENSE_ASYNC) {
            O2N_INFO("Cloud Islands: licence kind (console 0x%x) -> 1 (subscriber)", was);
            return cloud_answer(msg, cap, result, &one);
        }
        return false;
    case O2N_IF_SSL_ROOT:
        return (cmd == 2 || cmd == 3) && fix_certificates(c, msg, cap, result);
    default:
        return false;
    }
}

/* Island storage uses a context from ISslService 100 (CreateContextForSystem)
   and imports no certificate, so its handshake with a home server fails. A new
   context therefore gets ImportServerPki (ISslContext 4) from here, before the
   game sees it. */
bool ipc_ssl_context(O2nIpcCall *c, void *msg, size_t cap, uint32_t context)
{
    static uint32_t lines;
    const uint32_t der = 1; /* CertificateFormat */
    if (!g_ca || !c->by.send || cap < 0x60) {
        return false;
    }
    Saved game;
    O2nIpcMsg r;
    uint32_t rc;
    save_msg(&game, msg, cap);
    uint8_t *b = msg;
    ipc_ask(b + 32, 0, 4, &der); /* for its CMIF header, here at 48 */
    o2n_memset(b, 0, 48);
    o2n_wr32(b, (c->req.type & 0xFu) | 1u << 20); /* one A buffer: the certificate */
    o2n_wr32(b + 4, 13);
    ipc_buf_move(b + 8, (uint64_t)(uintptr_t)g_ca, g_ca_size);
    b[32] = 1; /* a command for the context; CMIF header and one word */
    b[34] = 16 + 4;
    o2n_wr32(b + 36, context);
    const uint32_t kernel = send_ours(c, msg, cap, &r, &rc);
    restore_msg(&game, msg);
    if (kernel || rc) {
        O2N_ERR("Cloud Islands: ssl context %u: importing the home CA failed (kernel 0x%x, "
                "result 0x%x); island storage will not connect",
                context, kernel, rc);
    } else if (ipc_few(&lines, CLOUD_LINES)) {
        O2N_INFO("Cloud Islands: ssl context %u trusts the home CA (ImportServerPki)", context);
    }
    return true;
}
