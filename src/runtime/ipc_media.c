/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Services whose Switch 2 form differs from what Switch 1 firmware takes:
   sound (aud:u, renderer revisions, memory pools), the album (caps:su) and the
   built-in fonts (pl:u). Also the rumble strength (hid). */

#include "ipc_priv.h"

#define LU(x) ((unsigned long)(x))
#define LLU(x) ((unsigned long long)(x))

/* --- aud:u ----------------------------------------------------------------- */

/* The Switch 2 SDK opens all of sound through one service, "aud:u", which a
   Switch 1 lacks (sm lets a request for it wait for ever). Its session is
   plain CMIF and each command returns a session:
     0  IAudioInManager, 1 IAudioOutManager, 2 IAudioRendererManager: the
        roots of audin:u, audout:u and audren:u, which are opened and handed
        out; the SDK then talks to them itself
     3  spatial downmix: no Switch 1 service, answered with an error
   sm is asked for audout:u in its place, so that the game holds a real
   session. That one only ever gets control requests. */
static const char k_aud_child[][9] = {"audin:u", "audout:u", "audren:u"};
static uint32_t g_aud_told; /* bit per command; bit 31: the renamed request */

void ipc_aud_open(O2nIpcCall *c, void *msg, size_t cap)
{
    O2nIpcMsg m;
    if (!ipc_args(msg, cap, &m, 8)) {
        return;
    }
    o2n_memcpy(ipc_payload(msg, &m), "audout:u", 8);
    c->aud_open = true;
    if (ipc_once(&g_aud_told, 1u << 31)) {
        O2N_INFO("ipc sm: \"aud:u\" is the Switch 2 audio entry, which a Switch 1 lacks; "
                 "asking for \"audout:u\" in its place (the runtime answers aud:u's commands)");
    }
}

