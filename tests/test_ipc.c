// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors

/* The game's requests to services, against a made-up console: the account
   answers with and without a home server, closed objects, the socket client.
   cc -Iinclude -Isrc/runtime tests/test_ipc.c src/runtime/ipc*.c
      src/runtime/iface.c src/common/{util,log,sdroot}.c */
#include "ipc_priv.h"
#include <o2n/sdroot.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

enum { FAILED = 0x2A7C, ACC = 0x100, SSL, FS, BSD, BSD_AGAIN, SM, DNS };

/* What the console says; and what it was asked. */
static uint64_t account;        /* 0: the profile has none linked */
static uint32_t availability, token_result, client_result;
static bool looked_up;          /* the console was asked for a name */
static uint32_t registered;     /* how often a socket client was */
static void (*while_closing)(void); /* what another thread does meanwhile */

static _Alignas(16) uint8_t tls[0x100];
static uint8_t buffer[256];

static uint32_t console(void *ctx, uint32_t handle, void *msg, size_t cap)
{
    (void)ctx;
    O2nIpcMsg m;
    CHECK(o2n_ipc_parse_request(msg, cap, &m));
    uint32_t result = 0, size = 0, object = 0;
    uint64_t data = 0;
    if (m.domain_cmd == 2) {
        if (while_closing) while_closing();
        return !ipc_answer_domain(msg, cap, 0, NULL, 0, 0);
    }
    if (m.control) { /* to a domain: the root is object 1 */
        const uint32_t root = 1;
        return !ipc_answer(msg, cap, &(IpcAnswer){.data = &root, .size = 4});
    }
    switch (handle) {
    case ACC:
        if (m.object_id == 1) {
            object = 2; /* the manager, for command 101 */
        } else if (m.cmd == 0) {
            result = availability;
        } else if (m.cmd == 1) {
            result = account ? 0 : FAILED;
            data = account;
            size = 8;
        } else if (m.cmd == 2) {
            result = account ? 0 : FAILED;
            object = account ? 3 : 0;
        } else if (m.object_id == 3) {
            result = FAILED;
        } else {
            result = token_result;
            data = 5; /* the length of the console's token */
            size = 4;
            if (!result) memcpy(buffer, "token", 5);
        }
        break;
    case FS:
        object = m.object_id == 1 ? 4 : 5; /* a file system, a file of it */
        if (m.object_id == 5) {
            object = 0;
            data = 100;
            size = 8;
        }
        break;
    case SM: { /* GetService */
        const uint32_t session = DNS;
        return !ipc_answer(msg, cap, &(IpcAnswer){.handles = &session, .moves = 1});
    }
    case DNS:
        looked_up = true;
        return !ipc_answer(msg, cap, &(IpcAnswer){.result = FAILED});
    case BSD:
    case BSD_AGAIN:
        if (m.cmd == 0) {
            CHECK(m.num_copy == 1 && m.handles[0] == 0x77 && m.send_pid);
            registered += !client_result;
            data = client_result;
        }
        size = 4;
        break;
    default:
        break;
    }
    return !ipc_answer_domain(msg, cap, result, &data, size, object);
}

/* One request of the game; what it sees as the result. */
static uint32_t ask(uint32_t handle)
{
    static const O2nIpcSender by = {.send = console};
    O2nIpcCall c;
    O2nIpcMsg r;
    uint32_t kernel = 0;
    if (!o2n_ipc_request(&c, &by, handle, tls, sizeof tls))
        kernel = console(NULL, handle, tls, sizeof tls);
    o2n_ipc_end(&c, kernel, tls, sizeof tls);
    CHECK(!kernel && o2n_ipc_parse_answer(tls, sizeof tls, false, &r));
    return r.result;
}

