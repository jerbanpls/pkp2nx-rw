/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The message format of the console's services (HIPC, with CMIF or TIPC
   inside): switchbrew "IPC Marshalling". In order:
     header, 2 words      type | X << 16 | A << 20 | B << 24 | W << 28,
                          data words | C mode << 10 | special << 31
     special header       pid | copies << 1 | moves << 5, the process ID
                          (8 bytes) if asked for, the handles
     X descriptors        8 bytes each; A, B and W descriptors: 12 bytes each
     data words           CMIF starts at the first 16-byte boundary in them
     C descriptors        8 bytes each */

#include "ipc_priv.h"

#define MAGIC_IN 0x49434653u  /* "SFCI" */
#define MAGIC_OUT 0x4F434653u /* "SFCO" */

static uint32_t bits(uint32_t w, unsigned from, unsigned n)
{
    return (w >> from) & ((1u << n) - 1u);
}

bool ipc_shape(const void *msg, size_t cap, IpcShape *s)
{
    const uint8_t *b = msg;
    if (cap < 8) {
        return false;
    }
    const uint32_t head = o2n_rd32(b), rest = o2n_rd32(b + 4), c_mode = bits(rest, 10, 4);
    uint32_t at = 8;
    s->type = head & 0xFFFFu;
    s->pid = false;
    s->copies = s->moves = 0;
    s->handles = at;
    if (rest >> 31) {
        if (cap < 12) {
            return false;
        }
        const uint32_t special = o2n_rd32(b + 8);
        s->pid = special & 1u;
        s->copies = (uint8_t)bits(special, 1, 4);
        s->moves = (uint8_t)bits(special, 5, 4);
        s->handles = s->pid ? 20 : 12;
        at = s->handles + 4u * (uint32_t)(s->copies + s->moves);
    }
    for (unsigned k = IPC_X; k <= IPC_W; k++) {
        s->count[k] = (uint8_t)bits(head, 16 + 4 * k, 4);
        s->at[k] = at;
        at += s->count[k] * (k == IPC_X ? 8u : 12u);
    }
    s->data = at;
    s->data_end = at + 4u * bits(rest, 0, 10);
    s->count[IPC_C] = (uint8_t)(c_mode < 2 ? 0 : c_mode == 2 ? 1 : c_mode - 2);
    s->at[IPC_C] = s->data_end;
    return true;
}

/* A, B and W: size 0-31, address 0-31, then mode 0-1, address 36-57 at bit 2,
   size 32-35 at bit 24, address 32-35 at bit 28. */
static void long_read(const uint8_t *d, IpcBuf *out)
{
    const uint32_t hi = o2n_rd32(d + 8);
    out->size = o2n_rd32(d) | (uint64_t)bits(hi, 24, 4) << 32;
    out->addr = o2n_rd32(d + 4) | (uint64_t)bits(hi, 28, 4) << 32 |
                (uint64_t)bits(hi, 2, 22) << 36;
    out->mode = (uint8_t)bits(hi, 0, 2);
}

void ipc_buf_move(uint8_t *d, uint64_t addr, uint64_t size)
{
    const uint32_t mode = o2n_rd32(d + 8) & 3u;
    o2n_wr32(d, (uint32_t)size);
    o2n_wr32(d + 4, (uint32_t)addr);
    o2n_wr32(d + 8, mode | bits((uint32_t)(addr >> 36), 0, 22) << 2 |
                        bits((uint32_t)(size >> 32), 0, 4) << 24 |
                        bits((uint32_t)(addr >> 32), 0, 4) << 28);
}

bool ipc_buf(const void *msg, size_t cap, const IpcShape *s, unsigned kind, unsigned n,
             IpcBuf *out, uint32_t *at)
{
    const bool is_long = kind >= IPC_A && kind <= IPC_W;
    const uint32_t bytes = is_long ? 12 : 8, off = s->at[kind] + n * bytes;
    if (n >= s->count[kind] || off + bytes > cap) {
        return false;
    }
    const uint8_t *d = (const uint8_t *)msg + off;
    if (is_long) {
        long_read(d, out);
    } else if (kind == IPC_X) {
        /* counter 0-5, address 36-41, address 32-35 at bit 12, size at 16 */
        const uint32_t w = o2n_rd32(d);
        out->addr = o2n_rd32(d + 4) | (uint64_t)bits(w, 12, 4) << 32 |
                    (uint64_t)bits(w, 6, 6) << 36;
        out->size = w >> 16;
        out->mode = 0;
    } else {
        const uint32_t w = o2n_rd32(d + 4);
        out->addr = o2n_rd32(d) | (uint64_t)(w & 0xFFFFu) << 32;
        out->size = w >> 16;
        out->mode = 0;
    }
    if (at) {
        *at = off;
    }
    return true;
}