/* A service's session, from the game's sm session. msg is overwritten. */
static uint32_t open_service(const O2nIpcCall *c, void *msg, size_t cap, const char *name,
                             uint32_t *session)
{
    const uint32_t sm = ipc_sess_sm();
    O2nIpcMsg r;
    if (!sm || !c->send || cap < 16) {
        O2N_ERR("ipc %s: cannot open %s: %s", c->name, name,
                sm ? "no send function (not on the gate)" : "no sm: session of the game is known");
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    uint8_t *b = msg;
    o2n_memset(b, 0, 16);
    o2n_wr32(b, 16 + 1); /* TIPC GetServiceHandle, which sm takes since 12.0.0 */
    o2n_wr32(b + 4, 2);
    o2n_memcpy(b + 8, name, o2n_strnlen(name, 8));
    const uint32_t rc = ipc_call(c, sm, msg, cap, O2N_IPC_RESPONSE_TIPC, &r);
    if (rc) {
        return rc;
    }
    if (!r.num_move || r.num_copy + r.num_move > O2N_IPC_MAX_HANDLES) {
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    *session = r.handles[r.num_copy];
    return 0;
}

bool ipc_aud_command(O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd;
    const char *child = cmd < O2N_ARRAY_SIZE(k_aud_child) ? k_aud_child[cmd] : NULL;
    uint32_t session = 0;
    IpcAnswer a = {.result = O2N_IPC_RC_UNKNOWN_COMMAND, .handles = &session};
    if (child) {
        a.result = open_service(c, msg, cap, child, &session);
        a.moves = session != 0;
    }
    if (!ipc_answer(msg, cap, &a)) {
        return false;
    }
    c->local = true;
    if (session) {
        o2n_ipc_name_handle(session, child);
    }
    if (!ipc_once(&g_aud_told, 1u << (cmd < 30 ? cmd : 30)) && !a.result) {
        return true;
    }
    if (!child) {
        O2N_INFO("ipc %s command %u%s has no Switch 1 service; answered with 0x%x", c->name, cmd,
                 cmd == 3 ? " (spatial downmix)" : "", a.result);
    } else if (a.result) {
        O2N_ERR("ipc %s command %u: opening %s for it failed: 0x%x", c->name, cmd, child,
                a.result);
    } else {
        O2N_INFO("ipc %s command %u: answered with a %s session (0x%x), the Switch 1 "
                 "service whose root interface it returns",
                 c->name, cmd, child, session);
    }
    return true;
}

/* --- the audio renderer ---------------------------------------------------- */

/* Its revision is "REv" and a digit in the Switch 2 SDK, "REV" and a digit in
   a Switch 1's. The same digit gates the same features, but audren:u refuses
   the other spelling (0xc0299, and the SDK aborts). It goes out in:
     the renderer parameter that commands 0, 1 and 3 of the manager start with
       (OpenAudioRenderer, GetWorkBufferSize, ...ForManualExecution), at 0x30
     a renderer's update (4 RequestUpdate, 10 RequestUpdateAuto): its one input
       buffer starts with a 0x40-byte header and the behaviour section, and
       both start with the revision. The SDK writes that buffer anew for every
       update, so it is changed in place. */
#define REV_MASK 0x00FFFFFFu
#define REV_S2 0x00764552u /* "REv" */
#define REV_S1 0x00564552u /* "REV" */
#define PARAM_REV 0x30u
#define UPDATE_HEADER 0x40u

static uint32_t g_rev_told; /* 1: parameter, 2: update, 4: update not writable */

static bool rev_is_s2(uint32_t rev)
{
    return (rev & REV_MASK) == REV_S2;
}

static bool rev_fix(uint8_t *at)
{
    const uint32_t rev = o2n_rd32(at);
    if (!rev_is_s2(rev)) {
        return false;
    }
    o2n_wr32(at, (rev & ~REV_MASK) | REV_S1);
    return true;
}

static void rev_log(const O2nIpcCall *c, uint32_t bit, const char *where, char digit)
{
    if (ipc_once(&g_rev_told, bit)) {
        O2N_INFO("ipc %s command %u: the Switch 2 audio renderer revision \"REv%c\" in %s sent "
                 "as \"REV%c\", the Switch 1 form of the same revision",
                 c->name, c->req.cmd, digit, where, digit);
    }
}

/* Memory pools. Behind the update's behaviour section (its size is the
   header's second word) are the pools (bytes: the third word), 0x20 each: u64
   address, u64 size, u32 state. For state 4 the service maps the memory for
   the sound processor, which the kernel refuses unless all of it is mapped in
   the game. Lazy memory the game has not touched yet is not. The update then
   reports no error, the pool stays unattached, and a game that waits for it
   waits for ever. So the pool's memory is mapped here first. Once attached,
   the kernel marks it as shared with a device and it is never taken back. */
#define POOL_BYTES 0x20u
#define POOL_ATTACH 4u

static uint32_t (*g_commit)(uint64_t addr, uint64_t size);

void o2n_ipc_set_commit(uint32_t (*fn)(uint64_t addr, uint64_t size))
{
    g_commit = fn;
}

static void map_pools(const O2nIpcCall *c, uint64_t addr, uint64_t size)
{
    static uint32_t lines;
    if (!g_commit || !ipc_can_read(addr, UPDATE_HEADER)) {
        return;
    }
    const uint8_t *update = (const uint8_t *)(uintptr_t)addr;
    const uint64_t from = UPDATE_HEADER + (uint64_t)o2n_rd32(update + 4);
    const uint32_t bytes = o2n_rd32(update + 8);
    if (!bytes || bytes % POOL_BYTES || from + bytes > size || !ipc_can_read(addr + from, bytes)) {
        return;
    }
    const uint8_t *end = update + from + bytes;
    for (const uint8_t *pool = update + from; pool < end; pool += POOL_BYTES) {
        const uint64_t base = o2n_rd64(pool), len = o2n_rd64(pool + 8);
        if (o2n_rd32(pool + 16) != POOL_ATTACH || !len || base + len < base) {
            continue;
        }
        const uint32_t rc = g_commit(base, len);
        if (ipc_few(&lines, 8)) {
            O2N_INFO("ipc %s command %u: memory pool [0x%llx, +0x%llx) to attach, mapped "
                     "first for the audio DSP -> 0x%x",
                     c->name, c->req.cmd, LLU(base), LLU(len), rc);
        }
    }
}

static void fix_update(void *ctx, uint64_t addr, uint64_t size)
{
    O2nIpcCall *c = ctx;
    uint8_t *update = (uint8_t *)(uintptr_t)addr;
    if (size < UPDATE_HEADER + 4) {
        return;
    }
    map_pools(c, addr, size);
    if (!ipc_can_write(addr, UPDATE_HEADER + 4)) {
        if (ipc_can_read(addr, 4) && rev_is_s2(o2n_rd32(update)) && ipc_once(&g_rev_told, 4)) {
            O2N_ERR("ipc %s command %u: the update at 0x%llx has the Switch 2 renderer "
                    "revision, but its memory is not writable: sent unchanged",
                    c->name, c->req.cmd, LLU(addr));
        }
        return;
    }
    if (rev_fix(update)) {
        rev_fix(update + UPDATE_HEADER);
        c->arg_changed = true;
        rev_log(c, 2, "the update header and its behaviour section", (char)update[3]);
    }
}

void ipc_aud_translate(O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd;
    if (!ipc_is_command(c) || c->req.domain) {
        return;
    }
    if (c->svc == IPC_SVC_RENDERER) {
        if (cmd == 4 || cmd == 10) {
            ipc_walk(msg, cap, IPC_X, IPC_A, fix_update, c);
        }
    } else if (cmd == 0 || cmd == 1 || cmd == 3) {
        O2nIpcMsg m;
        if (ipc_args(msg, cap, &m, PARAM_REV + 4)) {
            uint8_t *rev = ipc_payload(msg, &m) + PARAM_REV;
            if (rev_fix(rev)) {
                c->arg_changed = true;
                rev_log(c, 1, "the renderer parameter", (char)rev[3]);
            }
        }
    }
}

/* --- the album ------------------------------------------------------------- */

/* caps:su SaveScreenShotEx0 (203), Ex1 (205, with application data) and Ex2
   (210, with user IDs). Arguments: the screenshot's attribute (0x40 bytes),
   the report option, the user. The picture (RGBA8) is the last A buffer. Two
   things in the attribute differ in the Switch 2 SDK: the image size (its
   first word) can be 1, 1920x1080, besides 0, 1280x720; and the bytes at 0x30
   and 0x31 are 1 by default, not 0. A Switch 1 refuses such a save with
   0x11ace. So it gets the Switch 1 form: both bytes 0, and for the big size a
   1280x720 copy of the picture, in scratch memory until the reply. */
#define ATTR_BYTES 0x40u
#define BIG_W 1920u
#define BIG_BYTES (BIG_W * 1080u * 4u)
#define ALBUM_W 1280u
#define ALBUM_H 720u
#define ALBUM_BYTES (ALBUM_W * ALBUM_H * 4u)

static void *(*g_scratch_alloc)(size_t align, size_t size);
static void (*g_scratch_free)(void *p);
static uint32_t g_caps_told;

void o2n_ipc_set_scratch(void *(*alloc)(size_t align, size_t size), void (*release)(void *p))
{
    g_scratch_alloc = alloc;
    g_scratch_free = release;
}

/* A pixel's four bytes in four 16-bit lanes, and back with each lane (at most
   9 * 255) divided by 9, rounded. 7282 / 65536 is 1/9 closely enough for that
   range. */
static inline uint64_t lanes(const uint8_t *px)
{
    uint64_t v = o2n_rd32(px);
    v = (v | v << 16) & 0x0000FFFF0000FFFFull;
    return (v | v << 8) & 0x00FF00FF00FF00FFull;
}

static inline void put_ninth(uint8_t *px, uint64_t v)
{
    const uint64_t pair = 0x0000FFFF0000FFFFull, byte = 0x000000FF000000FFull;
    v += 0x0004000400040004ull;
    const uint64_t even = ((v & pair) * 7282u >> 16) & byte;
    const uint64_t odd = ((v >> 16 & pair) * 7282u >> 16) & byte;
    v = even | odd << 8;
    o2n_wr32(px, (uint32_t)(v | v >> 16));
}

/* One album row from two picture rows, of which `two` counts twice. Three
   pixels a, b, c become (2a + b) / 3 and (b + 2c) / 3. */
static void album_row(uint8_t *out, const uint8_t *two, const uint8_t *one)
{
    for (uint32_t k = 0; k < ALBUM_W / 2; k++, two += 12, one += 12, out += 8) {
        const uint64_t a = 2 * lanes(two) + lanes(one);
        const uint64_t b = 2 * lanes(two + 4) + lanes(one + 4);
        const uint64_t c = 2 * lanes(two + 8) + lanes(one + 8);
        put_ninth(out, 2 * a + b);
        put_ninth(out + 4, b + 2 * c);
    }
}

/* 1920x1080 to 1280x720: every album pixel is the average of the 1.5 x 1.5
   pixels it covers. */
void o2n_ipc_album_scale(const uint8_t *src, uint8_t *dst)
{
    const size_t in = BIG_W * 4u, out = ALBUM_W * 4u;
    for (uint32_t k = 0; k < ALBUM_H / 2; k++, src += 3 * in, dst += 2 * out) {
        album_row(dst, src, src + in);
        album_row(dst + out, src + 2 * in, src + in);
    }
}

/* The scratch copy of a 1920x1080 picture, or NULL and why not. */
static void *album_copy(const IpcBuf *pic, const char **why)
{
    if (pic->size < BIG_BYTES) {
        *why = "buffer too small";
    } else if (!ipc_can_read(pic->addr, BIG_BYTES)) {
        *why = "not readable";
    } else {
        void *copy = g_scratch_alloc ? g_scratch_alloc(0x1000, ALBUM_BYTES) : NULL;
        if (copy) {
            o2n_ipc_album_scale((const uint8_t *)(uintptr_t)pic->addr, copy);
            return copy;
        }
        *why = "no scratch memory";
    }
    return NULL;
}

void ipc_caps_translate(O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd, buffers = cmd == 203 ? 1 : 2;
    O2nIpcMsg m;
    IpcShape s;
    IpcBuf pic, other = {0};
    uint32_t at;
    if (!ipc_is_command(c) || (cmd != 203 && cmd != 205 && cmd != 210)) {
        return;
    }
    if (c->req.domain) {
        if (ipc_once(&g_caps_told, 32)) {
            O2N_ERR("ipc caps:su %u: an album save on a domain session, which the runtime "
                    "does not convert; sent unchanged",
                    cmd);
        }
        return;
    }
    if (!ipc_args(msg, cap, &m, ATTR_BYTES) || !ipc_shape(msg, cap, &s)) {
        return;
    }
    if (s.count[IPC_A] != buffers || !ipc_buf(msg, cap, &s, IPC_A, buffers - 1, &pic, &at)) {
        if (ipc_once(&g_caps_told, 1)) {
            O2N_ERR("ipc caps:su %u: %u buffers, not the %u the album requests have; sent "
                    "unchanged",
                    cmd, s.count[IPC_A], buffers);
        }
        return;
    }
    uint8_t *attr = ipc_payload(msg, &m);
    if (ipc_once(&g_caps_told, 64)) { /* the first save, as the game sent it */
        if (buffers == 2) {
            ipc_buf(msg, cap, &s, IPC_A, 0, &other, NULL);
        }
        O2N_INFO("ipc caps:su %u: album save: picture 0x%llx bytes (mode %u), other buffer "
                 "0x%llx bytes; attribute words 0x%x 0x%x 0x%x 0x%x, +0x30 %u, +0x31 %u; "
                 "report option 0x%x",
                 cmd, LLU(pic.size), pic.mode, LLU(other.size), o2n_rd32(attr),
                 o2n_rd32(attr + 4), o2n_rd32(attr + 8), o2n_rd32(attr + 12), attr[0x30],
                 attr[0x31], m.payload_size >= ATTR_BYTES + 4 ? o2n_rd32(attr + ATTR_BYTES) : 0u);
    }
    if (attr[0x30] || attr[0x31]) {
        if (ipc_once(&g_caps_told, 2)) {
            O2N_INFO("ipc caps:su %u: screenshot attribute bytes +0x30/+0x31 (%u, %u) sent as "
                     "0, the Switch 1 default",
                     cmd, attr[0x30], attr[0x31]);
        }
        attr[0x30] = attr[0x31] = 0;
        c->arg_changed = true;
    }
    const uint32_t kind = o2n_rd32(attr);
    if (kind != 1) {
        if (kind && ipc_once(&g_caps_told, 4)) {
            O2N_ERR("ipc caps:su %u: image size %u is unknown; sent unchanged", cmd, kind);
        }
        return;
    }
    const char *why = "";
    void *copy = album_copy(&pic, &why);
    if (!copy) {
        if (ipc_once(&g_caps_told, 8)) {
            O2N_ERR("ipc caps:su %u: the 1920x1080 picture (0x%llx bytes at 0x%llx) could not "
                    "be made 1280x720 (%s); sent unchanged, which a Switch 1 refuses",
                    cmd, LLU(pic.size), LLU(pic.addr), why);
        }
        return;
    }
    ipc_buf_move((uint8_t *)msg + at, (uint64_t)(uintptr_t)copy, ALBUM_BYTES);
    o2n_wr32(attr, 0);
    c->scratch = copy;
    c->arg_changed = true;
    if (ipc_once(&g_caps_told, 16)) {
        O2N_INFO("ipc caps:su %u: the 1920x1080 screenshot goes out as a 1280x720 copy, the "
                 "Switch 1 album size",
                 cmd);
    }
}

void ipc_caps_done(O2nIpcCall *c)
{
    if (c->scratch && g_scratch_free) {
        g_scratch_free(c->scratch);
    }
    c->scratch = NULL;
}

/* --- rumble ---------------------------------------------------------------- */

/* hid SendVibrationValue (201: u32 device handle, pad, a value) and
   SendVibrationValues (206: a buffer of handles, a buffer of values). A value
   is four floats: amplitude low, frequency low, amplitude high, frequency
   high. vibration_gain scales the amplitudes in place; the SDK builds both
   forms anew for every send. With the trace on, the first calls and every one
   with an amplitude are logged. */
#define VIB_VALUE 16u
#define VIB_LOG_MAX 16u
#define VIB_LINES 80u

typedef struct {
    IpcBuf buf[2];
    uint32_t n;
} VibBufs;

static uint32_t g_vib_gain = 100; /* percent */
static uint32_t g_vib_lines, g_vib_calls;
static bool g_vib_trace;

void o2n_ipc_set_vibration_gain(uint32_t percent)
{
    g_vib_gain = percent ? percent : 100;
    if (g_vib_gain != 100) {
        O2N_INFO("vibration: rumble strength x%u.%02u (vibration_gain %u%%), capped at full",
                 g_vib_gain / 100, g_vib_gain % 100, g_vib_gain);
    }
}

/* A float times the gain, at most 1.0, in integers (no FP register may be
   used here). Zero, negative, tiny and non-finite values stay. */
static void vib_scale(uint8_t *at)
{
    const uint32_t w = o2n_rd32(at);
    uint32_t e = w >> 23;
    if (e == 0 || e >= 0xFF) {
        return;
    }
    uint64_t m = (uint64_t)((w & 0x7FFFFFu) | 0x800000u) * g_vib_gain / 100;
    for (; m >= 0x1000000u; m >>= 1) {
        e++;
    }
    for (; m && m < 0x800000u && e > 1; m <<= 1) {
        e--;
    }
    uint32_t out = m < 0x800000u ? 0 : e << 23 | ((uint32_t)m & 0x7FFFFFu);
    if (out > 0x3F800000u) {
        out = 0x3F800000u;
    }
    o2n_wr32(at, out);
}

static void vib_scale_value(uint8_t *value)
{
    vib_scale(value);
    vib_scale(value + 8);
}

static void vib_buffer(void *ctx, uint64_t addr, uint64_t size)
{
    VibBufs *v = ctx;
    if (v->n < 2) {
        v->buf[v->n++] = (IpcBuf){addr, size, 0};
    }
}

static bool vib_loud(const uint8_t *value)
{
    return ((o2n_rd32(value) | o2n_rd32(value + 8)) & 0x7FFFFFFFu) != 0;
}

/* n handles, 4 bytes each, and their values. */
static void vib_log(uint32_t cmd, const uint8_t *handles, const uint8_t *values, uint32_t n)
{
    const uint32_t call = __atomic_add_fetch(&g_vib_calls, 1, __ATOMIC_RELAXED);
    bool loud = false;
    for (uint32_t k = 0; k < n; k++) {
        loud |= vib_loud(values + VIB_VALUE * k);
    }
    if ((call > 3 && !loud) || !ipc_few(&g_vib_lines, VIB_LINES)) {
        return;
    }
    for (uint32_t k = 0; k < n; k++) {
        const uint8_t *v = values + VIB_VALUE * k;
        if (call <= 3 || vib_loud(v)) {
            O2N_INFO("vibration: cmd %u call %u device %u/%u handle 0x%08x values %08x %08x %08x "
                     "%08x%s",
                     cmd, call, k + 1, n, o2n_rd32(handles + 4 * k), o2n_rd32(v), o2n_rd32(v + 4),
                     o2n_rd32(v + 8), o2n_rd32(v + 12), vib_loud(v) ? " (nonzero)" : "");
        }
    }
}

/* While the request's arguments are still in msg. */
void ipc_vib_begin(const O2nIpcCall *c, void *msg, size_t cap)
{
    const bool gain = g_vib_gain != 100 && c->svc == IPC_SVC_HID;
    const bool trace = __atomic_load_n(&g_vib_trace, __ATOMIC_RELAXED);
    if ((!gain && !trace) || !ipc_is_command(c)) {
        return;
    }
    uint8_t *arg = c->req.payload ? ipc_payload(msg, &c->req) : NULL;
    if (c->req.cmd == 200) {
        if (trace && arg && c->req.payload_size >= 4) {
            O2N_INFO("vibration: GetVibrationDeviceInfo handle 0x%08x", o2n_rd32(arg));
        }
    } else if (c->req.cmd == 201 && arg && c->req.payload_size >= 24) {
        if (gain) {
            vib_scale_value(arg + 8);
        }
        if (trace) {
            vib_log(201, arg, arg + 8, 1);
        }
    } else if (c->req.cmd == 206) {
        VibBufs v;
        v.n = 0;
        o2n_ipc_buffers(msg, cap, vib_buffer, &v);
        if (v.n < 2 || !v.buf[1].addr) {
            return;
        }
        uint8_t *values = (uint8_t *)(uintptr_t)v.buf[1].addr;
        uint32_t n = (uint32_t)(v.buf[1].size / VIB_VALUE);
        for (uint32_t k = 0; gain && k < n && k < 64; k++) {
            vib_scale_value(values + VIB_VALUE * k);
        }
        if (trace) {
            const uint32_t handles = (uint32_t)(v.buf[0].size / 4);
            n = n < handles ? n : handles;
            vib_log(206, (const uint8_t *)(uintptr_t)v.buf[0].addr, values,
                    n < VIB_LOG_MAX ? n : VIB_LOG_MAX);
        }
    }
}

void ipc_vib_end(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result, bool trace)
{
    __atomic_store_n(&g_vib_trace, trace, __ATOMIC_RELAXED);
    const bool hid = c->svc == IPC_SVC_HID || c->svc == IPC_SVC_HID_CHILD;
    if (trace && hid && resp && ipc_is_command(c) && c->req.cmd == 200 && resp->payload &&
        resp->payload_size >= 8) {
        O2N_INFO("vibration: GetVibrationDeviceInfo -> 0x%x: device type %u, position %u", result,
                 o2n_rd32(resp->payload), o2n_rd32(resp->payload + 4));
    }
}

/* --- pl:u: the built-in fonts ---------------------------------------------- */

/* The Switch 2 SDK keeps the Switch 1 commands 0 to 6 of pl:u and adds some
   from 2000 on; Switch 1 firmware closes the session on those and the SDK
   aborts. They are answered here from Switch 1 commands on the same session:
     2000  -> copy handle of the font memory, u32 its size. From command 4;
           the size is the one that memory has on a Switch 1.
     2010  u8 font type, u8 flag -> u8 loaded, at 4 a font entry: u8 type, u8
           flag bit, 2 bytes, u32 offset, u32 size. From commands 1 (1:
           loaded), 3 (offset) and 2 (size); the font types 0 to 5 are the
           Switch 1 ones. An error of the service is passed on.
     2020  A buffer of font types (a byte each), u64 language, u8 flag -> B
           buffer of font entries; u8 loaded, at 4 u32 entries written. A type
           that is refused or not loaded is left out.
     2100  RequestLoadNxFont returns an object whose interface is not known:
           answered with an error, as are all others from 2000 on. */
#define FONT_MEMORY 0x1100000u
#define FONT_ENTRY 12u
#define FONT_LIST 16u /* types at most in one 2020; the SDK sends 6 */

typedef struct {
    uint32_t loaded, offset, size;
} Font;

static uint32_t font_word(const O2nIpcCall *c, void *msg, size_t cap, uint32_t cmd, uint32_t type,
                          uint32_t *out)
{
    O2nIpcMsg r;
    ipc_ask(msg, 4, cmd, &type);
    const uint32_t rc = ipc_call(c, c->handle, msg, cap, O2N_IPC_RESPONSE_CMIF, &r);
    if (rc) {
        return rc;
    }
    if (!r.payload || r.payload_size < 4) {
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    *out = o2n_rd32(r.payload);
    return 0;
}

static uint32_t font_ask(const O2nIpcCall *c, void *msg, size_t cap, uint32_t type, Font *f)
{
    *f = (Font){0};
    if (!c->send || cap < 0x40) {
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    uint32_t rc = font_word(c, msg, cap, 1, type, &f->loaded);
    if (!rc && f->loaded == 1) {
        rc = font_word(c, msg, cap, 3, type, &f->offset);
        if (!rc) {
            rc = font_word(c, msg, cap, 2, type, &f->size);
        }
    }
    return rc;
}

static void font_entry(uint8_t *e, uint32_t type, const Font *f)
{
    o2n_wr32(e, type);
    o2n_wr32(e + 4, f->offset);
    o2n_wr32(e + 8, f->size);
}

static bool font_memory(const O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t told;
    uint32_t handle = 0, rc = O2N_IPC_RC_UNKNOWN_COMMAND;
    uint8_t size[4];
    o2n_wr32(size, FONT_MEMORY);
    if (c->send && cap >= 0x40) {
        O2nIpcMsg r;
        ipc_ask(msg, 4, 4, NULL);
        rc = ipc_call(c, c->handle, msg, cap, O2N_IPC_RESPONSE_CMIF, &r);
        if (!rc && !r.num_copy) {
            rc = O2N_IPC_RC_UNKNOWN_COMMAND;
        }
        handle = rc ? 0 : r.handles[0];
    }
    const IpcAnswer ok = {.data = size, .size = 4, .handles = &handle, .copies = 1};
    const IpcAnswer bad = {.result = rc};
    if (!ipc_answer(msg, cap, rc ? &bad : &ok)) {
        return false;
    }
    if (rc) {
        O2N_ERR("ipc %s command 2000 (Switch 2: the built-in font shared memory): "
                "Switch 1 command 4 failed: 0x%x",
                c->name, rc);
    } else if (ipc_once(&told, 1)) {
        O2N_INFO("ipc %s command 2000 (Switch 2: the built-in font shared memory): "
                 "answered with the Switch 1 font shared memory (command 4), size 0x%x",
                 c->name, FONT_MEMORY);
    }
    return true;
}

static bool font_one(const O2nIpcCall *c, void *msg, size_t cap)
{
    static uint32_t told; /* bit per font type */
    O2nIpcMsg m;
    Font f;
    if (!ipc_args(msg, cap, &m, 2)) {
        return false;
    }
    const uint32_t type = m.payload[0];
    const uint32_t rc = font_ask(c, msg, cap, type, &f);
    uint8_t out[4 + FONT_ENTRY] = {f.loaded == 1};
    font_entry(out + 4, type, &f);
    if (!ipc_answer(msg, cap, &(IpcAnswer){.result = rc, .data = out, .size = rc ? 0 : 16})) {
        return false;
    }
    if (rc) {
        O2N_ERR("ipc %s command 2010 (Switch 2: built-in font data) for font type %u: "
                "the Switch 1 font commands failed: 0x%x",
                c->name, type, rc);
    } else if (ipc_once(&told, 1u << (type < 31 ? type : 31))) {
        O2N_INFO("ipc %s command 2010 (Switch 2: built-in font data) for font type %u: "
                 "answered from Switch 1 font type %u: %s, offset 0x%x, size 0x%x",
                 c->name, type, type, out[0] ? "loaded" : "not loaded", f.offset, f.size);
    }
    return true;
}

static bool font_list(const O2nIpcCall *c, void *msg, size_t cap)
{
    IpcShape s;
    IpcBuf in, list;
    uint8_t types[FONT_LIST], out[8] = {0};
    uint32_t rc = O2N_IPC_RC_UNKNOWN_COMMAND, asked = 0, room = 0, n = 0;
    if (ipc_shape(msg, cap, &s) && ipc_buf(msg, cap, &s, IPC_A, 0, &in, NULL) &&
        ipc_buf(msg, cap, &s, IPC_B, 0, &list, NULL)) {
        asked = in.size < FONT_LIST ? (uint32_t)in.size : FONT_LIST;
        room = list.size < FONT_LIST * FONT_ENTRY ? (uint32_t)list.size / FONT_ENTRY : FONT_LIST;
        if ((!asked || ipc_can_read(in.addr, asked)) &&
            (!room || ipc_can_write(list.addr, room * FONT_ENTRY))) {
            rc = 0;
        }
    }
    if (!rc) {
        uint32_t left_out = 0;
        o2n_memcpy(types, (const void *)(uintptr_t)in.addr, asked);
        for (uint32_t k = 0; k < asked && n < room; k++) {
            Font f;
            if (font_ask(c, msg, cap, types[k], &f) || f.loaded != 1) {
                left_out++;
                continue;
            }
            font_entry((uint8_t *)(uintptr_t)list.addr + n++ * FONT_ENTRY, types[k], &f);
        }
        if (ipc_first(O2N_IF_NONE, 2020, left_out ? 10 : 9)) {
            O2N_INFO("ipc %s command 2020 (Switch 2: built-in fonts for a list of types): "
                     "%u type(s) asked, %u answered from the Switch 1 font types of the same "
                     "number, %u left out (rejected or not loaded)",
                     c->name, asked, n, left_out);
        }
    } else if (ipc_first(O2N_IF_NONE, 2020, 8)) {
        O2N_ERR("ipc %s command 2020 (Switch 2: built-in fonts for a list of types): "
                "its buffers are missing or not accessible; answered with 0x%x",
                c->name, rc);
    }
    out[0] = n > 0;
    o2n_wr32(out + 4, n);
    return ipc_answer(msg, cap, &(IpcAnswer){.result = rc, .data = out, .size = rc ? 0 : 8});
}

bool ipc_pl_command(O2nIpcCall *c, void *msg, size_t cap)
{
    const uint32_t cmd = c->req.cmd;
    if (cmd == 2000) {
        c->local = font_memory(c, msg, cap);
    } else if (cmd == 2010) {
        c->local = font_one(c, msg, cap);
    } else if (cmd == 2020) {
        c->local = font_list(c, msg, cap);
    } else {
        const uint32_t rc = O2N_IPC_RC_UNKNOWN_COMMAND;
        c->local = ipc_answer(msg, cap, &(IpcAnswer){.result = rc});
        if (c->local && ipc_first(O2N_IF_NONE, cmd, 7)) {
            O2N_ERR("ipc %s command %u: a Switch 2 pl:u command the runtime does not implement%s; "
                    "answered with 0x%x",
                    c->name, cmd, cmd == 2100 ? " (RequestLoadNxFont)" : "", rc);
        }
    }
    return c->local;
}