/* A command for an object, with 0x20 bytes of arguments and room for a token. */
static uint32_t command(uint32_t handle, uint32_t object, uint32_t cmd, bool pid)
{
    enum { data = 20, at = 32 }; /* behind the process ID's or the buffer's 12 bytes */
    memset(tls, 0, sizeof tls);
    o2n_wr32(tls, 4 | (pid ? 0 : 1u << 24));
    o2n_wr32(tls + 4, (at + 16 + 16 + 0x20 - data) / 4 | (pid ? 1u << 31 : 0));
    if (pid) o2n_wr32(tls + 8, 1);
    else ipc_buf_move(tls + 8, (uintptr_t)buffer, sizeof buffer);
    tls[at] = 1;
    tls[at + 2] = 16 + 0x20;
    o2n_wr32(tls + at + 4, object);
    memcpy(tls + at + 16, "SFCI", 4);
    o2n_wr32(tls + at + 16 + 8, cmd);
    o2n_wr32(tls + at + 32, 9); /* the first argument; a socket client's version */
    return ask(handle);
}

static uint32_t close_object(uint32_t handle, uint32_t object)
{
    memset(tls, 0, sizeof tls);
    o2n_wr32(tls, 4);
    o2n_wr32(tls + 4, 24 / 4);
    tls[16] = 2;
    o2n_wr32(tls + 20, object);
    return ask(handle);
}

static void open_domain(uint32_t handle, const char *service)
{
    o2n_ipc_opened(handle, service);
    if (handle == FS) ipc_sess_set_kind(handle, SESS_FS);
    ipc_ask(tls, 5, 0, NULL);
    CHECK(ask(handle) == 0);
}

static uint64_t answered(void)
{
    O2nIpcMsg r;
    CHECK(o2n_ipc_parse_answer(tls, sizeof tls, false, &r) && r.payload_size >= 4);
    return r.payload_size >= 8 ? o2n_rd64(r.payload) : o2n_rd32(r.payload);
}

static void test_account(void)
{
    static const uint8_t certificate[4];
    open_domain(ACC, "acc:u0");
    CHECK(command(ACC, 1, 101, false) == 0);
    CHECK(ipc_obj_get(ACC, 2, NULL) == O2N_IF_ACC_MANAGER);

    /* No home server: the console's answers, good and bad. */
    account = 0x1122334455667788;
    availability = FAILED;
    CHECK(command(ACC, 2, 0, false) == FAILED);
    CHECK(command(ACC, 2, 1, false) == 0 && answered() == account);
    CHECK(command(ACC, 2, 3, false) == 0 && answered() == 5 && !memcmp(buffer, "token", 5));
    token_result = FAILED;
    CHECK(command(ACC, 2, 3, false) == FAILED);
    CHECK(command(ACC, 2, 2, false) == 0 && ipc_obj_get(ACC, 3, NULL) == O2N_IF_ACC_ASYNC);

    o2n_ipc_set_cloud_ca(certificate, sizeof certificate);
    CHECK(command(ACC, 2, 0, false) == 0);
    CHECK(command(ACC, 2, 3, false) == 0 && !memcmp(buffer, "eyJ", 3));

    /* With a home server, and a profile that is not linked: always the same ID. */
    char linked[96];
    memcpy(linked, buffer, sizeof linked);
    account = 0;
    memset(buffer, 0, sizeof buffer);
    CHECK(command(ACC, 2, 0, false) == 0);
    CHECK(command(ACC, 2, 1, false) == 0 && answered());
    const uint64_t own = answered();
    CHECK(command(ACC, 2, 3, false) == 0 && !memcmp(buffer, "eyJ", 3));
    CHECK(memcmp(buffer, linked, sizeof linked));
    CHECK(command(ACC, 2, 2, false) == 0);
    O2nIpcMsg r;
    CHECK(o2n_ipc_parse_answer(tls, sizeof tls, false, &r) && r.num_out_objects == 1);
    const uint32_t async = o2n_rd32(r.payload);
    CHECK(ipc_obj_get(ACC, async, NULL) == O2N_IF_ACC_HOME_ASYNC);
    CHECK(command(ACC, async, 0, false) == 0);
    CHECK(o2n_ipc_parse_answer(tls, sizeof tls, false, &r) && r.num_copy == 1 && r.handles[0] == 0x55);
    CHECK(command(ACC, async, 2, false) == 0 && answered() == 1);
    CHECK(command(ACC, async, 3, false) == 0);
    CHECK(close_object(ACC, async) == 0 && ipc_obj_get(ACC, async, NULL) == O2N_IF_NONE);
    CHECK(command(ACC, 1, 101, false) == 0);
    CHECK(command(ACC, 2, 1, false) == 0 && answered() == own);
    o2n_ipc_set_cloud_ca(NULL, 0);
    CHECK(command(ACC, 2, 0, false) == FAILED && command(ACC, 2, 1, false) == FAILED);
}

