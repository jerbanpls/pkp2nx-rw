/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Cloud Islands: where the game's island server is. With a home server set
   (cloud_host) and its certificate on the card, the names of the island
   service lead to that server. Every other name goes to the console's own
   lookup, with whatever the hosts file on the card says. */

#include "ipc_priv.h"

#define NAME_MAX_BYTES 256u
#define INFO_BYTES 45u /* one address, as sfdnsres writes it */
#define DNS_LINES 24u

enum { FAMILY_ANY = 0, FAMILY_IPV4 = 2, STREAM = 1, TCP = 6 };

static uint8_t g_home[4];
static bool g_home_set;

bool o2n_ipc_set_cloud_host(const char *host)
{
    g_home_set = o2n_parse_ipv4(host, g_home);
    return g_home_set;
}

bool ipc_dns_on(void)
{
    return g_home_set;
}

static bool ends_with(const char *name, size_t n, const char *end)
{
    const size_t e = o2n_strlen(end);
    return n >= e && o2n_strcmp(name + n - e, end) == 0;
}

static bool of_the_islands(const char *name)
{
    const size_t n = o2n_strlen(name);
    return o2n_strcmp(name, "npln.nintendo.net") == 0 || ends_with(name, n, ".npln.nintendo.net") ||
           ends_with(name, n, ".npln.srv.nintendo.net");
}

/* The text in the game's buffer n; empty if there is none. False: not one. */
static bool read_text(const void *msg, size_t cap, const IpcShape *s, unsigned n, char *out)
{
    IpcBuf b;
    out[0] = 0;
    if (!ipc_buf(msg, cap, s, IPC_A, n, &b, NULL) || !b.addr || !b.size) {
        return true;
    }
    if (b.size > NAME_MAX_BYTES || !ipc_can_read(b.addr, b.size)) {
        return false;
    }
    o2n_memcpy(out, (const void *)(uintptr_t)b.addr, b.size);
    return o2n_strnlen(out, b.size) < b.size;
}

static bool read_port(const char *text, uint32_t *port)
{
    *port = 0;
    for (; *text; text++) {
        if (*text < '0' || *text > '9') {
            return false;
        }
        *port = *port * 10 + (uint32_t)(*text - '0');
        if (*port > 0xFFFF) {
            return false;
        }
    }
    return true;
}

static uint32_t swapped(uint32_t v)
{
    return __builtin_bswap32(v);
}

/* What kind of address the game wants: flags, family, type, protocol. */
static bool read_hint(const void *msg, size_t cap, const IpcShape *s, uint32_t want[4])
{
    IpcBuf b;
    if (ipc_buf(msg, cap, s, IPC_A, 2, &b, NULL) && b.addr && b.size >= 24) {
        if (!ipc_can_read(b.addr, 24)) {
            return false;
        }
        for (unsigned k = 0; k < 4; k++) {
            want[k] = swapped(o2n_rd32((const uint8_t *)(uintptr_t)b.addr + 4 + 4 * k));
        }
    }
    if (want[1] != FAMILY_ANY && want[1] != FAMILY_IPV4) {
        return false;
    }
    want[1] = FAMILY_IPV4;
    want[2] = want[2] ? want[2] : STREAM;
    want[3] = want[3] ? want[3] : TCP;
    return true;
}

/* The answer's buffer: the first of the B kind that is not empty, else of C. */
static uint8_t *out_buffer(const void *msg, size_t cap, const IpcShape *s)
{
    for (unsigned kind = IPC_B; kind <= IPC_C; kind += IPC_C - IPC_B) {
        for (unsigned n = 0; n < s->count[kind]; n++) {
            IpcBuf b;
            if (ipc_buf(msg, cap, s, kind, n, &b, NULL) && b.addr && b.size >= INFO_BYTES) {
                return ipc_can_write(b.addr, INFO_BYTES) ? (uint8_t *)(uintptr_t)b.addr : NULL;
            }
        }
    }
    return NULL;
}

/* One address: a mark, flags, family, type, protocol and length, all big-endian;
   the family (2 bytes); port and address, each the other way round than on the
   network; 8 zeros; an empty name; the end. */
static void write_info(uint8_t *b, const uint32_t want[4], uint32_t port)
{
    o2n_memset(b, 0, INFO_BYTES);
    o2n_wr32(b, swapped(0xBEEFCAFE));
    for (unsigned k = 0; k < 4; k++) {
        o2n_wr32(b + 4 + 4 * k, swapped(want[k]));
    }
    o2n_wr32(b + 20, swapped(16));
    b[25] = FAMILY_IPV4;
    b[26] = (uint8_t)port;
    b[27] = (uint8_t)(port >> 8);
    for (unsigned k = 0; k < 4; k++) {
        b[28 + k] = g_home[3 - k];
    }
}

/* GetAddrInfoRequest (6) and GetAddrInfoRequestWithOptions (12): name, service
   and hint in, the addresses out. */
bool ipc_dns_command(O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t lines;
    char node[NAME_MAX_BYTES], service[NAME_MAX_BYTES];
    IpcShape s;
    const uint32_t cmd = c->req.cmd;
    if ((cmd != 6 && cmd != 12) || !ipc_shape(msg, cap, &s)) {
        if (ipc_first(O2N_IF_NONE, cmd, 14)) {
            O2N_INFO("ipc %s: name lookup command %u goes to the console", c->name, cmd);
        }
        return false;
    }
    if (!read_text(msg, cap, &s, 0, node) || !of_the_islands(node)) {
        return false;
    }
    uint32_t want[4] = {0}, port;
    uint8_t *const out = out_buffer(msg, cap, &s);
    if (!out || !read_text(msg, cap, &s, 1, service) || !read_port(service, &port) ||
        !read_hint(msg, cap, &s, want)) {
        O2N_ERR("Cloud Islands: the lookup of %s asks for something else than an IPv4 address "
                "(family %u, service \"%s\"); sent to the console",
                node, want[1], service);
        return false;
    }
    write_info(out, want, port);
    /* 6: errno, return value, size. 12: size, return value, host error, errno. */
    const uint32_t six[3] = {0, 0, INFO_BYTES}, twelve[4] = {INFO_BYTES, 0, 0, 0};
    c->local = ipc_answer(msg, cap, &(IpcAnswer){.data = cmd == 6 ? six : twelve,
                                                 .size = cmd == 6 ? sizeof(six) : sizeof(twelve)});
    if (ipc_few(&lines, DNS_LINES)) {
        O2N_INFO("Cloud Islands: %s port %u -> the home server %u.%u.%u.%u", node, port, g_home[0],
                 g_home[1], g_home[2], g_home[3]);
    }
    return c->local;
}