int ipc_walk(const void *msg, size_t cap, unsigned first, unsigned last,
             O2nIpcBufferFn *fn, void *ctx)
{
    IpcShape s;
    int found = 0;
    if (!ipc_shape(msg, cap, &s)) {
        return -1;
    }
    for (unsigned kind = first; kind <= last; kind++) {
        for (unsigned n = 0; n < s.count[kind]; n++) {
            IpcBuf buf;
            if (!ipc_buf(msg, cap, &s, kind, n, &buf, NULL)) {
                return -1;
            }
            if (buf.size) {
                fn(ctx, buf.addr, buf.size);
                found++;
            }
        }
    }
    return found;
}

int o2n_ipc_buffers(const void *msg, size_t cap, O2nIpcBufferFn *fn, void *ctx)
{
    return ipc_walk(msg, cap, IPC_X, IPC_C, fn, ctx);
}

void o2n_ipc_set_recv_size(void *msg, const O2nIpcMsg *m, uint64_t size)
{
    ipc_buf_move((uint8_t *)msg + m->recv_desc, m->recv_addr, size);
}

/* TIPC: the command is in the message type and the data has no header. An
   answer starts with its result. */
static bool parse_tipc(const uint8_t *b, const IpcShape *s, bool request, O2nIpcMsg *m)
{
    m->tipc = true;
    m->payload = b + s->data;
    m->payload_size = s->data_end - s->data;
    if (request) {
        m->cmd = m->type - 16;
        return true;
    }
    if (m->payload_size < 4) {
        return false;
    }
    m->result = o2n_rd32(m->payload);
    m->payload += 4;
    m->payload_size -= 4;
    return true;
}

/* The domain header at d (16 bytes before the CMIF header). In a request:
   u8 1 (send) or 2 (close), u8 input objects, u16 bytes of CMIF header and
   arguments, u32 object; the input objects' IDs follow those bytes. */
static void read_domain(const uint8_t *b, uint32_t d, uint32_t end, bool request, O2nIpcMsg *m)
{
    m->domain = true;
    if (!request) {
        m->num_out_objects = o2n_rd32(b + d);
        return;
    }
    m->domain_cmd = b[d];
    m->num_in_objects = b[d + 1];
    m->object_id = o2n_rd32(b + d + 4);
    const uint32_t ids = d + 16 + (b[d + 2] | (uint32_t)b[d + 3] << 8);
    for (uint32_t k = 0; k < m->num_in_objects && k < O2N_ARRAY_SIZE(m->in_objects); k++) {
        if (ids + 4 * k + 4 <= end) {
            m->in_objects[k] = o2n_rd32(b + ids + 4 * k);
        }
    }
}

static bool cmif_at(const uint8_t *b, uint32_t at, uint32_t end, uint32_t magic)
{
    return at + 16 <= end && o2n_rd32(b + at) == magic;
}

/* tipc: an answer that has that protocol; a request says itself which it has. */
static bool parse(const void *msg, size_t cap, bool request, bool tipc, O2nIpcMsg *m)
{
    const uint8_t *b = msg;
    IpcShape s;
    o2n_memset(m, 0, sizeof(*m));
    if (!ipc_shape(msg, cap, &s)) {
        return false;
    }
    m->type = s.type;
    m->send_pid = s.pid;
    m->num_copy = s.copies;
    m->num_move = s.moves;
    if (s.at[IPC_X] > cap) {
        return false;
    }
    for (uint32_t k = 0; k < m->num_copy + m->num_move && k < O2N_ARRAY_SIZE(m->handles); k++) {
        m->handles[k] = o2n_rd32(b + s.handles + 4 * k);
    }
    m->num_recv = s.count[IPC_B];
    if (m->num_recv) {
        IpcBuf recv;
        if (!ipc_buf(msg, cap, &s, IPC_B, 0, &recv, &m->recv_desc)) {
            return false;
        }
        m->recv_addr = recv.addr;
        m->recv_size = recv.size;
        m->recv_mode = recv.mode;
    }
    if (s.data_end > cap) {
        return false;
    }
    if (tipc || (request && m->type >= 16)) {
        return parse_tipc(b, &s, request, m);
    }

    const uint32_t magic = request ? MAGIC_IN : MAGIC_OUT;
    uint32_t at = (uint32_t)O2N_ALIGN_UP(s.data, 16);
    m->control = request && (m->type == 5 || m->type == 7);
    if (!cmif_at(b, at, s.data_end, magic)) {
        if (cmif_at(b, at + 16, s.data_end, magic)) {
            read_domain(b, at, s.data_end, request, m);
            at += 16;
        } else {
            /* Closing a domain object takes the domain header alone. */
            if (request && at + 16 <= s.data_end && b[at] == 2) {
                m->domain = true;
                m->domain_cmd = 2;
                m->object_id = o2n_rd32(b + at + 4);
            }
            return true;
        }
    }
    m->cmif = true;
    *(request ? &m->cmd : &m->result) = o2n_rd32(b + at + 8);
    m->payload = b + at + 16;
    m->payload_size = s.data_end - (at + 16);
    return true;
}