/* A lookup as the game sends it: name, port and hint in, an auto-select buffer
   (B and C) for the answer. */
static uint32_t look_up(uint32_t cmd, const char *name, uint32_t family, bool in_c)
{
    static uint8_t hint[45];
    static char node[128], port[] = "443";
    snprintf(node, sizeof node, "%s", name);
    o2n_wr32(hint, __builtin_bswap32(0xBEEFCAFE));
    o2n_wr32(hint + 4, 0);
    o2n_wr32(hint + 8, __builtin_bswap32(family));
    o2n_wr32(hint + 12, __builtin_bswap32(1));
    memset(tls, 0, sizeof tls);
    memset(buffer, 0xEE, sizeof buffer);
    looked_up = false;
    const uint32_t at = 8 + 4 * 12;
    o2n_wr32(tls, 4 | 3u << 20 | 1u << 24);
    o2n_wr32(tls + 4, 12 | (in_c ? 3u << 10 : 0));
    ipc_buf_move(tls + 8, (uintptr_t)node, strlen(node) + 1);
    ipc_buf_move(tls + 20, (uintptr_t)port, sizeof port);
    ipc_buf_move(tls + 32, (uintptr_t)hint, sizeof hint);
    ipc_buf_move(tls + 44, in_c ? 0 : (uintptr_t)buffer, in_c ? 0 : sizeof buffer);
    const uint32_t cmif = (at + 15) & ~15u;
    memcpy(tls + cmif, "SFCI", 4);
    o2n_wr32(tls + cmif + 8, cmd);
    if (in_c) { /* behind the data words: address, size at bit 16 */
        o2n_wr32(tls + at + 48, (uint32_t)(uintptr_t)buffer);
        o2n_wr32(tls + at + 52, (uint32_t)((uintptr_t)buffer >> 32) | (uint32_t)sizeof buffer << 16);
    }
    return ask(DNS);
}

static void open_dns(void)
{
    memset(tls, 0, sizeof tls);
    ipc_ask(tls, 4, 1, NULL);
    memcpy(tls + 32, "sfdnsres", 8);
    o2n_wr32(tls + 4, 10);
    CHECK(ask(SM) == 0);
}

