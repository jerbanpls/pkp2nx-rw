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

enum { FAILED = 0x2A7C, ACC = 0x100, SSL, FS, BSD, BSD_AGAIN };

/* What the console says; and what it was asked. */
static uint64_t account;        /* 0: the profile has none linked */
static uint32_t availability, token_result, client_result;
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
            object = 3;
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

    /* With a home server, and a profile that is not linked. */
    account = 0;
    memset(buffer, 0, sizeof buffer);
    CHECK(command(ACC, 2, 0, false) == FAILED);
    CHECK(command(ACC, 2, 1, false) == FAILED);
    CHECK(command(ACC, 2, 3, false) == FAILED && !buffer[0]);
    o2n_ipc_set_cloud_ca(NULL, 0);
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

int main(void)
{
    o2n_ipc_start(&(O2nIpcHost){0});
    test_account();
    test_close();
    test_socket_client();
    return failures != 0;
}