bool o2n_ipc_parse_request(const void *msg, size_t cap, O2nIpcMsg *out)
{
    return parse(msg, cap, true, false, out);
}

bool o2n_ipc_parse_answer(const void *msg, size_t cap, bool tipc, O2nIpcMsg *out)
{
    return parse(msg, cap, false, tipc, out);
}

/* --- writing --------------------------------------------------------------- */

/* The data word counts below leave 16 bytes for the alignment, as the
   console's servers do. */

bool ipc_answer(void *msg, size_t cap, const IpcAnswer *a)
{
    uint8_t *b = msg;
    const uint32_t n = a->copies + a->moves;
    const uint32_t cmif = n ? (uint32_t)O2N_ALIGN_UP(12 + 4 * n, 16) : 16;
    const uint32_t end = cmif + 16 + a->size;
    if (end > cap || a->size % 4 || a->copies > 15 || a->moves > 15) {
        return false;
    }
    o2n_memset(b, 0, end);
    o2n_wr32(b + 4, (32 + a->size) / 4 | (n ? 1u << 31 : 0));
    if (n) {
        o2n_wr32(b + 8, a->copies << 1 | a->moves << 5);
        for (uint32_t k = 0; k < n; k++) {
            o2n_wr32(b + 12 + 4 * k, a->handles[k]);
        }
    }
    o2n_wr32(b + cmif, MAGIC_OUT);
    o2n_wr32(b + cmif + 8, a->result);
    if (a->size) {
        o2n_memcpy(b + cmif + 16, a->data, a->size);
    }
    return true;
}

/* Header, padding to 16, the domain header (the number of objects), the CMIF
   header at 32, the data at 48, the object. */
bool ipc_answer_domain(void *msg, size_t cap, uint32_t result, const void *data, uint32_t size,
                       uint32_t object)
{
    uint8_t *b = msg;
    const uint32_t end = 48 + size + (object ? 4 : 0);
    if (end + 8 > cap || size % 4) {
        return false;
    }
    o2n_memset(b, 0, end + 8);
    o2n_wr32(b + 4, end / 4);
    o2n_wr32(b + 16, object ? 1 : 0);
    o2n_wr32(b + 32, MAGIC_OUT);
    o2n_wr32(b + 40, result);
    if (size) {
        o2n_memcpy(b + 48, data, size);
    }
    if (object) {
        o2n_wr32(b + 48 + size, object);
    }
    return true;
}

/* It takes the place of the padding before the domain header. */
void ipc_answer_handle(void *msg, uint32_t handle)
{
    uint8_t *b = msg;
    o2n_wr32(b + 4, o2n_rd32(b + 4) | 1u << 31);
    o2n_wr32(b + 8, 1u << 1);
    o2n_wr32(b + 12, handle);
}

void ipc_ask(void *msg, uint32_t type, uint32_t cmd, const uint32_t *arg)
{
    uint8_t *b = msg;
    o2n_memset(b, 0, 0x40);
    o2n_wr32(b, type);
    o2n_wr32(b + 4, arg ? 9 : 8);
    o2n_wr32(b + 16, MAGIC_IN);
    o2n_wr32(b + 24, cmd);
    if (arg) {
        o2n_wr32(b + 32, *arg);
    }
}

uint32_t ipc_call(const O2nIpcCall *c, uint32_t session, void *msg, size_t cap, bool tipc,
                  O2nIpcMsg *answer)
{
    const uint32_t rc = c->by.send(c->by.ctx, session, msg, cap);
    if (rc) {
        return rc;
    }
    if (!o2n_ipc_parse_answer(msg, cap, tipc, answer) || !(answer->cmif || answer->tipc)) {
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    return answer->result;
}