static void test_names(void)
{
    static const uint8_t want[45] = {0xBE, 0xEF, 0xCA, 0xFE, 0, 0, 0, 0, 0, 0, 0, 2, 0, 0, 0, 1, 0, 0, 0, 6,
                                     0, 0, 0, 16, 0, 2, 0xBB, 1, 10, 2, 0, 192};
    static const char *const others[] = {"example.com", "accounts.nintendo.com", "xnpln.nintendo.net", ""};
    const char *game = "t-1-lp1.lp1.t.npln.srv.nintendo.net";
    uint8_t ip[4];
    CHECK(!o2n_parse_ipv4("", ip) && !o2n_parse_ipv4(NULL, ip) && !o2n_parse_ipv4("1.2.3", ip));
    CHECK(!o2n_parse_ipv4("1.2.3.256", ip) && !o2n_parse_ipv4("1.2.3.4 ", ip) && !o2n_parse_ipv4("home", ip));
    o2n_ipc_opened(SM, "sm:");
    CHECK(!o2n_ipc_set_cloud_host("home"));
    open_dns(); /* no home server: all as before */
    CHECK(look_up(12, game, 2, false) == FAILED && looked_up);
    CHECK(o2n_ipc_closing(DNS));

    CHECK(o2n_ipc_set_cloud_host("192.0.2.10"));
    open_dns();
    for (int in_c = 0; in_c < 2; in_c++) {
        CHECK(look_up(12, game, 2, in_c) == 0 && !looked_up);
        CHECK(!memcmp(buffer, want, sizeof want) && buffer[45] == 0xEE);
        CHECK(answered() == 45);
    }
    CHECK(look_up(6, "npln.nintendo.net", 0, false) == 0 && !looked_up && answered() == 0);
    CHECK(!memcmp(buffer, want, sizeof want));
    CHECK(look_up(12, "storage.npln.nintendo.net", 2, false) == 0 && !looked_up);
    CHECK(look_up(12, game, 28, false) == FAILED && looked_up); /* IPv6 */
    CHECK(look_up(2, game, 2, false) == FAILED && looked_up);
    for (unsigned k = 0; k < sizeof others / sizeof *others; k++)
        CHECK(look_up(12, others[k], 2, false) == FAILED && looked_up && buffer[0] == 0xEE);
}

/* Another thread opens a file while the close of one is answered, and gets the
   number that is free again. */
static void open_meanwhile(void)
{
    uint8_t mine[sizeof tls];
    while_closing = NULL;
    memcpy(mine, tls, sizeof tls);
    CHECK(command(FS, 4, 8, false) == 0);
    CHECK(command(FS, 5, 4, false) == 0);
    memcpy(tls, mine, sizeof tls);
}

static void test_close(void)
{
    open_domain(FS, "fsp-srv");
    CHECK(command(FS, 1, 51, false) == 0);
    CHECK(ipc_obj_get(FS, 4, NULL) == O2N_IF_FS_FILESYSTEM);
    CHECK(command(FS, 4, 8, false) == 0);
    CHECK(ipc_obj_get(FS, 5, NULL) == O2N_IF_FS_FILE);
    while_closing = open_meanwhile;
    CHECK(close_object(FS, 5) == 0);
    CHECK(ipc_obj_get(FS, 5, NULL) == O2N_IF_FS_FILE);
    CHECK(close_object(FS, 5) == 0);
    CHECK(ipc_obj_get(FS, 5, NULL) == O2N_IF_NONE);
}

static void test_socket_client(void)
{
    o2n_ipc_set_bsd_tmem(0x77, 0x1000);
    open_domain(BSD, "bsd:s");
    client_result = 0xFFFFFFFF;
    CHECK(command(BSD, 1, 36, true) == 0 && registered == 0);
    client_result = 0;
    CHECK(command(BSD, 1, 36, true) == 0 && registered == 1); /* refused, so again */
    CHECK(command(BSD, 1, 36, true) == 0 && registered == 1);
    open_domain(BSD_AGAIN, "bsd:s");
    CHECK(command(BSD_AGAIN, 1, 36, true) == 0 && registered == 1); /* the memory is in use */
    CHECK(o2n_ipc_closing(BSD));
    CHECK(command(BSD_AGAIN, 1, 36, true) == 0 && registered == 2);
}

static uint32_t event(bool signaled)
{
    CHECK(signaled);
    return 0x55;
}

static bool all_memory(uint64_t addr, uint64_t size)
{
    return addr && size;
}

int main(void)
{
    o2n_ipc_start(&(O2nIpcHost){.readable = all_memory, .writable = all_memory, .make_event = event});
    test_account();
    test_names();
    test_close();
    test_socket_client();
    return failures != 0;
}
