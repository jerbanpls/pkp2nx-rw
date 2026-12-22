/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include "o2n/ipc.h"
#include "o2n/config.h"
#include "o2n/iface.h"
#include "o2n/log.h"
#include "o2n/spin.h"
#include "o2n/util.h"

#define MAGIC_SFCI 0x49434653u
#define MAGIC_SFCO 0x4F434653u

#ifndef O2N_IPC_RC_UNKNOWN_COMMAND
#define O2N_IPC_RC_UNKNOWN_COMMAND 0x1A60Bu
#endif

#define SESS_MAX       512u
#define KEY_MAX        4096u
#define OBJ_MAX        256u
#define SEEN_MAX       128u
#define KEY_LABEL      40u

#define APPLET_LINES   96u
#define APPLET_DUMP    64u
#define AM_LINES       64u

#define AUD_REV_MASK           0x00FFFFFFu
#define AUD_REV_S2             0x00764552u /* "REv" */
#define AUD_REV_S1             0x00564552u /* "REV" */
#define AUD_PARAM_REV          0x30u
#define AUD_UPDATE_HEADER      0x40u
#define AUD_POOL_BYTES         0x20u
#define AUD_POOL_REQUEST_ATTACH 4u
#define AUD_POOL_LOGS          8u

#define CAPS_ATTR_SIZE 0x40u
#define CAPS_S1_W      1280u
#define CAPS_S1_H      720u
#define CAPS_S2_W      1920u
#define CAPS_S2_H      1080u
#define CAPS_S1_BYTES  (CAPS_S1_W * CAPS_S1_H * 4u)
#define CAPS_S2_BYTES  (CAPS_S2_W * CAPS_S2_H * 4u)

#define FILE_SIZES_MAX 32u
#define FILE_TRIM_MIN  (1u << 20)
#define FILE_READ_ARGS 24u

#define PL_SHMEM_SIZE  0x1100000u
#define PL_SET_MAX     16u
#define PL_ENTRY       12u
#define LDN_MSG_MAX    0x100u
#define CENSUS_MAX     64u

enum {
    SESS_PLAIN = 0,
    SESS_AUD,
    SESS_RO,
    SESS_PL,
    SESS_FS,
    SESS_AOC,
    SESS_LDN
};

typedef struct {
    uint32_t handle;
    char name[O2N_IPC_NAME_MAX];
    uint32_t domain;
    uint8_t kind;
    uint16_t aliases;
} Sess;

typedef struct {
    uint32_t domain;
    uint32_t id;
    uint8_t iface;
    uint8_t tag;
} Obj;

typedef struct {
    uint64_t key;
    uint32_t calls;
    uint32_t fails;
    uint32_t streak;
    uint32_t mark;
    char label[KEY_LABEL];
} Key;

typedef struct {
    O2nIface iface;
    uint32_t from;
    uint32_t to;
    const char *what;
} Xlate;

typedef struct {
    O2nIface iface;
    uint32_t cmd;
    uint32_t offset;
    uint32_t from;
    uint32_t to;
    const char *what;
} Xarg;

typedef struct {
    O2nIpcCall *c;
    bool changed;
} AudUpdate;

typedef struct {
    uint64_t addr;
    uint64_t size;
} FirstBuf;

typedef struct {
    uint32_t n;
    uint64_t addr[4];
    uint64_t size[4];
} VibBufs;

typedef struct {
    uint32_t domain;
    uint32_t id;
    uint64_t size;
} FileSize;

static const Xlate k_xlate[] = {
    { O2N_IF_AM_SERVICE, 10u, 0u, "OpenApplicationProxy2" },
};

static const Xarg k_xarg[] = {
    { O2N_IF_AM_COMMON_STATE, 66u, 0u, 2u, 1u, "SetCpuBoostMode FastLoad" },
};

static const char *const k_aud_children[] = {
    "audin:u",
    "audout:u",
    "audren:u",
};

static uint32_t g_ipc_hos;
static uint32_t g_bsd_tmem;
static uint64_t g_bsd_tmem_size;

static O2nSpin g_lock = O2N_SPIN_INIT;
static Sess g_sess[SESS_MAX];
static Key g_keys[KEY_MAX];
static uint32_t g_key_count;
static uint64_t g_calls;
static uint64_t g_failures;
static uint32_t g_xlate_logged;
static Obj g_objs[OBJ_MAX];
static uint32_t g_local_next;
static uint32_t g_domain_next;
static uint64_t g_seen[SEEN_MAX];
static uint32_t g_seen_count;
static uint32_t g_dumped;
static uint8_t g_dump_req[64];
static uint32_t g_gfx_notify;

static const O2nIpcRomStorage *g_rom;
static uint32_t g_rom_reads_logged;
static uint64_t g_aoc_app_id;
static uint64_t g_aoc_base_id;
static uint64_t g_aoc_ids[O2N_IPC_AOC_MAX];
static const O2nIpcRomStorage *g_aoc_stores[O2N_IPC_AOC_MAX];
static uint32_t g_aoc_count;
static uint32_t (*g_event_maker)(bool signaled);

static char g_lang[8];
static char g_sys_lang[8];
static uint32_t g_lang_logged;

static uint32_t g_xarg_logged;
static uint32_t g_aud_logged;
static uint32_t g_applet_xlated;

static bool (*g_readable)(uint64_t addr, uint64_t size);
static bool (*g_writable)(uint64_t addr, uint64_t size);
static uint32_t g_applet_lines;
static uint32_t g_applet_id;

static uint32_t g_aud_rev_logged;
static uint32_t (*g_commit)(uint64_t addr, uint64_t size);
static uint32_t g_aud_pool_logs;

static void *(*g_scratch_alloc)(size_t align, size_t size);
static void (*g_scratch_free)(void *p);
static uint32_t g_caps_logged;

static uint64_t (*g_clock_ms)(void);
static void (*g_focus_hook)(int focus);
static uint32_t g_am_lines;
static int g_focus = -1;
static int g_op_mode = -1;
static int g_perf_mode = -1;

static uint32_t g_vib_lines;
static uint32_t g_vib_calls;
static uint32_t g_vib_gain = 100u;
static uint32_t g_vib_trace;

static FileSize g_file_sizes[FILE_SIZES_MAX];
static uint32_t g_file_next;
static uint32_t g_file_trims;

static uint64_t g_save_seen[2][2];
static uint32_t g_pl_logged;
static uint32_t g_pl_types_logged;
static O2nIpcFn g_ro_serve;
static O2nIpcRunFn g_ro_run;
static uint32_t g_ro_timeout_ms;
static uint32_t g_ro_logged;

static uint32_t g_ldn_dumps[512];
static uint64_t g_ldn_id;
static uint8_t g_ldn_scan_req[LDN_MSG_MAX];
static size_t g_ldn_scan_len;
static bool g_ldn_need_scan;
static _Alignas(4096) uint8_t g_ldn_scan_buf[0x6C00];

static uint32_t g_bsd_logged[32];
static uint32_t g_bsd_registered;

static uint32_t g_fs_inflight;
static uint64_t g_fs_sent;
static uint64_t g_fs_waited;
static uint32_t g_fs_wait_max_us;

static uint64_t g_acc_nsa;
static const uint8_t *g_cloud_ca;
static size_t g_cloud_ca_size;

/* Forward declarations */
static void ldn_dump(O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap, bool reply);
static void ldn_fix_id(O2nIpcCall *c, void *msg, size_t cap);
static void ldn_rescan(O2nIpcCall *c, void *msg, size_t cap);
static bool ldn_dump_cmd(uint32_t cmd);
static void bsd_log_request(O2nIpcCall *c, const void *msg, size_t cap);
static void bsd_register(O2nIpcCall *c, void *msg, size_t cap);
static void bsd_log_reply(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result);
static void aud_revision(O2nIpcCall *c, void *msg, size_t cap);
static void caps_save(O2nIpcCall *c, void *msg, size_t cap);

static inline uint16_t rd16_le(const uint8_t *p) {
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static inline void wr16_le(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static inline void wr64_le(uint8_t *p, uint64_t v) {
    o2n_wr32(p, (uint32_t)(v & 0xFFFFFFFFull));
    o2n_wr32(p + 4, (uint32_t)(v >> 32));
}

void o2n_ipc_set_hos(uint32_t hos) {
    g_ipc_hos = hos;
}

void o2n_ipc_set_bsd_tmem(uint32_t handle, uint64_t size) {
    g_bsd_tmem = handle;
    g_bsd_tmem_size = size;
}

void o2n_ipc_set_rom_storage(const O2nIpcRomStorage *rs) {
    __atomic_store_n(&g_rom, rs, __ATOMIC_RELEASE);
}

void o2n_ipc_set_aoc_info(uint64_t app_id, uint64_t base_id) {
    g_aoc_app_id = app_id;
    g_aoc_base_id = base_id;
}

void o2n_ipc_add_aoc(uint64_t data_id, const O2nIpcRomStorage *rs) {
    if (g_aoc_count >= O2N_IPC_AOC_MAX || !rs) return;
    uint32_t idx = g_aoc_count;
    g_aoc_ids[idx] = data_id;
    __atomic_store_n(&g_aoc_stores[idx], rs, __ATOMIC_RELEASE);
    g_aoc_count = idx + 1u;
}

void o2n_ipc_set_event_maker(uint32_t (*make)(bool signaled)) {
    g_event_maker = make;
}

static uint32_t local_event(bool signaled) {
    return g_event_maker ? g_event_maker(signaled) : 0u;
}

void o2n_ipc_set_system_language(const char *code) {
    o2n_memset(g_sys_lang, 0, sizeof(g_sys_lang));
    if (code) {
        for (size_t i = 0; i < 7u && code[i]; i++) g_sys_lang[i] = code[i];
    }
    __atomic_store_n(&g_lang_logged, 0u, __ATOMIC_RELAXED);
}

void o2n_ipc_set_language(const char *code) {
    o2n_memset(g_lang, 0, sizeof(g_lang));
    if (code) {
        for (size_t i = 0; i < 7u && code[i]; i++) g_lang[i] = code[i];
    }
    __atomic_store_n(&g_lang_logged, 0u, __ATOMIC_RELAXED);
}

void o2n_ipc_set_readable(bool (*fn)(uint64_t addr, uint64_t size)) {
    g_readable = fn;
}

void o2n_ipc_set_writable(bool (*fn)(uint64_t addr, uint64_t size)) {
    g_writable = fn;
}

void o2n_ipc_set_commit(uint32_t (*fn)(uint64_t addr, uint64_t size)) {
    g_commit = fn;
}

void o2n_ipc_set_scratch(void *(*alloc)(size_t align, size_t size),
                         void (*release)(void *p)) {
    g_scratch_alloc = alloc;
    g_scratch_free = release;
}

void o2n_ipc_set_clock(uint64_t (*ms)(void)) {
    g_clock_ms = ms;
}

void o2n_ipc_set_focus_hook(void (*fn)(int focus)) {
    g_focus_hook = fn;
}

void o2n_ipc_set_ro(O2nIpcFn serve, O2nIpcRunFn run, uint32_t timeout_ms) {
    g_ro_run = run;
    g_ro_timeout_ms = timeout_ms;
    __atomic_store_n(&g_ro_serve, serve, __ATOMIC_RELEASE);
}

void o2n_ipc_set_cloud_ca(const uint8_t *der, size_t size) {
    g_cloud_ca = der;
    g_cloud_ca_size = size;
}

static int walk_buffers(const void *msg, size_t cap, bool inputs,
                        void (*fn)(void *ctx, uint64_t addr, uint64_t size),
                        void *ctx) {
    if (cap < 8u) return -1;
    const uint8_t *b = (const uint8_t *)msg;
    uint32_t h0 = o2n_rd32(b);
    uint32_t h1 = o2n_rd32(b + 4);
    uint32_t n_x = (h0 >> 16) & 15u;
    uint32_t n_a = (h0 >> 20) & 15u;
    uint32_t n_b = (h0 >> 24) & 15u;
    uint32_t n_w = (h0 >> 28) & 15u;
    uint32_t n_abw = n_a + n_b + n_w;
    uint32_t n_data = h1 & 0x3FFu;
    uint32_t c_mode = (h1 >> 10) & 15u;
    uint32_t n_c = (c_mode < 2u) ? 0u : (c_mode == 2u ? 1u : (c_mode - 2u));

    size_t off = 8u;
    if (h1 >> 31) {
        if (off + 4u > cap) return -1;
        uint32_t sh = o2n_rd32(b + off);
        off += 4u;
        if (sh & 1u) off += 8u;
        off += 4u * (((sh >> 1) & 15u) + ((sh >> 5) & 15u));
        if (off > cap) return -1;
    }

    int count = 0;
    for (uint32_t i = 0; i < n_x; i++) {
        if (off + 8u > cap) return -1;
        uint32_t w0 = o2n_rd32(b + off);
        uint32_t w1 = o2n_rd32(b + off + 4);
        off += 8u;
        uint64_t addr = (uint64_t)w1
                        | ((uint64_t)((w0 >> 12) & 0xFu) << 32)
                        | ((uint64_t)((w0 >> 6) & 0x3Fu) << 36);
        uint64_t size = (uint64_t)(w0 >> 16);
        if (size != 0u) {
            fn(ctx, addr, size);
            count++;
        }
    }

    for (uint32_t k = 0; k < n_abw; k++) {
        if (off + 12u > cap) return -1;
        uint32_t w0 = o2n_rd32(b + off);
        uint32_t w1 = o2n_rd32(b + off + 4);
        uint32_t w2 = o2n_rd32(b + off + 8);
        off += 12u;
        uint64_t addr = (uint64_t)w1
                        | ((uint64_t)((w2 >> 28) & 0xFu) << 32)
                        | ((uint64_t)((w2 >> 2) & 0x3FFFFFu) << 36);
        uint64_t size = (uint64_t)w0 | ((uint64_t)((w2 >> 24) & 0xFu) << 32);
        if (size != 0u && (!inputs || k < n_a)) {
            fn(ctx, addr, size);
            count++;
        }
    }

    if (inputs) return count;

    off += (size_t)n_data * 4u;
    for (uint32_t i = 0; i < n_c; i++) {
        if (off + 8u > cap) return -1;
        uint32_t w0 = o2n_rd32(b + off);
        uint32_t w1 = o2n_rd32(b + off + 4);
        off += 8u;
        uint64_t addr = (uint64_t)w0 | ((uint64_t)(w1 & 0xFFFFu) << 32);
        uint64_t size = (uint64_t)(w1 >> 16);
        if (size != 0u) {
            fn(ctx, addr, size);
            count++;
        }
    }
    return count;
}

int o2n_ipc_buffers(const void *msg, size_t cap,
                    void (*fn)(void *ctx, uint64_t addr, uint64_t size),
                    void *ctx) {
    return walk_buffers(msg, cap, false, fn, ctx);
}

static void a_desc_read(const uint8_t *d, uint64_t *addr, uint64_t *size) {
    uint32_t w0 = o2n_rd32(d);
    uint32_t w1 = o2n_rd32(d + 4);
    uint32_t w2 = o2n_rd32(d + 8);
    *size = (uint64_t)w0 | ((uint64_t)((w2 >> 24) & 0xFu) << 32);
    *addr = (uint64_t)w1
            | ((uint64_t)((w2 >> 28) & 0xFu) << 32)
            | ((uint64_t)((w2 >> 2) & 0x3FFFFFu) << 36);
}

static void a_desc_write(uint8_t *d, uint64_t addr, uint64_t size) {
    uint32_t mode = o2n_rd32(d + 8) & 3u;
    uint32_t w2 = mode
                  | (uint32_t)(((addr >> 36) & 0x3FFFFFu) << 2)
                  | (uint32_t)(((size >> 32) & 0xFu) << 24)
                  | (uint32_t)(((addr >> 32) & 0xFu) << 28);
    o2n_wr32(d, (uint32_t)(size & 0xFFFFFFFFull));
    o2n_wr32(d + 4, (uint32_t)(addr & 0xFFFFFFFFull));
    o2n_wr32(d + 8, w2);
}

void o2n_ipc_set_recv_size(void *msg, const O2nIpcMsg *m, uint64_t size) {
    uint8_t *d = (uint8_t *)msg + m->recv_desc;
    o2n_wr32(d, (uint32_t)(size & 0xFFFFFFFFull));
    uint32_t w2 = o2n_rd32(d + 8);
    w2 = (w2 & ~(0xFu << 24)) | (uint32_t)(((size >> 32) & 0xFu) << 24);
    o2n_wr32(d + 8, w2);
}

int o2n_ipc_parse(const void *msg, size_t cap, int mode, O2nIpcMsg *m) {
    o2n_memset(m, 0, sizeof(*m));
    if (cap < 8u) return -1;
    const uint8_t *base = (const uint8_t *)msg;
    uint32_t h0 = o2n_rd32(base);
    uint32_t h1 = o2n_rd32(base + 4);
    uint32_t type = h0 & 0xFFFFu;
    uint32_t n_stat = (h0 >> 16) & 15u;
    uint32_t n_send = (h0 >> 20) & 15u;
    uint32_t n_recv = (h0 >> 24) & 15u;
    uint32_t n_exch = (h0 >> 28) & 15u;
    uint32_t n_data = h1 & 0x3FFu;
    bool special = (h1 >> 31) != 0u;
    m->type = type;

    size_t off = 8u;
    if (special) {
        if (off + 4u > cap) return -1;
        uint32_t sh = o2n_rd32(base + off);
        off += 4u;
        m->send_pid = (sh & 1u) != 0u;
        m->num_copy = (sh >> 1) & 15u;
        m->num_move = (sh >> 5) & 15u;
        if (m->send_pid) {
            if (off + 8u > cap) return -1;
            off += 8u;
        }
        uint32_t nh = m->num_copy + m->num_move;
        if (off + (size_t)nh * 4u > cap) return -1;
        for (uint32_t i = 0; i < nh && i < O2N_IPC_MAX_HANDLES; i++)
            m->handles[i] = o2n_rd32(base + off + (size_t)i * 4u);
        off += (size_t)nh * 4u;
    }

    if (n_recv != 0u) {
        size_t r_off = off + (size_t)n_stat * 8u + (size_t)n_send * 12u;
        if (r_off + 12u > cap) return -1;
        const uint8_t *d = base + r_off;
        m->num_recv = n_recv;
        m->recv_desc = (uint32_t)r_off;
        m->recv_mode = (uint8_t)(o2n_rd32(d + 8) & 3u);
        a_desc_read(d, &m->recv_addr, &m->recv_size);
    }

    off += (size_t)n_stat * 8u + (size_t)(n_send + n_recv + n_exch) * 12u;
    size_t end = off + (size_t)n_data * 4u;
    if (end > cap) return -1;

    if (mode == O2N_IPC_RESPONSE_TIPC || (mode == O2N_IPC_REQUEST && type >= 16u)) {
        m->tipc = true;
        m->payload = base + off;
        m->payload_size = end - off;
        if (mode == O2N_IPC_REQUEST) {
            m->cmd = type - 16u;
        } else {
            if (m->payload_size < 4u) return -1;
            m->result = o2n_rd32(m->payload);
            m->payload += 4u;
            m->payload_size -= 4u;
        }
        return 0;
    }

    size_t a = O2N_ALIGN_UP(off, 16u);
    uint32_t want = (mode == O2N_IPC_REQUEST) ? MAGIC_SFCI : MAGIC_SFCO;
    if (mode == O2N_IPC_REQUEST)
        m->control = (type == 5u || type == 7u);

    if (a + 16u <= end && o2n_rd32(base + a) == want) {
        /* plain CMIF */
    } else if (a + 32u <= end && o2n_rd32(base + a + 16u) == want) {
        m->domain = true;
        if (mode == O2N_IPC_REQUEST) {
            m->domain_cmd = base[a];
            m->num_in_objects = base[a + 1u];
            m->object_id = o2n_rd32(base + a + 4u);
            size_t io = a + 16u + (size_t)rd16_le(base + a + 2u);
            for (uint32_t i = 0; i < m->num_in_objects && i < 4u && io + 4u <= end; i++) {
                m->in_objects[i] = o2n_rd32(base + io);
                io += 4u;
            }
        } else {
            m->num_out_objects = o2n_rd32(base + a);
        }
        a += 16u;
    } else if (mode == O2N_IPC_REQUEST && a + 16u <= end && base[a] == 2u) {
        m->domain = true;
        m->domain_cmd = 2u;
        m->object_id = o2n_rd32(base + a + 4u);
        return 0;
    } else {
        m->cmif = false;
        return 0;
    }

    if (mode == O2N_IPC_REQUEST) m->cmd = o2n_rd32(base + a + 8u);
    else m->result = o2n_rd32(base + a + 8u);
    m->payload = base + a + 16u;
    m->payload_size = end - (a + 16u);
    m->cmif = true;
    return 0;
}

static void desired_language(uint8_t *p) {
    char got[8];
    size_t i = 0;
    for (; i < 7u && p[i]; i++) {
        uint8_t ch = p[i];
        got[i] = (ch >= 0x20u && ch <= 0x7Eu) ? (char)ch : '?';
    }
    got[i] = '\0';
    uint32_t first = (__atomic_exchange_n(&g_lang_logged, 1u, __ATOMIC_RELAXED) == 0u);
    if (g_lang[0]) {
        o2n_memset(p, 0, 8u);
        for (size_t k = 0; k < 7u && g_lang[k]; k++) p[k] = (uint8_t)g_lang[k];
        if (first)
            O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"; the game is told \"%s\" (game.ini language)",
                     got, g_lang);
    } else if (g_sys_lang[0] && o2n_strcmp(g_sys_lang, got) != 0) {
        o2n_memset(p, 0, 8u);
        for (size_t k = 0; k < 7u && g_sys_lang[k]; k++) p[k] = (uint8_t)g_sys_lang[k];
        if (first)
            O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"; the game is told the console's own language \"%s\" (system_language, experimental)",
                     got, g_sys_lang);
    } else if (first) {
        O2N_INFO("ipc: GetDesiredLanguage: the console answers \"%s\"", got);
    }
}

void o2n_ipc_reset(void) {
    o2n_spin_lock(&g_lock);
    o2n_memset(g_sess, 0, sizeof(g_sess));
    o2n_memset(g_keys, 0, sizeof(g_keys));
    g_key_count = 0;
    g_xlate_logged = 0;
    o2n_memset(g_objs, 0, sizeof(g_objs));
    g_local_next = 0;
    g_domain_next = 0;
    g_seen_count = 0;
    g_dumped = 0;
    g_calls = 0;
    g_failures = 0;
    g_aoc_count = 0;
    g_aoc_app_id = 0;
    g_aoc_base_id = 0;
    o2n_spin_unlock(&g_lock);
}

static Sess *find_locked(uint32_t handle) {
    for (uint32_t i = 0; i < SESS_MAX; i++) {
        if (g_sess[i].handle == handle) return &g_sess[i];
    }
    return NULL;
}

void o2n_ipc_name_handle(uint32_t handle, const char *name) {
    if (!handle) return;
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    if (!s) s = find_locked(0u);
    if (s) {
        s->handle = handle;
        s->domain = 0;
        s->kind = SESS_PLAIN;
        s->aliases = 0;
        o2n_strlcpy(s->name, name ? name : "", sizeof(s->name));
    }
    o2n_spin_unlock(&g_lock);
}

static void sess_set_kind(uint32_t handle, uint8_t kind) {
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    if (s) s->kind = kind;
    o2n_spin_unlock(&g_lock);
}

static uint8_t sess_kind(uint32_t handle) {
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    uint8_t k = s ? s->kind : SESS_PLAIN;
    o2n_spin_unlock(&g_lock);
    return k;
}

static bool sess_alias_add(uint32_t handle, uint32_t *count) {
    bool ok = false;
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    if (s && s->aliases < 0xFFFFu) {
        s->aliases++;
        if (count) *count = s->aliases;
        ok = true;
    }
    o2n_spin_unlock(&g_lock);
    return ok;
}

static uint32_t sess_aliases(uint32_t handle) {
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    uint32_t a = s ? s->aliases : 0u;
    o2n_spin_unlock(&g_lock);
    return a;
}

bool o2n_ipc_release_alias(uint32_t handle) {
    bool dec = false;
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    if (s && s->aliases > 0u) {
        s->aliases--;
        dec = true;
    }
    o2n_spin_unlock(&g_lock);
    return dec;
}

static uint32_t sm_handle(void) {
    uint32_t h = 0;
    o2n_spin_lock(&g_lock);
    for (uint32_t i = 0; i < SESS_MAX; i++) {
        if (g_sess[i].handle && o2n_strcmp(g_sess[i].name, "sm:") == 0) {
            h = g_sess[i].handle;
            break;
        }
    }
    o2n_spin_unlock(&g_lock);
    return h;
}

static uint32_t domain_of_locked(uint32_t handle) {
    Sess *s = find_locked(handle);
    return s ? s->domain : 0u;
}

static uint32_t domain_make(uint32_t handle) {
    uint32_t d = 0;
    o2n_spin_lock(&g_lock);
    Sess *s = find_locked(handle);
    if (!s) {
        s = find_locked(0u);
        if (s) {
            s->handle = handle;
            o2n_snprintf(s->name, sizeof(s->name), "h%x", handle);
        }
    }
    if (s) {
        if (!s->domain) s->domain = ++g_domain_next;
        d = s->domain;
    }
    o2n_spin_unlock(&g_lock);
    return d;
}

static void domain_share(uint32_t parent, uint32_t clone) {
    o2n_spin_lock(&g_lock);
    Sess *p = find_locked(parent);
    Sess *c = find_locked(clone);
    if (p && c && p->domain) c->domain = p->domain;
    o2n_spin_unlock(&g_lock);
}

static bool is_local_id(uint32_t id) {
    return id > O2N_IPC_LOCAL_ID_BASE && (id - O2N_IPC_LOCAL_ID_BASE) <= 0xFFFFu;
}

static Obj *obj_find_locked(uint32_t domain, uint32_t id) {
    for (uint32_t k = 0; k < OBJ_MAX; k++) {
        if (g_objs[k].domain != 0u && g_objs[k].id == id &&
            (is_local_id(id) || g_objs[k].domain == domain)) {
            return &g_objs[k];
        }
    }
    return NULL;
}

static Obj *obj_free_locked(void) {
    for (uint32_t k = 0; k < OBJ_MAX; k++) {
        if (g_objs[k].domain == 0u) return &g_objs[k];
    }
    return NULL;
}

static void obj_set_tag(uint32_t handle, uint32_t id, O2nIface iface, uint8_t tag) {
    if (!handle || iface == O2N_IF_NONE) return;
    bool full = false;
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    if (d) {
        Obj *o = obj_find_locked(d, id);
        if (!o) o = obj_free_locked();
        if (o) {
            o->domain = d;
            o->id = id;
            o->iface = (uint8_t)iface;
            o->tag = tag;
        } else {
            full = true;
        }
    }
    o2n_spin_unlock(&g_lock);
    if (full) O2N_ERR("ipc: object table full; object %u (%s) is not followed",
                      id, o2n_iface_name(iface));
}

static void obj_set(uint32_t handle, uint32_t id, O2nIface iface) {
    obj_set_tag(handle, id, iface, 0u);
}

static uint8_t obj_tag(uint32_t handle, uint32_t id) {
    uint8_t tag = 0;
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    Obj *o = d ? obj_find_locked(d, id) : NULL;
    if (o) tag = o->tag;
    o2n_spin_unlock(&g_lock);
    return tag;
}

static O2nIface obj_iface(uint32_t handle, uint32_t id) {
    O2nIface iface = O2N_IF_NONE;
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    Obj *o = d ? obj_find_locked(d, id) : NULL;
    if (o) iface = (O2nIface)o->iface;
    o2n_spin_unlock(&g_lock);
    return iface;
}

static void obj_del(uint32_t handle, uint32_t id) {
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    Obj *o = d ? obj_find_locked(d, id) : NULL;
    if (o) o2n_memset(o, 0, sizeof(*o));
    o2n_spin_unlock(&g_lock);
}

static void obj_forget_locked(uint32_t handle) {
    uint32_t d = domain_of_locked(handle);
    if (!d) return;
    for (uint32_t i = 0; i < SESS_MAX; i++) {
        if (g_sess[i].handle && g_sess[i].handle != handle && g_sess[i].domain == d)
            return;
    }
    for (uint32_t k = 0; k < OBJ_MAX; k++) {
        if (g_objs[k].domain == d) o2n_memset(&g_objs[k], 0, sizeof(g_objs[k]));
    }
}

bool o2n_ipc_find_object(O2nIface iface, uint32_t *handle, uint32_t *object_id) {
    bool found = false;
    o2n_spin_lock(&g_lock);
    for (uint32_t k = 0; k < OBJ_MAX && !found; k++) {
        if (!g_objs[k].domain || g_objs[k].iface != (uint8_t)iface || is_local_id(g_objs[k].id))
            continue;
        for (uint32_t i = 0; i < SESS_MAX; i++) {
            if (g_sess[i].handle && g_sess[i].domain == g_objs[k].domain) {
                if (handle) *handle = g_sess[i].handle;
                if (object_id) *object_id = g_objs[k].id;
                found = true;
                break;
            }
        }
    }
    o2n_spin_unlock(&g_lock);
    return found;
}

static bool first_seen(O2nIface iface, uint32_t cmd, uint32_t what) {
    uint64_t key = ((uint64_t)iface << 24) | ((uint64_t)what << 20) | (cmd & 0xFFFFFu);
    bool is_new = false;
    o2n_spin_lock(&g_lock);
    bool hit = false;
    for (uint32_t i = 0; i < g_seen_count; i++) {
        if (g_seen[i] == key) { hit = true; break; }
    }
    if (!hit && g_seen_count < SEEN_MAX) {
        g_seen[g_seen_count++] = key;
        is_new = true;
    }
    o2n_spin_unlock(&g_lock);
    return is_new;
}

void o2n_ipc_forget(uint32_t handle) {
    if (!handle) return;
    o2n_spin_lock(&g_lock);
    obj_forget_locked(handle);
    Sess *s = find_locked(handle);
    if (s) o2n_memset(s, 0, sizeof(*s));
    o2n_spin_unlock(&g_lock);
}

uint32_t o2n_ipc_take_all(uint32_t *out, uint32_t max) {
    uint32_t n = 0;
    o2n_spin_lock(&g_lock);
    for (uint32_t i = 0; i < SESS_MAX && n < max; i++) {
        if (g_sess[i].handle) {
            out[n++] = g_sess[i].handle;
            o2n_memset(&g_sess[i], 0, sizeof(g_sess[i]));
        }
    }
    o2n_memset(g_objs, 0, sizeof(g_objs));
    o2n_spin_unlock(&g_lock);
    return n;
}

void o2n_ipc_handle_name(uint32_t handle, char *out, size_t outsz) {
    o2n_spin_lock(&g_lock);
    Sess *s = handle ? find_locked(handle) : NULL;
    if (s && s->name[0]) o2n_strlcpy(out, s->name, outsz);
    else o2n_snprintf(out, outsz, "h%x", handle);
    o2n_spin_unlock(&g_lock);
}

static void sm_rename(O2nIpcCall *c, void *msg, size_t cap) {
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || r.payload_size < 8u) return;
    uint8_t *p = (uint8_t *)msg + (r.payload - (const uint8_t *)msg);
    o2n_memcpy(p, "audout:u", 8u);
    c->aud_open = true;
    uint32_t bit = 0x80000000u;
    if (!(__atomic_fetch_or(&g_aud_logged, bit, __ATOMIC_RELAXED) & bit)) {
        O2N_INFO("ipc sm: \"aud:u\" is the Switch 2 audio entry, which a Switch 1 lacks; asking for \"audout:u\" in its place (the runtime answers aud:u's commands)");
    }
}

static uint32_t applet_id_s1(uint32_t id) {
    if (id == 0x01020011u) return 0x11u;
    if ((id & 0xFFFFFF00u) == 0x01000000u) {
        uint32_t lo = id & 0xFFu;
        if ((lo >= 0x0Au && lo <= 0x1Au) || lo == 0x22u || (lo >= 0x50u && lo <= 0x52u))
            return lo;
    }
    return id;
}

static void applet_id_xlate(O2nIpcCall *c, void *msg, size_t cap) {
    if (c->iface != O2N_IF_AM_APPLET_CREATOR || (c->req.cmd != 0u && c->req.cmd != 3u)) return;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif || r.payload_size < 4u) return;
    uint8_t *p = (uint8_t *)msg + (r.payload - (const uint8_t *)msg);
    uint32_t from = o2n_rd32(p);
    uint32_t to = applet_id_s1(from);
    if (to == from) return;
    o2n_wr32(p, to);
    c->arg_changed = true;
    uint32_t b = (to >= 0x50u) ? (to - 0x20u) : to;
    if (b < 32u) {
        uint32_t mask = 1u << b;
        if (!(__atomic_fetch_or(&g_applet_xlated, mask, __ATOMIC_RELAXED) & mask))
            O2N_INFO("ipc %s %s %u: Switch 2 library applet ID 0x%x sent as Switch 1 0x%x",
                     c->name, o2n_iface_name(c->iface), c->req.cmd, from, to);
    }
}

int o2n_ipc_translate(O2nIpcCall *c, void *msg, size_t cap) {
    if (c->sm_get && o2n_strcmp(c->sm_name, "aud:u") == 0) {
        sm_rename(c, msg, cap);
        return -1;
    }
    aud_revision(c, msg, cap);
    caps_save(c, msg, cap);
    bsd_register(c, msg, cap);
    if (c->iface == O2N_IF_LDN_USER && c->parsed && !c->req.control && c->req.cmif) {
        ldn_fix_id(c, msg, cap);
        ldn_rescan(c, msg, cap);
    }
    if (!c->parsed || c->req.control || c->req.tipc || !c->req.cmif ||
        !c->req.domain || c->req.domain_cmd != 1u)
        return -1;

    int ret = -1;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif) return -1;

    for (uint32_t k = 0; k < sizeof(k_xlate) / sizeof(k_xlate[0]); k++) {
        if (c->iface == k_xlate[k].iface && c->req.cmd == k_xlate[k].from) {
            uint8_t *cmdp = (uint8_t *)msg + (r.payload - (const uint8_t *)msg) - 8u;
            o2n_wr32(cmdp, k_xlate[k].to);
            c->sent_as = (int32_t)k_xlate[k].to;
            uint32_t mask = 1u << (k & 31u);
            if (!(__atomic_fetch_or(&g_xlate_logged, mask, __ATOMIC_RELAXED) & mask))
                O2N_INFO("ipc %s %s: Switch 2 %s (command %u) sent as Switch 1 command %u",
                         c->name, o2n_iface_name(c->iface), k_xlate[k].what,
                         k_xlate[k].from, k_xlate[k].to);
            ret = (int)k;
            break;
        }
    }

    applet_id_xlate(c, msg, cap);

    for (uint32_t k = 0; k < sizeof(k_xarg) / sizeof(k_xarg[0]); k++) {
        if (c->iface == k_xarg[k].iface && c->req.cmd == k_xarg[k].cmd &&
            r.payload_size >= k_xarg[k].offset + 4u) {
            uint8_t *p = (uint8_t *)msg + (r.payload - (const uint8_t *)msg) + k_xarg[k].offset;
            if (o2n_rd32(p) == k_xarg[k].from) {
                o2n_wr32(p, k_xarg[k].to);
                c->arg_changed = true;
                uint32_t mask = 1u << (k & 31u);
                if (!(__atomic_fetch_or(&g_xarg_logged, mask, __ATOMIC_RELAXED) & mask))
                    O2N_INFO("ipc %s %s %u: Switch 2 %s 0x%x sent as Switch 1 0x%x",
                             c->name, o2n_iface_name(c->iface), c->req.cmd,
                             k_xarg[k].what, k_xarg[k].from, k_xarg[k].to);
            }
        }
    }
    return ret;
}

static uint64_t key_of(const char *name, const O2nIpcMsg *req) {
    uint64_t h = 0xCBF29CE484222325ull;
    const uint64_t p = 0x100000001B3ull;
    for (const char *s = name; *s; s++) {
        h ^= (uint8_t)*s;
        h *= p;
    }
    uint32_t parts[4] = {
        req->domain ? req->object_id : 0xFFFFFFFFu,
        req->cmd,
        (req->tipc ? 1u : 0u) | (req->control ? 2u : 0u),
        req->type
    };
    for (int i = 0; i < 4; i++) {
        for (int b = 0; b < 4; b++) {
            h ^= (uint8_t)((parts[i] >> (b * 8)) & 0xFFu);
            h *= p;
        }
    }
    return h ? h : 1ull;
}

static void count(uint64_t key, const O2nIpcCall *c, bool fail,
                  uint32_t *calls, uint32_t *fails, uint32_t *streak) {
    uint32_t mask = KEY_MAX - 1u;
    uint32_t idx = (uint32_t)(key & mask);
    o2n_spin_lock(&g_lock);
    g_calls++;
    if (fail) g_failures++;
    Key *slot = NULL;
    for (uint32_t p = 0; p < KEY_MAX; p++) {
        Key *k = &g_keys[(idx + p) & mask];
        if (!k->key) {
            if (g_key_count >= (KEY_MAX * 3u) / 4u) break;
            k->key = key;
            g_key_count++;
            const char *tag = c->req.tipc ? "t" : (c->req.control ? "c" : "");
            if (c->req.domain)
                o2n_snprintf(k->label, sizeof(k->label), "%s.%u %s%u",
                             c->name, c->req.object_id, tag, c->req.cmd);
            else
                o2n_snprintf(k->label, sizeof(k->label), "%s %s%u",
                             c->name, tag, c->req.cmd);
            slot = k;
            break;
        }
        if (k->key == key) {
            slot = k;
            break;
        }
    }
    if (slot) {
        *calls = slot->calls++;
        *fails = slot->fails;
        if (fail) {
            slot->fails++;
            slot->streak++;
        } else {
            slot->streak = 0;
        }
        *streak = slot->streak;
    } else {
        *calls = 0xFFFFFFFFu;
        *fails = 0;
        *streak = 0;
    }
    o2n_spin_unlock(&g_lock);
}

void o2n_ipc_stats(uint32_t *keys, uint64_t *calls, uint64_t *failures) {
    o2n_spin_lock(&g_lock);
    if (keys) *keys = g_key_count;
    if (calls) *calls = g_calls;
    if (failures) *failures = g_failures;
    o2n_spin_unlock(&g_lock);
}

void o2n_ipc_log_busiest(void) {
    const Key *top[3] = { NULL, NULL, NULL };
    uint32_t top_d[3] = { 0, 0, 0 };
    char labels[3][KEY_LABEL];
    uint32_t total = 0;
    o2n_spin_lock(&g_lock);
    for (uint32_t i = 0; i < KEY_MAX; i++) {
        if (!g_keys[i].key) continue;
        uint32_t d = g_keys[i].calls - g_keys[i].mark;
        g_keys[i].mark = g_keys[i].calls;
        if (!d) continue;
        total += d;
        for (int j = 0; j < 3; j++) {
            if (d > top_d[j]) {
                for (int m = 2; m > j; m--) {
                    top_d[m] = top_d[m - 1];
                    top[m] = top[m - 1];
                    o2n_strlcpy(labels[m], labels[m - 1], KEY_LABEL);
                }
                top_d[j] = d;
                top[j] = &g_keys[i];
                o2n_strlcpy(labels[j], g_keys[i].label, KEY_LABEL);
                break;
            }
        }
    }
    o2n_spin_unlock(&g_lock);
    if (!total) {
        O2N_INFO("ipc: no calls since the last status line");
        return;
    }
    O2N_INFO("ipc: %u calls since the last status line; busiest: %s x%u, %s x%u, %s x%u",
             total,
             top[0] ? labels[0] : "-", top_d[0],
             top[1] ? labels[1] : "-", top_d[1],
             top[2] ? labels[2] : "-", top_d[2]);
}

static bool aud_rev_fix(uint8_t *p) {
    uint32_t v = o2n_rd32(p);
    if ((v & AUD_REV_MASK) != AUD_REV_S2) return false;
    o2n_wr32(p, (v & ~AUD_REV_MASK) | AUD_REV_S1);
    return true;
}

static void aud_rev_log(const O2nIpcCall *c, uint32_t bit, const char *where, uint32_t rev) {
    if (__atomic_fetch_or(&g_aud_rev_logged, bit, __ATOMIC_RELAXED) & bit) return;
    char d = (char)((rev >> 24) & 0xFFu);
    O2N_INFO("ipc %s command %u: the Switch 2 audio renderer revision \"REv%c\" in %s sent as \"REV%c\", the Switch 1 form of the same revision",
             c->name, c->req.cmd, d, where, d);
}

static void aud_pools(const AudUpdate *u, uint64_t addr, uint64_t size) {
    if (!g_commit || !g_readable || !g_readable(addr, AUD_UPDATE_HEADER)) return;
    const uint8_t *p = (const uint8_t *)(uintptr_t)addr;
    uint32_t off = AUD_UPDATE_HEADER + o2n_rd32(p + 4u);
    uint32_t len = o2n_rd32(p + 8u);
    if (!len || (len % AUD_POOL_BYTES) != 0u || off > size || len > size - off) return;
    if (!g_readable(addr + off, len)) return;
    for (uint32_t i = 0; i < len; i += AUD_POOL_BYTES) {
        const uint8_t *e = p + off + i;
        uint32_t state = o2n_rd32(e + 16u);
        if (state != AUD_POOL_REQUEST_ATTACH) continue;
        uint64_t base = o2n_rd64(e);
        uint64_t plen = o2n_rd64(e + 8u);
        if (!plen || base + plen < base) continue;
        uint32_t rc = g_commit(base, plen);
        if (__atomic_fetch_add(&g_aud_pool_logs, 1u, __ATOMIC_RELAXED) < AUD_POOL_LOGS) {
            O2N_INFO("ipc %s command %u: memory pool [0x%llx, +0x%llx) to attach, mapped first for the audio DSP -> 0x%x",
                     u->c->name, u->c->req.cmd,
                     (unsigned long long)base, (unsigned long long)plen, rc);
        }
    }
}

static void aud_update_buffer(void *ctx, uint64_t addr, uint64_t size) {
    if (size < AUD_UPDATE_HEADER + 4u) return;
    AudUpdate *u = (AudUpdate *)ctx;
    aud_pools(u, addr, size);
    if (!g_writable || !g_writable(addr, AUD_UPDATE_HEADER + 4u)) {
        if (g_readable && g_readable(addr, 4u)) {
            uint32_t v = o2n_rd32((const uint8_t *)(uintptr_t)addr);
            if ((v & AUD_REV_MASK) == AUD_REV_S2 &&
                !(__atomic_fetch_or(&g_aud_rev_logged, 4u, __ATOMIC_RELAXED) & 4u)) {
                O2N_ERR("ipc %s command %u: the update at 0x%llx has the Switch 2 renderer revision, but its memory is not writable: sent unchanged",
                        u->c->name, u->c->req.cmd, (unsigned long long)addr);
            }
        }
        return;
    }
    uint8_t *p = (uint8_t *)(uintptr_t)addr;
    uint32_t rev = o2n_rd32(p);
    bool ch = aud_rev_fix(p);
    ch = aud_rev_fix(p + AUD_UPDATE_HEADER) || ch;
    if (ch) {
        u->changed = true;
        aud_rev_log(u->c, 2u, "the update header and its behaviour section", rev);
    }
}

static void aud_revision(O2nIpcCall *c, void *msg, size_t cap) {
    if (!c->parsed || c->req.domain || c->req.control || c->req.tipc || !c->req.cmif) return;
    if (o2n_strcmp(c->name, "audren:u") == 0 &&
        (c->req.cmd == 0u || c->req.cmd == 1u || c->req.cmd == 3u)) {
        O2nIpcMsg r;
        if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) == 0 &&
            r.payload_size >= AUD_PARAM_REV + 4u) {
            uint8_t *p = (uint8_t *)msg + (r.payload - (const uint8_t *)msg) + AUD_PARAM_REV;
            uint32_t rev = o2n_rd32(p);
            if (aud_rev_fix(p)) {
                c->arg_changed = true;
                aud_rev_log(c, 1u, "the renderer parameter", rev);
            }
        }
    } else if ((o2n_strcmp(c->name, "audren:u:0") == 0 ||
                o2n_strcmp(c->name, "audren:u:3") == 0) &&
               (c->req.cmd == 4u || c->req.cmd == 10u)) {
        AudUpdate u = { c, false };
        walk_buffers(msg, cap, true, aud_update_buffer, &u);
        if (u.changed) c->arg_changed = true;
    }
}

static bool caps_once(uint32_t bit) {
    return (__atomic_fetch_or(&g_caps_logged, bit, __ATOMIC_RELAXED) & bit) == 0u;
}

void o2n_ipc_album_scale(const uint8_t *src, uint8_t *dst) {
    for (uint32_t dy = 0; dy < CAPS_S1_H; dy += 2u) {
        uint32_t sy = (dy / 2u) * 3u;
        const uint8_t *r0 = src + (size_t)sy * CAPS_S2_W * 4u;
        const uint8_t *r1 = r0 + (size_t)CAPS_S2_W * 4u;
        const uint8_t *r2 = r1 + (size_t)CAPS_S2_W * 4u;
        uint8_t *o0 = dst + (size_t)dy * CAPS_S1_W * 4u;
        uint8_t *o1 = o0 + (size_t)CAPS_S1_W * 4u;
        for (uint32_t dx = 0; dx < CAPS_S1_W; dx += 2u) {
            uint32_t sx = (dx / 2u) * 3u;
            size_t x0 = (size_t)sx * 4u;
            size_t x1 = x0 + 4u;
            size_t x2 = x1 + 4u;
            size_t ox0 = (size_t)dx * 4u;
            size_t ox1 = ox0 + 4u;
            for (uint32_t ch = 0; ch < 4u; ch++) {
                uint32_t a0 = (2u * r0[x0 + ch] + r0[x1 + ch] + 1u) / 3u;
                uint32_t a1 = (r0[x1 + ch] + 2u * r0[x2 + ch] + 1u) / 3u;
                uint32_t b0 = (2u * r1[x0 + ch] + r1[x1 + ch] + 1u) / 3u;
                uint32_t b1 = (r1[x1 + ch] + 2u * r1[x2 + ch] + 1u) / 3u;
                uint32_t c0 = (2u * r2[x0 + ch] + r2[x1 + ch] + 1u) / 3u;
                uint32_t c1 = (r2[x1 + ch] + 2u * r2[x2 + ch] + 1u) / 3u;
                o0[ox0 + ch] = (uint8_t)((2u * a0 + b0 + 1u) / 3u);
                o0[ox1 + ch] = (uint8_t)((2u * a1 + b1 + 1u) / 3u);
                o1[ox0 + ch] = (uint8_t)((b0 + 2u * c0 + 1u) / 3u);
                o1[ox1 + ch] = (uint8_t)((b1 + 2u * c1 + 1u) / 3u);
            }
        }
    }
}

static void caps_save(O2nIpcCall *c, void *msg, size_t cap) {
    if (!c->parsed || c->req.control || c->req.tipc || !c->req.cmif) return;
    if (o2n_strcmp(c->name, "caps:su") != 0) return;
    uint32_t want_a = (c->req.cmd == 203u) ? 1u :
                      ((c->req.cmd == 205u || c->req.cmd == 210u) ? 2u : 0u);
    if (!want_a) return;
    if (c->req.domain) {
        if (caps_once(32u))
            O2N_ERR("ipc caps:su %u: an album save on a domain session, which the runtime does not convert; sent unchanged",
                    c->req.cmd);
        return;
    }
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || r.payload_size < CAPS_ATTR_SIZE) {
        if (caps_once(1u))
            O2N_ERR("ipc caps:su %u: unexpected message layout; sent unchanged", c->req.cmd);
        return;
    }
    uint8_t *b = (uint8_t *)msg;
    uint32_t h0 = o2n_rd32(b);
    uint32_t h1 = o2n_rd32(b + 4u);
    uint32_t n_x = (h0 >> 16) & 15u;
    uint32_t n_a = (h0 >> 20) & 15u;
    if (n_a != want_a) {
        if (caps_once(1u))
            O2N_ERR("ipc caps:su %u: expected %u input buffer(s), got %u; sent unchanged",
                    c->req.cmd, want_a, n_a);
        return;
    }
    size_t off = 8u;
    if (h1 >> 31) {
        if (off + 4u > cap) return;
        uint32_t sh = o2n_rd32(b + off);
        off += 4u + ((sh & 1u) ? 8u : 0u) + 4u * (((sh >> 1) & 15u) + ((sh >> 5) & 15u));
    }
    off += (size_t)n_x * 8u;
    if (off + (size_t)n_a * 12u > cap) {
        if (caps_once(1u))
            O2N_ERR("ipc caps:su %u: buffer descriptor out of bounds; sent unchanged", c->req.cmd);
        return;
    }
    uint8_t *d = b + off;
    uint64_t p_addr = 0, p_size = 0, o_size = 0;
    a_desc_read(d, &p_addr, &p_size);
    if (n_a == 2u) {
        uint64_t oa = 0;
        a_desc_read(d + 12u, &oa, &o_size);
    }
    uint8_t *attr = b + (r.payload - b);
    if (caps_once(64u)) {
        O2N_INFO("ipc caps:su %u: first save pic 0x%llx bytes mode %u, other 0x%llx, attr %08x %08x %08x %08x +30=%02x +31=%02x",
                 c->req.cmd, (unsigned long long)p_size, (unsigned)(o2n_rd32(d + 8u) & 3u),
                 (unsigned long long)o_size,
                 o2n_rd32(attr), o2n_rd32(attr + 4u), o2n_rd32(attr + 8u), o2n_rd32(attr + 12u),
                 attr[0x30], attr[0x31]);
    }
    if (attr[0x30] || attr[0x31]) {
        attr[0x30] = 0;
        attr[0x31] = 0;
        c->arg_changed = true;
        if (caps_once(2u))
            O2N_INFO("ipc caps:su %u: cleared Switch 2 album attribute bytes +0x30/+0x31", c->req.cmd);
    }
    uint32_t kind = o2n_rd32(attr);
    if (kind == 0u) return;
    if (kind != 1u) {
        if (caps_once(4u))
            O2N_ERR("ipc caps:su %u: unknown album picture size kind %u; sent unchanged", c->req.cmd, kind);
        return;
    }
    if (p_size < CAPS_S2_BYTES || !g_readable || !g_readable(p_addr, CAPS_S2_BYTES) || !g_scratch_alloc) {
        if (caps_once(8u))
            O2N_ERR("ipc caps:su %u: cannot scale 1920x1080 screenshot (size 0x%llx); sent unchanged",
                    c->req.cmd, (unsigned long long)p_size);
        return;
    }
    uint8_t *copy = (uint8_t *)g_scratch_alloc(0x1000u, CAPS_S1_BYTES);
    if (!copy) {
        if (caps_once(8u))
            O2N_ERR("ipc caps:su %u: no scratch memory for 1280x720 scaled screenshot", c->req.cmd);
        return;
    }
    o2n_ipc_album_scale((const uint8_t *)(uintptr_t)p_addr, copy);
    a_desc_write(d, (uint64_t)(uintptr_t)copy, CAPS_S1_BYTES);
    o2n_wr32(attr, 0u);
    c->scratch = copy;
    c->arg_changed = true;
    if (caps_once(16u))
        O2N_INFO("ipc caps:su %u: scaled Switch 2 1920x1080 screenshot down to 1280x720 for Switch 1 album",
                 c->req.cmd);
}

static bool applet_line(void) {
    return __atomic_fetch_add(&g_applet_lines, 1u, __ATOMIC_RELAXED) < APPLET_LINES;
}

bool o2n_ipc_kbd_config_fix(uint8_t *cfg, uint64_t size, O2nKbdFix *f) {
    if (size != O2N_KBD_GEN2_SIZE) return false;
    uint8_t newline = cfg[0x1Bu];
    uint8_t utf8 = cfg[0x3AAu];
    uint8_t blur = cfg[0x3ABu];
    uint32_t text_off = o2n_rd32(cfg + 0x3BCu);
    uint32_t text_len = o2n_rd32(cfg + 0x3C0u);
    uint32_t dict_entries = o2n_rd32(cfg + 0x3C8u);
    uint8_t text_check = cfg[0x48Du];
    uint8_t no_cancel = cfg[0x48Eu];
    uint8_t trigger = cfg[0x48Fu];
    uint8_t grouping[32];
    o2n_memcpy(grouping, cfg + 0x490u, 32u);

    if (f) {
        f->utf8 = utf8;
        f->newline = newline;
        f->blur = blur;
        f->text_check = text_check;
        f->text_off = text_off;
        f->text_len = text_len;
        f->dict_entries = dict_entries;
    }

    cfg[0x3BCu] = newline;
    cfg[0x3BDu] = utf8;
    cfg[0x3BEu] = blur;
    cfg[0x3BFu] = 0u;
    o2n_wr32(cfg + 0x3C0u, text_off);
    o2n_wr32(cfg + 0x3C4u, text_len);
    o2n_wr32(cfg + 0x3C8u, 0u);
    o2n_wr32(cfg + 0x3CCu, 0u);
    o2n_memset(cfg + 0x3D0u, 0, 4u);
    o2n_memcpy(cfg + 0x3D4u, grouping, 32u);
    o2n_memset(cfg + 0x4B4u, 0, 15u);
    cfg[0x4B5u] = no_cancel;
    cfg[0x4C3u] = trigger;
    return true;
}

static void kbd_config_write(const O2nIpcCall *c) {
    if (g_applet_id != 0x01020011u || c->buf_off != 0u || c->buf_size != O2N_KBD_GEN2_SIZE) return;
    if (!g_writable || !g_writable(c->buf_addr, c->buf_size)) {
        O2N_ERR("applet 0x%x: the keyboard configuration is not writable here; sent in the Switch 2 layout (the text comes back as UTF-16)",
                g_applet_id);
        return;
    }
    O2nKbdFix fx;
    if (o2n_ipc_kbd_config_fix((uint8_t *)(uintptr_t)c->buf_addr, c->buf_size, &fx)) {
        O2N_INFO("applet 0x%x: converted Switch 2 keyboard config to Switch 1 layout (utf8=%u newline=%u blur=%u text_off=0x%x text_len=%u dict=%u)",
                 g_applet_id, fx.utf8, fx.newline, fx.blur, fx.text_off, fx.text_len, fx.dict_entries);
    }
}

static const char *applet_name(uint32_t id) {
    static const char *const k_names[] = {
        "auth", "cabinet", "controller", "data erase", "error",
        "net connect", "player select", "swkbd", "mii edit", "web",
        "shop", "photo viewer", "offline web", "login share",
        "wifi web auth", "my page", "my page 2"
    };
    if (id >= 0x0Au && id <= 0x1Au) return k_names[id - 0x0Au];
    if (id == 0x22u || (id >= 0x50u && id <= 0x52u)) return "user select (newer mode)";
    return "unknown";
}

static void result_text(uint32_t rc, char *out, size_t n) {
    if (!rc) {
        o2n_strlcpy(out, "success", n);
        return;
    }
    o2n_snprintf(out, n, "0x%x, 2%03u-%04u", rc, rc & 0x1FFu, (rc >> 9) & 0x1FFFu);
}

static void first_buf(void *ctx, uint64_t addr, uint64_t size) {
    FirstBuf *f = (FirstBuf *)ctx;
    if (f->size == 0u) {
        f->addr = addr;
        f->size = size;
    }
}

static void applet_dump(const O2nIpcCall *c, const char *what) {
    if (!applet_line()) return;
    char hex[APPLET_DUMP * 3u + 16u];
    hex[0] = '\0';
    bool has_data = false;
    if (c->buf_size && g_readable) {
        size_t n = c->buf_size < APPLET_DUMP ? (size_t)c->buf_size : APPLET_DUMP;
        if (g_readable(c->buf_addr, n)) {
            const uint8_t *p = (const uint8_t *)(uintptr_t)c->buf_addr;
            size_t pos = 0;
            for (size_t i = 0; i < n; i++) {
                if (i && (i % 4u) == 0u && pos + 1u < sizeof(hex)) hex[pos++] = ' ';
                pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos, "%02x", p[i]);
            }
            has_data = true;
        }
    }
    O2N_INFO("applet 0x%x: storage %s at +0x%lx, 0x%lx bytes%s%s",
             g_applet_id, what, (unsigned long)c->buf_off, (unsigned long)c->buf_size,
             has_data ? ": " : "", has_data ? hex : "");
}

static void applet_begin(O2nIpcCall *c, const void *msg, size_t cap) {
    const uint8_t *p = c->req.payload;
    size_t n = c->req.payload_size;
    if (c->iface == O2N_IF_AM_APPLET_CREATOR) {
        if ((c->req.cmd == 0u || c->req.cmd == 3u) && n >= 8u) {
            uint32_t id = o2n_rd32(p);
            g_applet_id = id;
            if (applet_line())
                O2N_INFO("applet 0x%x: CreateLibraryApplet (%s) cmd %u",
                         id, applet_name(applet_id_s1(id)), c->req.cmd);
            if (id > 0xFFu && applet_id_s1(id) == id)
                O2N_ERR("applet 0x%x: unknown Switch 2 library applet ID", id);
        } else if ((c->req.cmd == 10u || c->req.cmd == 12u) && n >= 8u) {
            if (applet_line())
                O2N_INFO("applet 0x%x: CreateStorage size 0x%llx",
                         g_applet_id, (unsigned long long)o2n_rd64(p));
        } else if (c->req.cmd == 11u && n >= 16u) {
            if (applet_line())
                O2N_INFO("applet 0x%x: CreateTransferMemoryStorage size 0x%llx writable=%u",
                         g_applet_id, (unsigned long long)o2n_rd64(p), p[8] & 1u);
        }
    } else if (c->iface == O2N_IF_AM_LA_ACCESSOR) {
        const char *w = NULL;
        switch (c->req.cmd) {
        case 10u: w = "Start"; break;
        case 20u: w = "RequestExit"; break;
        case 25u: w = "Terminate"; break;
        case 100u: w = "PushInData"; break;
        case 103u: w = "PushInteractiveInData"; break;
        default: break;
        }
        if (w && applet_line()) {
            if (c->req.num_in_objects)
                O2N_INFO("applet 0x%x: %s (obj %u)", g_applet_id, w, c->req.in_objects[0]);
            else
                O2N_INFO("applet 0x%x: %s", g_applet_id, w);
        }
    } else if (c->iface == O2N_IF_AM_STORAGE_ACCESSOR) {
        if ((c->req.cmd == 10u || c->req.cmd == 11u) && n >= 8u) {
            FirstBuf fb = { 0, 0 };
            walk_buffers(msg, cap, false, first_buf, &fb);
            c->buf_off = o2n_rd64(p);
            c->buf_addr = fb.addr;
            c->buf_size = fb.size;
            if (c->req.cmd == 10u) {
                kbd_config_write(c);
                applet_dump(c, "write");
            }
        }
    }
}

static void applet_end(const O2nIpcCall *c, uint32_t result) {
    if (!c->parsed || !c->req.domain || !c->req.cmif || c->req.control) return;
    char rs[48];
    result_text(result, rs, sizeof(rs));
    if (c->iface == O2N_IF_AM_APPLET_CREATOR && (c->req.cmd == 0u || c->req.cmd == 3u)) {
        if (applet_line())
            O2N_INFO("applet 0x%x: create -> %s", g_applet_id, rs);
    } else if (c->iface == O2N_IF_AM_LA_ACCESSOR) {
        if (c->req.cmd == 30u && applet_line()) {
            O2N_INFO("applet 0x%x: GetResult (how the applet ended) -> %s", g_applet_id, rs);
        } else if (result != 0u && (c->req.cmd == 10u || c->req.cmd == 101u || c->req.cmd == 104u) &&
                   applet_line()) {
            O2N_INFO("applet 0x%x: accessor cmd %u -> %s", g_applet_id, c->req.cmd, rs);
        }
    } else if (c->iface == O2N_IF_AM_STORAGE_ACCESSOR && c->req.cmd == 11u && result == 0u) {
        applet_dump(c, "read");
    }
}

int o2n_ipc_operation_mode(void) {
    return __atomic_load_n(&g_op_mode, __ATOMIC_RELAXED);
}

static const char *am_message_name(uint32_t m) {
    switch (m) {
    case 4u: return "exit request";
    case 15u: return "focus state changed";
    case 16u: return "resume";
    case 30u: return "operation mode changed";
    case 31u: return "performance mode changed";
    case 51u: return "request to display";
    case 90u: return "Capture button short press";
    case 92u: return "screenshot taken";
    case 93u: return "recording saved";
    default: return "unknown";
    }
}

static void am_note(const O2nIpcCall *c, const O2nIpcMsg *resp) {
    if (!resp || !resp->cmif || resp->control || resp->result != 0u || resp->payload_size < 4u) return;
    if (c->iface != O2N_IF_AM_COMMON_STATE) return;
    uint64_t up = g_clock_ms ? g_clock_ms() : 0ull;
    if (c->req.cmd == 1u) {
        uint32_t m = o2n_rd32(resp->payload);
        if (__atomic_fetch_add(&g_am_lines, 1u, __ATOMIC_RELAXED) < AM_LINES)
            O2N_INFO("am: message %u (%s) to the game at uptime %lu ms",
                     m, am_message_name(m), (unsigned long)up);
    } else if (c->req.cmd == 9u) {
        int f = (int)resp->payload[0];
        if (__atomic_exchange_n(&g_focus, f, __ATOMIC_RELAXED) != f) {
            const char *fn = (f == 1) ? "InFocus" : (f == 2) ? "OutOfFocus" : (f == 3) ? "Background" : "unknown";
            O2N_INFO("am: focus state changed to %d (%s) at uptime %lu ms", f, fn, (unsigned long)up);
            if (g_focus_hook) g_focus_hook(f);
        }
    } else if (c->req.cmd == 5u) {
        int op = (int)resp->payload[0];
        if (__atomic_exchange_n(&g_op_mode, op, __ATOMIC_RELAXED) != op)
            O2N_INFO("am: operation mode changed to %d at uptime %lu ms", op, (unsigned long)up);
    } else if (c->req.cmd == 6u) {
        int pm = (int)o2n_rd32(resp->payload);
        if (__atomic_exchange_n(&g_perf_mode, pm, __ATOMIC_RELAXED) != pm)
            O2N_INFO("am: performance mode changed to %d at uptime %lu ms", pm, (unsigned long)up);
    }
}

static void vib_buf(void *ctx, uint64_t addr, uint64_t size) {
    VibBufs *v = (VibBufs *)ctx;
    if (v->n < 4u) {
        v->addr[v->n] = addr;
        v->size[v->n] = size;
        v->n++;
    }
}

void o2n_ipc_set_vibration_gain(uint32_t percent) {
    g_vib_gain = percent ? percent : 100u;
    if (g_vib_gain != 100u)
        O2N_INFO("vibration: rumble strength x%u.%02u (vibration_gain %u%%), capped at full",
                 g_vib_gain / 100u, g_vib_gain % 100u, g_vib_gain);
}

static uint32_t vib_scale_word(uint32_t w) {
    if (w & 0x80000000u) return w;
    uint32_t exp = (w >> 23) & 0xFFu;
    if (exp == 0u || exp == 0xFFu) return w;
    uint64_t mant = (uint64_t)((w & 0x7FFFFFu) | 0x800000u);
    mant = (mant * g_vib_gain + 50u) / 100u;
    int32_t e = (int32_t)exp;
    while (mant >= (1ull << 24)) {
        mant >>= 1;
        e++;
    }
    while (mant && mant < (1ull << 23)) {
        mant <<= 1;
        e--;
    }
    if (e <= 0 || mant == 0ull) return 0u;
    if (e >= 127) return 0x3F800000u; /* clamp to 1.0f */
    return ((uint32_t)e << 23) | (uint32_t)(mant & 0x7FFFFFu);
}

static void vib_gain(const O2nIpcCall *c, void *msg, size_t cap) {
    if (g_vib_gain == 100u || !c->parsed || !c->req.cmif || c->req.control) return;
    if (o2n_strncmp(c->name, "hid", 3u) != 0) return;
    if (c->req.cmd == 201u && c->req.payload_size >= 24u) {
        uint8_t *p = (uint8_t *)msg + (c->req.payload - (const uint8_t *)msg);
        o2n_wr32(p + 8u, vib_scale_word(o2n_rd32(p + 8u)));
        o2n_wr32(p + 16u, vib_scale_word(o2n_rd32(p + 16u)));
    } else if (c->req.cmd == 206u) {
        VibBufs vb;
        o2n_memset(&vb, 0, sizeof(vb));
        walk_buffers(msg, cap, true, vib_buf, &vb);
        if (vb.n >= 2u && vb.size[1] >= 16u && g_writable && g_writable(vb.addr[1], vb.size[1])) {
            uint32_t n = (uint32_t)(vb.size[1] / 16u);
            if (n > 64u) n = 64u;
            uint8_t *p = (uint8_t *)(uintptr_t)vb.addr[1];
            for (uint32_t i = 0; i < n; i++, p += 16u) {
                o2n_wr32(p, vib_scale_word(o2n_rd32(p)));
                o2n_wr32(p + 8u, vib_scale_word(o2n_rd32(p + 8u)));
            }
        }
    }
}

static void vib_log(const O2nIpcCall *c, const void *msg, size_t cap) {
    if (!c->parsed || !c->req.cmif || c->req.control) return;
    if (o2n_strncmp(c->name, "hid", 3u) != 0) return;
    if (c->req.cmd == 200u && c->req.payload_size >= 4u) {
        if (__atomic_fetch_add(&g_vib_lines, 1u, __ATOMIC_RELAXED) < 80u)
            O2N_INFO("vibration: GetVibrationDeviceInfo handle 0x%08x", o2n_rd32(c->req.payload));
        return;
    }
    if (c->req.cmd != 201u && c->req.cmd != 206u) return;
    uint32_t call = __atomic_fetch_add(&g_vib_calls, 1u, __ATOMIC_RELAXED) + 1u;
    if (c->req.cmd == 201u && c->req.payload_size >= 24u) {
        uint32_t w[4];
        for (int i = 0; i < 4; i++) w[i] = o2n_rd32(c->req.payload + 8u + (size_t)i * 4u);
        bool nz = ((w[0] | w[2]) & 0x7FFFFFFFu) != 0u;
        if ((call <= 3u || nz) && __atomic_fetch_add(&g_vib_lines, 1u, __ATOMIC_RELAXED) < 80u)
            O2N_INFO("vibration: cmd %u call %u device %u/%u handle 0x%08x values %08x %08x %08x %08x%s",
                     c->req.cmd, call, 1u, 1u, o2n_rd32(c->req.payload),
                     w[0], w[1], w[2], w[3], nz ? " (nonzero)" : "");
    } else if (c->req.cmd == 206u) {
        VibBufs vb;
        o2n_memset(&vb, 0, sizeof(vb));
        walk_buffers(msg, cap, true, vib_buf, &vb);
        if (vb.n < 2u || !g_readable || !g_readable(vb.addr[1], vb.size[1])) return;
        uint32_t n = (uint32_t)(vb.size[1] / 16u);
        if (n > 16u) n = 16u;
        const uint8_t *p = (const uint8_t *)(uintptr_t)vb.addr[1];
        for (uint32_t i = 0; i < n; i++, p += 16u) {
            uint32_t w[4];
            for (int j = 0; j < 4; j++) w[j] = o2n_rd32(p + (size_t)j * 4u);
            bool nz = ((w[0] | w[2]) & 0x7FFFFFFFu) != 0u;
            if ((call <= 3u || nz) && __atomic_fetch_add(&g_vib_lines, 1u, __ATOMIC_RELAXED) < 80u)
                O2N_INFO("vibration: cmd %u call %u device %u/%u handle 0x%08x values %08x %08x %08x %08x%s",
                         c->req.cmd, call, i + 1u, n, 0u, w[0], w[1], w[2], w[3],
                         nz ? " (nonzero)" : "");
        }
    }
}

static FileSize *file_size_find_locked(uint32_t domain, uint32_t id) {
    for (uint32_t i = 0; i < FILE_SIZES_MAX; i++) {
        if (g_file_sizes[i].domain == domain && g_file_sizes[i].id == id)
            return &g_file_sizes[i];
    }
    return NULL;
}

static void file_size_set(uint32_t handle, uint32_t id, uint64_t size) {
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    if (d) {
        FileSize *e = file_size_find_locked(d, id);
        if (!e) {
            e = &g_file_sizes[g_file_next % FILE_SIZES_MAX];
            g_file_next++;
        }
        e->domain = d;
        e->id = id;
        e->size = size;
    }
    o2n_spin_unlock(&g_lock);
}

static void file_size_forget(uint32_t handle, uint32_t id) {
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    FileSize *e = d ? file_size_find_locked(d, id) : NULL;
    if (e) {
        e->domain = 0u;
        e->id = 0u;
    }
    o2n_spin_unlock(&g_lock);
}

static void file_size_forget_all(void) {
    o2n_spin_lock(&g_lock);
    o2n_memset(g_file_sizes, 0, sizeof(g_file_sizes));
    o2n_spin_unlock(&g_lock);
}

static bool file_size_get(uint32_t handle, uint32_t id, uint64_t *size) {
    bool ok = false;
    o2n_spin_lock(&g_lock);
    uint32_t d = domain_of_locked(handle);
    FileSize *e = d ? file_size_find_locked(d, id) : NULL;
    if (e) {
        *size = e->size;
        ok = true;
    }
    o2n_spin_unlock(&g_lock);
    return ok;
}

static bool plain_request(const void *msg) {
    const uint8_t *b = (const uint8_t *)msg;
    return (o2n_rd32(b) >> 16) == 0u && !(o2n_rd32(b + 4u) >> 31);
}

static void file_size_request(O2nIpcCall *c, const void *msg) {
    if (!c->parsed || !c->req.cmif || c->req.control || !c->req.domain ||
        c->req.domain_cmd != 1u || c->iface != O2N_IF_FS_FILE)
        return;
    if (c->req.cmd == 4u && plain_request(msg))
        c->fs_get_size = true;
    else if (c->req.cmd == 1u || c->req.cmd == 3u)
        file_size_forget_all();
}

static void file_size_reply(const O2nIpcCall *c, uint32_t kernel_rc,
                            const O2nIpcMsg *resp, bool have_resp, uint32_t result) {
    if (kernel_rc || c->local || !c->parsed || !c->req.domain ||
        sess_kind(c->handle) != SESS_FS)
        return;
    if (c->req.domain_cmd == 2u) {
        file_size_forget(c->handle, c->req.object_id);
        return;
    }
    if (!have_resp || result != 0u || !resp->cmif || resp->control || !resp->payload)
        return;
    if (resp->num_out_objects >= 1u && resp->payload_size >= 4u) {
        uint32_t id = o2n_rd32(resp->payload);
        file_size_forget(c->handle, id);
        uint32_t cmd = c->sent_as >= 0 ? (uint32_t)c->sent_as : c->req.cmd;
        if (o2n_iface_child(c->iface, cmd) == O2N_IF_NONE)
            obj_del(c->handle, id);
    } else if (c->fs_get_size && resp->payload_size >= 8u) {
        int64_t sz = (int64_t)o2n_rd64(resp->payload);
        if (sz >= 0) file_size_set(c->handle, c->req.object_id, (uint64_t)sz);
    }
}

bool o2n_ipc_trim_file_read(uint32_t handle, void *msg, size_t cap) {
    if (sess_kind(handle) != SESS_FS) return false;
    O2nIpcMsg m;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &m) != 0) return false;
    if (!m.cmif || m.control || !m.domain || m.domain_cmd != 1u || m.cmd != 0u ||
        m.num_recv != 1u || m.recv_size < FILE_TRIM_MIN || !m.payload ||
        m.payload_size < FILE_READ_ARGS)
        return false;
    if (obj_iface(handle, m.object_id) != O2N_IF_FS_FILE) return false;
    int64_t offset = (int64_t)o2n_rd64(m.payload + 8u);
    uint64_t size = o2n_rd64(m.payload + 16u);
    if (offset < 0 || size != m.recv_size) return false;
    uint64_t file = 0;
    if (!file_size_get(handle, m.object_id, &file)) return false;
    if ((uint64_t)offset >= file) return false;
    uint64_t cut = file - (uint64_t)offset;
    if (cut >= size) return false;

    o2n_ipc_set_recv_size(msg, &m, cut);
    uint8_t *p = (uint8_t *)msg + (m.payload - (const uint8_t *)msg);
    wr64_le(p + 16u, cut);
    uint32_t n = __atomic_fetch_add(&g_file_trims, 1u, __ATOMIC_RELAXED) + 1u;
    if (n <= 8u || (n & 255u) == 0u) {
        char name[O2N_IPC_NAME_MAX];
        o2n_ipc_handle_name(handle, name, sizeof(name));
        O2N_INFO("ipc %s.%u file read at 0x%lx: buffer of %lu KiB, the file holds %lu bytes from there; only those are mapped (%u reads so far)",
                 name, m.object_id, (unsigned long)offset,
                 (unsigned long)(size >> 10), (unsigned long)cut, n);
    }
    return true;
}

static void save_size_reply(const O2nIpcCall *c, const O2nIpcMsg *resp,
                            bool have_resp, uint32_t result) {
    if (c->local || c->iface != O2N_IF_AM_APP_FUNCS || !c->parsed || !c->req.cmif || c->req.control)
        return;
    if (c->req.cmd == 25u) {
        O2N_INFO("save data: the game asks to grow its save (ExtendSaveData): result 0x%x%s",
                 result, result ? " (refused)" : "");
        return;
    }
    if ((c->req.cmd == 26u || c->req.cmd == 28u) && result == 0u && have_resp &&
        resp->payload_size >= 16u) {
        int idx = (c->req.cmd == 28u) ? 1 : 0;
        uint64_t save = o2n_rd64(resp->payload);
        uint64_t journal = o2n_rd64(resp->payload + 8u);
        if (g_save_seen[idx][0] != save || g_save_seen[idx][1] != journal) {
            g_save_seen[idx][0] = save;
            g_save_seen[idx][1] = journal;
            O2N_INFO("save data: %s %lu KiB, journal %lu KiB (%s)",
                     idx ? "the save may grow to" : "the save is",
                     (unsigned long)(save >> 10), (unsigned long)(journal >> 10),
                     idx ? "GetSaveDataSizeMax" : "GetSaveDataSize");
        }
    }
}

void o2n_ipc_begin(O2nIpcCall *c, uint32_t handle, const void *msg, size_t cap) {
    o2n_memset(c, 0, sizeof(*c));
    c->handle = handle;
    c->sent_as = -1;
    o2n_ipc_handle_name(handle, c->name, sizeof(c->name));
    c->parsed = (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &c->req) == 0);
    if (c->parsed && o2n_strcmp(c->name, "sm:") == 0 && c->req.cmd == 1u &&
        (c->req.tipc || (c->req.cmif && !c->req.control)) && c->req.payload_size >= 8u) {
        c->sm_get = true;
        for (int i = 0; i < 8; i++) {
            uint8_t ch = c->req.payload[i];
            if (!ch) break;
            c->sm_name[i] = (ch >= 0x20u && ch <= 0x7Eu) ? (char)ch : '?';
        }
        c->sm_name[8] = '\0';
        O2N_INFO("ipc sm: asking for \"%s\"", c->sm_name);
    }
    if (c->parsed && c->req.domain && !c->req.control) {
        c->iface = obj_iface(handle, c->req.object_id);
        if (c->iface == O2N_IF_LDN_USER && c->req.cmif && ldn_dump_cmd(c->req.cmd))
            ldn_dump(c, c->req.cmd, msg, cap, false);
    }
    bsd_log_request(c, msg, cap);
    if (c->iface == O2N_IF_AM_PROXY && c->req.domain_cmd == 1u && c->req.cmd == 20u &&
        cap >= 64u && __atomic_exchange_n(&g_dumped, 1u, __ATOMIC_RELAXED) == 0u) {
        o2n_memcpy(g_dump_req, msg, 64u);
        c->dump = true;
    }
    if (c->parsed && c->req.domain && c->req.domain_cmd == 1u)
        applet_begin(c, msg, cap);
    file_size_request(c, msg);
    vib_gain(c, (void *)msg, cap);
    if (__atomic_load_n(&g_vib_trace, __ATOMIC_RELAXED))
        vib_log(c, msg, cap);
    c->req.payload = NULL;
}

static bool write_reply(void *msg, size_t cap, uint32_t result,
                        const uint8_t *data, uint32_t data_size,
                        const uint32_t *objs, uint32_t n_objs) {
    size_t used = 48u + data_size + 4u * n_objs;
    if (cap < used + 8u || (data_size & 3u) != 0u) return false;
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, used + 8u);
    o2n_wr32(b, 0u);
    o2n_wr32(b + 4u, (uint32_t)((used + 3u) / 4u));
    o2n_wr32(b + 16u, n_objs);
    o2n_wr32(b + 32u, MAGIC_SFCO);
    o2n_wr32(b + 40u, result);
    if (data && data_size) o2n_memcpy(b + 48u, data, data_size);
    for (uint32_t i = 0; i < n_objs; i++)
        o2n_wr32(b + 48u + data_size + 4u * i, objs[i]);
    return true;
}

static bool write_plain_reply_h(void *msg, size_t cap, uint32_t result,
                                const uint8_t *data, uint32_t data_size,
                                const uint32_t *handles, uint32_t n_copies, uint32_t n_moves) {
    uint32_t n = n_copies + n_moves;
    if ((data_size & 3u) != 0u || n_copies > 15u || n_moves > 15u) return false;
    size_t s = 8u + (n ? 4u + 4u * n : 0u);
    size_t a = O2N_ALIGN_UP(s, 16u);
    size_t used = a + 16u + data_size;
    if (cap < used) return false;
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, used);
    o2n_wr32(b, 0u);
    o2n_wr32(b + 4u, ((32u + data_size) / 4u) | (n ? 0x80000000u : 0u));
    if (n) {
        o2n_wr32(b + 8u, (n_copies << 1) | (n_moves << 5));
        for (uint32_t i = 0; i < n; i++) o2n_wr32(b + 12u + 4u * i, handles[i]);
    }
    o2n_wr32(b + a, MAGIC_SFCO);
    o2n_wr32(b + a + 8u, result);
    if (data && data_size) o2n_memcpy(b + a + 16u, data, data_size);
    return true;
}

static bool write_plain_reply(void *msg, size_t cap, uint32_t result,
                              const uint8_t *data, uint32_t data_size,
                              const uint32_t *moves, uint32_t n_moves) {
    return write_plain_reply_h(msg, cap, result, data, data_size, moves, 0u, n_moves);
}

static uint32_t sm_get(const O2nIpcCall *c, void *msg, size_t cap,
                       const char *name, uint32_t *out) {
    uint32_t sm = sm_handle();
    if (!sm || !c->send || cap < 16u) {
        O2N_ERR("ipc %s: cannot open %s: %s", c->name, name,
                !sm ? "no sm: session of the game is known" : "no send function (not on the gate)");
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    }
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, 16u);
    o2n_wr32(b, 16u + 1u);
    o2n_wr32(b + 4u, 2u);
    for (int i = 0; i < 8 && name[i]; i++) b[8 + i] = (uint8_t)name[i];
    uint32_t krc = c->send(c->send_ctx, sm, msg, cap);
    if (krc) return krc;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_RESPONSE_TIPC, &r) != 0)
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    if (r.result) return r.result;
    if (r.num_move < 1u || r.num_copy + r.num_move > O2N_IPC_MAX_HANDLES)
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    *out = r.handles[r.num_copy];
    return 0u;
}

static bool aud_command(O2nIpcCall *c, void *msg, size_t cap) {
    uint32_t cmd = c->req.cmd;
    const char *child = (cmd < 3u) ? k_aud_children[cmd] : NULL;
    uint32_t h = 0;
    uint32_t result = O2N_IPC_RC_UNKNOWN_COMMAND;
    if (child) {
        result = sm_get(c, msg, cap, child, &h);
        if (result == 0u && h) o2n_ipc_name_handle(h, child);
    }
    write_plain_reply(msg, cap, result, NULL, 0u, h ? &h : NULL, h ? 1u : 0u);
    uint32_t bit = 1u << (cmd < 31u ? cmd : 31u);
    bool first = !(__atomic_fetch_or(&g_aud_logged, bit, __ATOMIC_RELAXED) & bit);
    if (child) {
        if (result == 0u && first)
            O2N_INFO("ipc %s command %u: answered with a %s session (0x%x), the Switch 1 service whose root interface it returns",
                     c->name, cmd, child, h);
        else if (result != 0u)
            O2N_ERR("ipc %s command %u: opening %s for it failed: 0x%x",
                    c->name, cmd, child, result);
    } else if (first) {
        O2N_INFO("ipc %s command %u%s has no Switch 1 service; answered with 0x%x",
                 c->name, cmd, cmd == 3u ? " (spatial downmix)" : "", result);
    }
    c->local = true;
    return true;
}

static uint32_t pl_call(const O2nIpcCall *c, void *msg, size_t cap,
                        uint32_t cmd, bool has_arg, uint32_t arg,
                        uint32_t *out, uint32_t *h) {
    if (!c->send || cap < 0x40u) return O2N_IPC_RC_UNKNOWN_COMMAND;
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, 0x40u);
    o2n_wr32(b, 4u);
    o2n_wr32(b + 4u, has_arg ? 9u : 8u);
    o2n_wr32(b + 16u, MAGIC_SFCI);
    o2n_wr32(b + 24u, cmd);
    if (has_arg) o2n_wr32(b + 32u, arg);
    uint32_t krc = c->send(c->send_ctx, c->handle, msg, cap);
    if (krc) return krc;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_RESPONSE_CMIF, &r) != 0)
        return O2N_IPC_RC_UNKNOWN_COMMAND;
    if (r.result) return r.result;
    if (out && r.payload_size >= 4u) *out = o2n_rd32(r.payload);
    if (h && r.num_copy >= 1u) *h = r.handles[0];
    return 0u;
}

static bool ab_desc(const void *msg, size_t cap, unsigned kind, unsigned n,
                    uint64_t *addr, uint64_t *size) {
    if (cap < 8u) return false;
    const uint8_t *b = (const uint8_t *)msg;
    uint32_t h0 = o2n_rd32(b);
    uint32_t h1 = o2n_rd32(b + 4u);
    uint32_t n_x = (h0 >> 16) & 15u;
    uint32_t n_a = (h0 >> 20) & 15u;
    uint32_t n_b = (h0 >> 24) & 15u;
    if (kind == 0u ? n >= n_a : n >= n_b) return false;
    size_t off = 8u;
    if (h1 >> 31) {
        if (off + 4u > cap) return false;
        uint32_t sh = o2n_rd32(b + off);
        off += 4u + ((sh & 1u) ? 8u : 0u) + 4u * (((sh >> 1) & 15u) + ((sh >> 5) & 15u));
    }
    off += (size_t)n_x * 8u + (size_t)((kind ? n_a : 0u) + n) * 12u;
    if (off + 12u > cap) return false;
    a_desc_read(b + off, addr, size);
    return true;
}

static uint32_t pl_font(const O2nIpcCall *c, void *msg, size_t cap,
                        uint32_t type, uint32_t *state, uint32_t *offset, uint32_t *size) {
    *state = 0; *offset = 0; *size = 0;
    uint32_t rc = pl_call(c, msg, cap, 1u, true, type, state, NULL);
    if (rc || *state != 1u) return rc;
    rc = pl_call(c, msg, cap, 3u, true, type, offset, NULL);
    if (rc) return rc;
    return pl_call(c, msg, cap, 2u, true, type, size, NULL);
}

static void pl_entry(uint8_t *e, uint32_t type, uint32_t offset, uint32_t size) {
    o2n_memset(e, 0, PL_ENTRY);
    e[0] = (uint8_t)type;
    o2n_wr32(e + 4u, offset);
    o2n_wr32(e + 8u, size);
}

static bool pl_command(O2nIpcCall *c, void *msg, size_t cap) {
    uint32_t cmd = c->req.cmd;
    if (cmd == 2000u) {
        uint32_t h = 0;
        uint32_t rc = pl_call(c, msg, cap, 4u, false, 0u, NULL, &h);
        uint8_t out[4];
        o2n_wr32(out, PL_SHMEM_SIZE);
        write_plain_reply_h(msg, cap, rc, rc == 0u ? out : NULL, rc == 0u ? 4u : 0u,
                            (rc == 0u && h) ? &h : NULL, (rc == 0u && h) ? 1u : 0u, 0u);
        if (rc != 0u) O2N_ERR("ipc %s cmd 2000: Switch 1 cmd 4 failed: 0x%x", c->name, rc);
        else if (!(__atomic_fetch_or(&g_pl_logged, 1u, __ATOMIC_RELAXED) & 1u))
            O2N_INFO("ipc %s cmd 2000: returned shared font memory (0x%x bytes)", c->name, PL_SHMEM_SIZE);
    } else if (cmd == 2010u) {
        O2nIpcMsg r;
        if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || r.payload_size < 2u) {
            write_plain_reply(msg, cap, O2N_IPC_RC_UNKNOWN_COMMAND, NULL, 0u, NULL, 0u);
        } else {
            uint32_t type = r.payload[0];
            uint32_t st = 0, off = 0, sz = 0;
            uint32_t rc = pl_font(c, msg, cap, type, &st, &off, &sz);
            uint8_t out[16];
            o2n_memset(out, 0, sizeof(out));
            out[0] = (st == 1u) ? 1u : 0u;
            pl_entry(out + 4u, type, off, sz);
            write_plain_reply(msg, cap, rc, out, sizeof(out), NULL, 0u);
            uint32_t bit = 1u << (type < 31u ? type : 31u);
            if (rc != 0u) O2N_ERR("ipc %s cmd 2010 type %u failed: 0x%x", c->name, type, rc);
            else if (!(__atomic_fetch_or(&g_pl_types_logged, bit, __ATOMIC_RELAXED) & bit))
                O2N_INFO("ipc %s cmd 2010: font type %u state=%u off=0x%x size=0x%x",
                         c->name, type, st, off, sz);
        }
    } else if (cmd == 2020u) {
        uint64_t ta = 0, ts = 0, ea = 0, es = 0;
        if (!ab_desc(msg, cap, 0u, 0u, &ta, &ts) || !ab_desc(msg, cap, 1u, 0u, &ea, &es) ||
            !g_readable || !g_writable || !g_readable(ta, ts) || !g_writable(ea, es)) {
            if (first_seen(O2N_IF_NONE, cmd, 8u))
                O2N_ERR("ipc %s cmd 2020: invalid font request buffers", c->name);
            write_plain_reply(msg, cap, O2N_IPC_RC_UNKNOWN_COMMAND, NULL, 0u, NULL, 0u);
        } else {
            uint32_t nt = (uint32_t)ts;
            if (nt > PL_SET_MAX) nt = PL_SET_MAX;
            uint32_t cap_e = (uint32_t)(es / PL_ENTRY);
            if (cap_e > PL_SET_MAX) cap_e = PL_SET_MAX;
            uint8_t types[PL_SET_MAX];
            o2n_memcpy(types, (const uint8_t *)(uintptr_t)ta, nt);
            uint8_t *eb = (uint8_t *)(uintptr_t)ea;
            uint32_t k = 0, skipped = 0;
            for (uint32_t i = 0; i < nt && k < cap_e; i++) {
                uint32_t st = 0, off = 0, sz = 0;
                if (pl_font(c, msg, cap, types[i], &st, &off, &sz) == 0u && st == 1u) {
                    pl_entry(eb + k * PL_ENTRY, types[i], off, sz);
                    k++;
                } else {
                    skipped++;
                }
            }
            if (first_seen(O2N_IF_NONE, cmd, skipped ? 10u : 9u))
                O2N_INFO("ipc %s cmd 2020: packed %u font(s), skipped %u", c->name, k, skipped);
            uint8_t out[8];
            o2n_memset(out, 0, sizeof(out));
            out[0] = k > 0u ? 1u : 0u;
            o2n_wr32(out + 4u, k);
            write_plain_reply(msg, cap, 0u, out, sizeof(out), NULL, 0u);
        }
    } else {
        if (first_seen(O2N_IF_NONE, cmd, 7u))
            O2N_ERR("ipc %s cmd %u%s is not implemented",
                    c->name, cmd, cmd == 2100u ? " (RequestLoadNxFont)" : "");
        write_plain_reply(msg, cap, O2N_IPC_RC_UNKNOWN_COMMAND, NULL, 0u, NULL, 0u);
    }
    c->local = true;
    return true;
}

static void ro_round_trip(O2nIpcCall *c, void *msg, size_t cap) {
    if (!c->send || cap < 0x40u) return;
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, 0x40u);
    o2n_wr32(b, 5u);
    o2n_wr32(b + 4u, 8u);
    o2n_wr32(b + 16u, MAGIC_SFCI);
    o2n_wr32(b + 24u, 3u);
    (void)c->send(c->send_ctx, c->handle, msg, cap);
}

static bool ro_command(O2nIpcCall *c, void *msg, size_t cap) {
    static const uint8_t k_args[11] = { 4, 1, 2, 1, 0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 2 };
    uint32_t cmd = c->req.cmd;
    O2nIpcMsg r;
    const char *why = NULL;
    uint32_t result = O2N_IPC_RC_UNKNOWN_COMMAND;
    O2nIpcRoReq q;
    o2n_memset(&q, 0, sizeof(q));
    q.cmd = cmd;

    if (cmd >= 11u || k_args[cmd] == 0xFFu) {
        why = "unknown command";
    } else if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.send_pid ||
               r.payload_size < 8u + 8u * k_args[cmd]) {
        why = "bad request layout";
    } else {
        for (uint32_t i = 0; i < k_args[cmd]; i++)
            q.arg[i] = o2n_rd64(r.payload + 8u + 8u * i);
        if (cmd == 4u) {
            ro_round_trip(c, msg, cap);
            result = 0u;
        } else {
            O2nIpcFn serve = __atomic_load_n(&g_ro_serve, __ATOMIC_ACQUIRE);
            if (!serve || !g_ro_run) {
                why = "no ro handler installed";
            } else {
                result = g_ro_run(serve, &q, g_ro_timeout_ms);
            }
        }
    }

    uint8_t out[8];
    wr64_le(out, q.out);
    write_plain_reply(msg, cap, result,
                      (cmd == 0u && result == 0u) ? out : NULL,
                      (cmd == 0u && result == 0u) ? 8u : 0u,
                      NULL, 0u);
    uint32_t bit = 1u << (cmd < 31u ? cmd : 31u);
    if (why) O2N_ERR("ipc %s cmd %u: %s (0x%x)", c->name, cmd, why, result);
    else if (!(__atomic_fetch_or(&g_ro_logged, bit, __ATOMIC_RELAXED) & bit))
        O2N_INFO("ipc %s cmd %u answered locally: 0x%x", c->name, cmd, result);
    c->local = true;
    return true;
}

static void aoc_list_write(const O2nIpcMsg *m, bool ours, uint32_t offset, uint32_t count,
                           uint8_t *out, uint32_t *out_size) {
    uint32_t n = 0;
    if (m->num_recv && m->recv_addr && m->recv_size >= 4u) {
        o2n_memset((void *)(uintptr_t)m->recv_addr, 0, (size_t)m->recv_size);
        if (ours && offset < g_aoc_count) {
            uint32_t max = (uint32_t)(m->recv_size / 4u);
            if (max > count) max = count;
            if (max > g_aoc_count - offset) max = g_aoc_count - offset;
            uint32_t *dst = (uint32_t *)(uintptr_t)m->recv_addr;
            for (uint32_t i = 0; i < max; i++)
                dst[i] = (uint32_t)(g_aoc_ids[offset + i] - g_aoc_base_id);
            n = max;
        }
    }
    o2n_wr32(out, n);
    *out_size = 4u;
}

static bool aoc_command(O2nIpcCall *c, void *msg, size_t cap) {
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif || !r.payload)
        return false;
    uint8_t out[8];
    o2n_memset(out, 0, sizeof(out));
    uint32_t out_size = 0, copy_h = 0, result = 0;
    switch (r.cmd) {
    case 0u:
        if (r.payload_size < 8u) return false;
        o2n_wr32(out, o2n_rd64(r.payload) == g_aoc_app_id ? g_aoc_count : 0u);
        out_size = 4u;
        break;
    case 1u:
        if (r.payload_size < 16u) return false;
        aoc_list_write(&r, o2n_rd64(r.payload) == g_aoc_app_id,
                       o2n_rd32(r.payload + 8u), o2n_rd32(r.payload + 12u), out, &out_size);
        break;
    case 2u:
        o2n_wr32(out, g_aoc_count);
        out_size = 4u;
        break;
    case 3u:
        if (r.payload_size < 8u) return false;
        aoc_list_write(&r, true, o2n_rd32(r.payload), o2n_rd32(r.payload + 4u), out, &out_size);
        break;
    case 4u:
        if (r.payload_size < 8u) return false;
        wr64_le(out, o2n_rd64(r.payload) + 0x1000ull);
        out_size = 8u;
        break;
    case 5u:
        wr64_le(out, g_aoc_base_id);
        out_size = 8u;
        break;
    case 6u: case 7u: case 11u: case 12u: case 50u: case 200u:
        break;
    case 8u: case 10u:
        copy_h = local_event(false);
        if (!copy_h) return false;
        break;
    case 9u:
        wr64_le(out, 0ull);
        out_size = 8u;
        break;
    case 13u:
        o2n_wr32(out, 0u);
        out_size = 4u;
        break;
    default:
        if (first_seen(O2N_IF_NONE, r.cmd, 8u))
            O2N_INFO("ipc %s: aoc:u command %u goes to the console's service", c->name, r.cmd);
        return false;
    }
    if (first_seen(O2N_IF_NONE, r.cmd, 9u))
        O2N_INFO("ipc %s: aoc:u command %u answered here (%u add-on(s)): 0x%x",
                 c->name, r.cmd, g_aoc_count, result);
    write_plain_reply_h(msg, cap, result, out_size ? out : NULL, out_size,
                        copy_h ? &copy_h : NULL, copy_h ? 1u : 0u, 0u);
    c->local = true;
    return true;
}

void o2n_ipc_set_local_comm_id(uint64_t id) {
    g_ldn_id = id;
    if (id)
        O2N_INFO("local wireless: LocalCommunicationId 0x%016lx in place of the default",
                 (unsigned long)id);
}

static void ldn_fix_id(O2nIpcCall *c, void *msg, size_t cap) {
    if (!g_ldn_id) return;
    size_t at = (c->req.cmd == 102u || c->req.cmd == 103u) ? 0x08u :
                (c->req.cmd == 202u ? 0x78u : 0u);
    if (!at) return;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif ||
        r.payload_size < at + 8u)
        return;
    uint8_t *p = (uint8_t *)msg + (r.payload - (const uint8_t *)msg) + at;
    if (o2n_rd64(p) == ~0ull) {
        wr64_le(p, g_ldn_id);
        static uint32_t s_ldn_log;
        if (__atomic_fetch_add(&s_ldn_log, 1u, __ATOMIC_RELAXED) < 20u)
            O2N_INFO("ipc %s: local wireless cmd %u LocalCommunicationId set to 0x%016lx",
                     c->name, c->req.cmd, (unsigned long)g_ldn_id);
    }
}

static int ldn_retarget(uint8_t *b, size_t cap) {
    if (cap < 8u) return -1;
    uint32_t h0 = o2n_rd32(b);
    uint32_t h1 = o2n_rd32(b + 4u);
    uint32_t n_x = (h0 >> 16) & 15u;
    uint32_t n_a = (h0 >> 20) & 15u;
    uint32_t n_b = (h0 >> 24) & 15u;
    uint32_t n_w = (h0 >> 28) & 15u;
    uint32_t n_data = h1 & 0x3FFu;
    uint32_t c_mode = (h1 >> 10) & 15u;
    uint32_t n_c = (c_mode < 2u) ? 0u : (c_mode == 2u ? 1u : (c_mode - 2u));

    size_t off = 8u;
    if (h1 >> 31) {
        if (off + 4u > cap) return -1;
        uint32_t sh = o2n_rd32(b + off);
        off += 4u + ((sh & 1u) ? 8u : 0u) + 4u * (((sh >> 1) & 15u) + ((sh >> 5) & 15u));
        if (off > cap) return -1;
    }
    off += (size_t)n_x * 8u + (size_t)n_a * 12u;
    int moved = 0;
    uint64_t dst = (uint64_t)(uintptr_t)g_ldn_scan_buf;
    for (uint32_t i = 0; i < n_b; i++) {
        if (off + 12u > cap) return -1;
        uint64_t a = 0, sz = 0;
        a_desc_read(b + off, &a, &sz);
        if (sz != 0u) {
            if (sz > sizeof(g_ldn_scan_buf)) sz = sizeof(g_ldn_scan_buf);
            a_desc_write(b + off, dst, sz);
            moved++;
        }
        off += 12u;
    }
    off += (size_t)n_w * 12u + (size_t)n_data * 4u;
    for (uint32_t i = 0; i < n_c; i++) {
        if (off + 8u > cap) return -1;
        uint32_t w1 = o2n_rd32(b + off + 4u);
        uint32_t sz = w1 >> 16;
        if (sz != 0u) {
            if (sz > sizeof(g_ldn_scan_buf)) sz = sizeof(g_ldn_scan_buf);
            o2n_wr32(b + off, (uint32_t)(dst & 0xFFFFFFFFull));
            o2n_wr32(b + off + 4u, (uint32_t)((dst >> 32) & 0xFFFFu) | (sz << 16));
            moved++;
        }
        off += 8u;
    }
    return moved;
}

static void ldn_rescan(O2nIpcCall *c, void *msg, size_t cap) {
    if (c->req.cmd == 300u) {
        g_ldn_need_scan = true;
        return;
    }
    if (c->req.cmd == 102u) {
        size_t n = cap < LDN_MSG_MAX ? cap : LDN_MSG_MAX;
        o2n_memcpy(g_ldn_scan_req, msg, n);
        g_ldn_scan_len = n;
        g_ldn_need_scan = false;
        return;
    }
    if (c->req.cmd == 302u && g_ldn_need_scan && g_ldn_scan_len && c->send && cap >= g_ldn_scan_len) {
        g_ldn_need_scan = false;
        uint8_t saved[LDN_MSG_MAX];
        size_t n = g_ldn_scan_len;
        o2n_memcpy(saved, msg, n);
        o2n_memcpy(msg, g_ldn_scan_req, n);
        int moved = ldn_retarget((uint8_t *)msg, cap);
        uint32_t krc = c->send(c->send_ctx, c->handle, msg, cap);
        uint32_t rrc = 0, nets = 0;
        if (!krc) {
            O2nIpcMsg r;
            if (o2n_ipc_parse(msg, cap, O2N_IPC_RESPONSE_CMIF, &r) == 0) {
                rrc = r.result;
                if (!rrc && r.payload_size >= 2u) nets = rd16_le(r.payload);
            }
        }
        o2n_memcpy(msg, saved, n);
        O2N_INFO("ipc %s: local wireless Connect after OpenStation with no Scan since: scanned again first (%d buffer(s) moved, kernel 0x%x, result 0x%x, %u network(s))",
                 c->name, moved, krc, rrc, nets);
    }
}

static bool bsd_cmd(const O2nIpcCall *c) {
    if (!c->parsed || !c->req.cmif || c->req.control) return false;
    if (o2n_strncmp(c->name, "bsd:", 4u) != 0) return false;
    uint32_t cmd = c->req.cmd;
    return cmd == 2u || cmd == 9u || cmd == 10u || cmd == 11u ||
           cmd == 13u || cmd == 14u || cmd == 21u;
}

static void bsd_buf_cb(void *ctx, uint64_t addr, uint64_t size) {
    const O2nIpcCall *c = (const O2nIpcCall *)ctx;
    char hex[64];
    hex[0] = '\0';
    if (g_readable && size) {
        size_t n = size < 16u ? (size_t)size : 16u;
        if (g_readable(addr, n)) {
            const uint8_t *p = (const uint8_t *)(uintptr_t)addr;
            size_t pos = 0;
            for (size_t i = 0; i < n; i++)
                pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos, "%02x", p[i]);
        }
    }
    O2N_INFO("ipc %s socket %u buffer 0x%lx bytes: %s",
             c->name, c->req.cmd, (unsigned long)size, hex);
}

static void bsd_log_request(O2nIpcCall *c, const void *msg, size_t cap) {
    if (!bsd_cmd(c) || c->req.cmd == 9u) return;
    if (__atomic_fetch_add(&g_bsd_logged[c->req.cmd], 1u, __ATOMIC_RELAXED) >= 24u) return;
    char hex[64];
    hex[0] = '\0';
    size_t n = c->req.payload_size < 16u ? c->req.payload_size : 16u;
    if (c->req.payload && n) {
        size_t pos = 0;
        for (size_t i = 0; i < n; i++)
            pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos, "%02x", c->req.payload[i]);
    }
    O2N_INFO("ipc %s socket command %u req %s", c->name, c->req.cmd, hex);
    o2n_ipc_buffers(msg, cap, bsd_buf_cb, c);
}

static void bsd_log_reply(const O2nIpcCall *c, const O2nIpcMsg *resp, uint32_t result) {
    if (!bsd_cmd(c) || !resp || resp->payload_size < 8u) return;
    int32_t ret = (int32_t)o2n_rd32(resp->payload);
    int32_t err = (int32_t)o2n_rd32(resp->payload + 4u);
    if (c->req.cmd == 9u) {
        if (ret <= 0 || __atomic_fetch_add(&g_bsd_logged[9], 1u, __ATOMIC_RELAXED) >= 24u)
            return;
    } else if (g_bsd_logged[c->req.cmd] > 24u) {
        return;
    }
    O2N_INFO("ipc %s socket command %u reply: result 0x%x, ret %d, errno %d",
             c->name, c->req.cmd, result, ret, err);
}

static void bsd_register(O2nIpcCall *c, void *msg, size_t cap) {
    if (o2n_strncmp(c->name, "bsd:", 4u) != 0) return;
    if (!c->parsed || !c->req.domain || c->req.domain_cmd != 1u || c->req.cmd != 36u) return;
    if (!c->req.send_pid || !c->send) return;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif) return;
    size_t p = (size_t)(r.payload - (const uint8_t *)msg);
    if (p < 32u || p + 0x40u > cap || r.num_in_objects != 0u) return;
    if (o2n_rd32((const uint8_t *)msg + p - 16u) != MAGIC_SFCI) return;
    if (__atomic_exchange_n(&g_bsd_registered, 1u, __ATOMIC_RELAXED) != 0u) return;

    uint32_t game_ver = o2n_rd32(r.payload);
    uint8_t saved[LDN_MSG_MAX];
    size_t n = cap < LDN_MSG_MAX ? cap : LDN_MSG_MAX;
    o2n_memcpy(saved, msg, n);
    if (g_bsd_tmem && game_ver && cap >= 0x80u) {
        uint8_t *b = (uint8_t *)msg;
        o2n_memset(b, 0, 0x80u);
        o2n_wr32(b, 4u);
        o2n_wr32(b + 4u, 0x80000000u | 20u);
        o2n_wr32(b + 8u, 1u | (1u << 1));
        o2n_wr32(b + 20u, g_bsd_tmem);
        b[32] = 1u;
        o2n_wr32(b + 36u, r.object_id);
        o2n_wr32(b + 48u, MAGIC_SFCI);
        o2n_wr32(b + 56u, 0u);
        o2n_wr32(b + 64u, game_ver);
        o2n_wr32(b + 68u, 0x8000u);
        o2n_wr32(b + 72u, 0x10000u);
        o2n_wr32(b + 84u, 0x2400u);
        o2n_wr32(b + 88u, 0xA500u);
        o2n_wr32(b + 92u, 2u);
        wr64_le(b + 104u, g_bsd_tmem_size);
        uint32_t krc = c->send(c->send_ctx, c->handle, msg, cap);
        O2nIpcMsg rr;
        uint32_t rc = 0xFFFFFFFFu, out = 0xFFFFFFFFu;
        if (!krc && o2n_ipc_parse(msg, cap, O2N_IPC_RESPONSE_CMIF, &rr) == 0) {
            rc = rr.result;
            if (rr.payload_size >= 4u) out = o2n_rd32(rr.payload);
        }
        o2n_memcpy(msg, saved, n);
        if (krc == 0u && rc == 0u && out == 0u)
            O2N_INFO("ipc %s: Switch 2 bsd RegisterClient (36) replaced with Switch 1 RegisterClient (0)", c->name);
        else
            O2N_ERR("ipc %s: Switch 1 bsd RegisterClient refused (kernel 0x%x, result 0x%x, out 0x%x)",
                    c->name, krc, rc, out);
    } else {
        O2N_ERR("ipc %s: Switch 2 bsd RegisterClient (36) missing transfer memory or version", c->name);
    }
}

static void ldn_buf_cb(void *ctx, uint64_t addr, uint64_t size) {
    O2nIpcCall *c = (O2nIpcCall *)ctx;
    O2N_INFO("ipc %s: ldn buffer addr 0x%lx size 0x%lx",
             c->name, (unsigned long)addr, (unsigned long)size);
    if (size > c->ldn_out_size) {
        c->ldn_out = addr;
        c->ldn_out_size = size;
    }
}

static void ldn_dump_out(const O2nIpcCall *c) {
    if (c->ldn_out_size < 0x60u || !g_readable || !g_readable(c->ldn_out, 0x60u)) return;
    const uint8_t *p = (const uint8_t *)(uintptr_t)c->ldn_out;
    for (size_t off = 0; off < 0x60u; off += 0x20u) {
        char hex[96];
        size_t pos = 0;
        for (size_t i = 0; i < 0x20u; i++)
            pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos, "%02x", p[off + i]);
        O2N_INFO("ipc   network info +0x%02lx: %s", (unsigned long)off, hex);
    }
}

static void ldn_dump(O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap, bool reply) {
    if (cmd >= 512u || __atomic_fetch_add(&g_ldn_dumps[cmd], 1u, __ATOMIC_RELAXED) >= 12u) return;
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, reply ? O2N_IPC_RESPONSE_CMIF : O2N_IPC_REQUEST, &r) != 0) return;
    size_t n = r.payload_size < 0xC0u ? r.payload_size : 0xC0u;
    char hex[0xC0u * 2u + 8u];
    hex[0] = '\0';
    size_t pos = 0;
    for (size_t i = 0; i < n; i++)
        pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos, "%02x", r.payload[i]);
    O2N_INFO("ipc %s: ldn cmd %u %s (%lu B): %s",
             c->name, cmd, reply ? "reply" : "req", (unsigned long)r.payload_size, hex);
    if (!reply) {
        o2n_ipc_buffers(msg, cap, ldn_buf_cb, c);
        if (cmd == 302u) ldn_dump_out(c);
    } else if (cmd == 1u || cmd == 102u) {
        ldn_dump_out(c);
    }
}

static bool ldn_dump_cmd(uint32_t cmd) {
    return cmd == 1u || cmd == 102u || cmd == 103u || cmd == 202u ||
           cmd == 203u || cmd == 206u || cmd == 302u || cmd == 303u;
}

static bool ldn_command(O2nIpcCall *c, void *msg, size_t cap) {
    O2nIpcMsg r;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &r) != 0 || !r.cmif) return false;
    if (first_seen(O2N_IF_NONE, r.cmd, 13u))
        O2N_INFO("ipc %s: ldn:u command %u", c->name, r.cmd);
    if (r.cmd != 106u) return false;
    write_plain_reply(msg, cap, 0u, NULL, 0u, NULL, 0u);
    c->local = true;
    return true;
}

static bool rom_storage_command(const O2nIpcCall *c, uint32_t cmd, const O2nIpcMsg *m,
                                uint8_t *out, uint32_t *out_size, uint32_t *result) {
    uint8_t tag = obj_tag(c->handle, c->req.object_id);
    const O2nIpcRomStorage *rs = NULL;
    if (tag == 0u) rs = __atomic_load_n(&g_rom, __ATOMIC_ACQUIRE);
    else if (tag <= g_aoc_count) rs = __atomic_load_n(&g_aoc_stores[tag - 1u], __ATOMIC_ACQUIRE);
    if (!rs) return false;
    if (cmd == 4u) {
        wr64_le(out, rs->size);
        *out_size = 8u;
        *result = 0u;
        return true;
    }
    if (cmd == 2u) {
        *result = 0u;
        return true;
    }
    if (cmd == 0u && m->payload_size >= 16u) {
        uint64_t off = o2n_rd64(m->payload);
        uint64_t size = o2n_rd64(m->payload + 8u);
        if (size > m->recv_size) size = m->recv_size;
        uint32_t rc = 0u;
        if (!m->num_recv || !m->recv_addr) rc = O2N_FS_RC_NULLPTR_ARGUMENT;
        else if ((int64_t)off < 0) rc = O2N_FS_RC_INVALID_OFFSET;
        else if (off > rs->size || size > rs->size - off) rc = O2N_FS_RC_OUT_OF_RANGE;
        else if (size != 0u) rc = rs->read(rs->slot, off, m->recv_addr, size);
        if (rc != 0u || __atomic_fetch_add(&g_rom_reads_logged, 1u, __ATOMIC_RELAXED) < 16u)
            O2N_INFO("ipc %s: rom storage read off=0x%llx size=0x%llx -> 0x%x",
                     c->name, (unsigned long long)off, (unsigned long long)size, rc);
        *result = rc;
        return true;
    }
    return false;
}

static bool local_command(const O2nIpcCall *c, uint32_t cmd, const void *msg, size_t cap,
                          uint8_t *out, uint32_t *out_size, uint32_t *result) {
    O2nIpcMsg m;
    if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &m) != 0 || !m.cmif || !m.payload) return false;
    if (c->iface == O2N_IF_FS_ROM_STORAGE)
        return rom_storage_command(c, cmd, &m, out, out_size, result);
    if (c->iface == O2N_IF_AM_GFX_SCALING) {
        if (cmd == 1050u && m.payload_size >= 1u) {
            __atomic_store_n(&g_gfx_notify, m.payload[0] & 1u, __ATOMIC_RELAXED);
            if (first_seen(c->iface, cmd, 11u))
                O2N_INFO("ipc %s: gfx scaling notify=%u", c->name, m.payload[0] & 1u);
            *result = 0u;
            return true;
        }
        if (cmd == 10u) {
            o2n_wr32(out, 10u);
            o2n_wr32(out + 4u, 0u);
            o2n_wr32(out + 8u, 0u);
            *out_size = 12u;
            *result = 0u;
            if (first_seen(c->iface, cmd, 11u))
                O2N_INFO("ipc %s: gfx scaling cmd 10 answered locally", c->name);
            return true;
        }
    }
    return false;
}

static bool fs_clone(O2nIpcCall *c, void *msg, size_t cap) {
    uint32_t refs = 0;
    if (cap < 64u || !sess_alias_add(c->handle, &refs)) return false;
    if (!write_plain_reply(msg, cap, 0u, NULL, 0u, &c->handle, 1u)) {
        o2n_ipc_release_alias(c->handle);
        return false;
    }
    c->local = true;
    if (first_seen(O2N_IF_NONE, c->req.cmd, 8u))
        O2N_INFO("ipc %s: cloned session locally (refs=%u)", c->name, refs);
    return true;
}

static size_t service_len(const char *name) {
    size_t len = 0;
    while (name[len]) len++;
    while (len > 2u) {
        size_t i = len;
        while (i > 0u && name[i - 1u] >= '0' && name[i - 1u] <= '9') i--;
        if (i < len && i >= 3u && name[i - 1u] == ':') len = i - 1u;
        else break;
    }
    return len;
}

void o2n_ipc_session_census(char *out, size_t outsz, uint32_t *total) {
    char names[CENSUS_MAX][O2N_IPC_NAME_MAX];
    uint32_t counts[CENSUS_MAX];
    uint32_t ng = 0, other = 0, tot = 0;
    o2n_spin_lock(&g_lock);
    for (uint32_t i = 0; i < SESS_MAX; i++) {
        if (!g_sess[i].handle) continue;
        tot++;
        size_t sl = service_len(g_sess[i].name);
        if (sl >= O2N_IPC_NAME_MAX) sl = O2N_IPC_NAME_MAX - 1u;
        char tmp[O2N_IPC_NAME_MAX];
        o2n_memcpy(tmp, g_sess[i].name, sl);
        tmp[sl] = '\0';
        uint32_t k = 0;
        for (; k < ng; k++) {
            if (o2n_strcmp(names[k], tmp) == 0) { counts[k]++; break; }
        }
        if (k == ng) {
            if (ng < CENSUS_MAX) {
                o2n_strlcpy(names[ng], tmp, sizeof(names[ng]));
                counts[ng++] = 1u;
            } else {
                other++;
            }
        }
    }
    o2n_spin_unlock(&g_lock);
    if (total) *total = tot;
    if (!out || !outsz) return;
    out[0] = '\0';
    size_t pos = 0;
    for (uint32_t k = 0; k < ng; k++) {
        int w = o2n_snprintf(out + pos, outsz - pos, pos ? ", %s %u" : "%s %u",
                             names[k], counts[k]);
        if (w <= 0 || pos + (size_t)w >= outsz) break;
        pos += (size_t)w;
    }
    if (other && pos < outsz)
        o2n_snprintf(out + pos, outsz - pos, ", %u more", other);
}

bool o2n_ipc_fs_enter(void) {
    __atomic_fetch_add(&g_fs_sent, 1ull, __ATOMIC_RELAXED);
    uint32_t prev = __atomic_fetch_add(&g_fs_inflight, 1u, __ATOMIC_ACQUIRE);
    if (prev != 0u) {
        __atomic_fetch_add(&g_fs_waited, 1ull, __ATOMIC_RELAXED);
        return true;
    }
    return false;
}

void o2n_ipc_fs_leave(uint32_t waited_us) {
    __atomic_fetch_sub(&g_fs_inflight, 1u, __ATOMIC_RELEASE);
    uint32_t cur = __atomic_load_n(&g_fs_wait_max_us, __ATOMIC_RELAXED);
    while (waited_us > cur) {
        if (__atomic_compare_exchange_n(&g_fs_wait_max_us, &cur, waited_us,
                                        true, __ATOMIC_RELAXED, __ATOMIC_RELAXED))
            break;
    }
}

void o2n_ipc_fs_stats(uint64_t *sent, uint64_t *waited, uint32_t *longest_us) {
    if (sent) *sent = __atomic_load_n(&g_fs_sent, __ATOMIC_RELAXED);
    if (waited) *waited = __atomic_load_n(&g_fs_waited, __ATOMIC_RELAXED);
    if (longest_us) *longest_us = __atomic_exchange_n(&g_fs_wait_max_us, 0u, __ATOMIC_RELAXED);
}

bool o2n_ipc_local(O2nIpcCall *c, void *msg, size_t cap,
                   uint32_t *close_out, uint32_t *n_close) {
    if (n_close) *n_close = 0u;
    if (c->parsed && c->req.type == 2u && sess_aliases(c->handle) > 0u) {
        c->local = true;
        c->local_kernel_rc = O2N_IPC_KERNEL_SESSION_CLOSED;
        return true;
    }
    uint8_t kind = (c->parsed && c->req.cmif && !c->req.tipc) ? sess_kind(c->handle) : SESS_PLAIN;
    c->fs = (kind == SESS_FS);

    if (kind == SESS_FS && c->req.control && (c->req.cmd == 2u || c->req.cmd == 4u))
        return fs_clone(c, msg, cap);
    if (kind == SESS_RO && !c->req.control && !c->req.domain)
        return ro_command(c, msg, cap);
    if (kind == SESS_PL && !c->req.control && !c->req.domain && c->req.cmd >= 2000u)
        return pl_command(c, msg, cap);
    if (kind == SESS_AOC && !c->req.control && !c->req.domain)
        return aoc_command(c, msg, cap);
    if (kind == SESS_LDN && !c->req.control) {
        if (c->req.domain) {
            if (first_seen(O2N_IF_NONE, c->req.cmd, 12u))
                O2N_ERR("ipc %s: ldn:u domain cmd %u forwarded", c->name, c->req.cmd);
            return false;
        }
        return ldn_command(c, msg, cap);
    }
    if (kind == SESS_AUD) {
        if (c->req.control && c->req.cmd == 0u) {
            if (first_seen(O2N_IF_NONE, c->req.cmd, 12u))
                O2N_ERR("ipc %s: aud:u ConvertCurrentObjectToDomain forwarded", c->name);
            return false;
        }
        if (!c->req.control && !c->req.domain)
            return aud_command(c, msg, cap);
    }

    if (!c->parsed || c->req.control || c->req.tipc || !c->req.domain) return false;
    if (c->req.domain_cmd == 2u) {
        if (!is_local_id(c->req.object_id)) return false;
        obj_del(c->handle, c->req.object_id);
        write_reply(msg, cap, 0u, NULL, 0u, NULL, 0u);
        c->local = true;
        return true;
    }
    if (c->req.domain_cmd != 1u || !c->req.cmif) return false;

    bool passes_local = false;
    for (uint32_t i = 0; i < c->req.num_in_objects && i < 4u; i++) {
        if (is_local_id(c->req.in_objects[i])) { passes_local = true; break; }
    }
    bool local_target = is_local_id(c->req.object_id);
    if (c->iface == O2N_IF_FS_PROXY && c->req.cmd >= 200u && c->req.cmd < 300u &&
        first_seen(c->iface, c->req.cmd, 14u)) {
        O2N_INFO("ipc %s: fsp-srv cmd %u", c->name, c->req.cmd);
    }

    uint8_t out[16];
    o2n_memset(out, 0, sizeof(out));
    uint32_t out_size = 0, out_obj = 0, result = 0;
    O2nIface child = O2N_IF_NONE;
    uint8_t out_tag = 0;

    if (passes_local && !local_target) {
        if (first_seen(c->iface, c->req.cmd, 3u))
            O2N_ERR("ipc %s %s %u: local object passed to console service",
                    c->name, o2n_iface_name(c->iface), c->req.cmd);
        result = O2N_IPC_RC_UNKNOWN_COMMAND;
    } else if (local_target || o2n_iface_local(c->iface)) {
        if (!local_command(c, c->req.cmd, msg, cap, out, &out_size, &result)) {
            if (first_seen(c->iface, c->req.cmd, 1u))
                O2N_INFO("ipc %s %s %u: unhandled local command",
                         c->name, o2n_iface_name(c->iface), c->req.cmd);
            result = O2N_IPC_RC_UNKNOWN_COMMAND;
        }
    } else {
        int cls = o2n_iface_classify(c->iface, c->req.cmd);
        if (c->iface == O2N_IF_NONE || cls == O2N_CMD_SWITCH1) return false;
        if (cls == O2N_CMD_RUNTIME) {
            child = o2n_iface_child(c->iface, c->req.cmd);
            bool ready = false;
            if (child == O2N_IF_FS_ROM_STORAGE && c->req.cmd == 200u) {
                ready = (__atomic_load_n(&g_rom, __ATOMIC_ACQUIRE) != NULL);
            } else if (child == O2N_IF_FS_ROM_STORAGE && c->req.cmd == 202u && g_aoc_count > 0u) {
                O2nIpcMsg m;
                if (o2n_ipc_parse(msg, cap, O2N_IPC_REQUEST, &m) == 0 && m.payload_size >= 16u) {
                    uint64_t did = o2n_rd64(m.payload + 8u);
                    bool found = false;
                    for (uint32_t k = 0; k < g_aoc_count; k++) {
                        if (g_aoc_ids[k] == did) { out_tag = (uint8_t)(k + 1u); found = true; break; }
                    }
                    if (!found) {
                        result = O2N_FS_RC_TARGET_NOT_FOUND;
                        goto reply;
                    }
                    ready = true;
                }
            }
            if (!ready) {
                if (first_seen(c->iface, c->req.cmd, 5u))
                    O2N_INFO("ipc %s %s %u: runtime child not ready, forwarding",
                             c->name, o2n_iface_name(c->iface), c->req.cmd);
                return false;
            }
            uint32_t n = __atomic_fetch_add(&g_local_next, 1u, __ATOMIC_RELAXED) + 1u;
            out_obj = O2N_IPC_LOCAL_ID_BASE + ((n & 0xFFFFu) ? (n & 0xFFFFu) : 1u);
            result = 0u;
        } else if (cls == O2N_CMD_UNCLASSIFIED) {
            if (first_seen(c->iface, c->req.cmd, 2u))
                O2N_INFO("ipc %s %s %u: unclassified command forwarded",
                         c->name, o2n_iface_name(c->iface), c->req.cmd);
            return false;
        } else {
            child = o2n_iface_child(c->iface, c->req.cmd);
            if (c->iface == O2N_IF_LDN_USER && c->req.cmd == 106u) {
                if (first_seen(c->iface, c->req.cmd, 0u))
                    O2N_INFO("ipc %s %s %u: answered locally (0)",
                             c->name, o2n_iface_name(c->iface), c->req.cmd);
                result = 0u;
            } else if (child != O2N_IF_NONE && o2n_iface_local(child)) {
                uint32_t n = __atomic_fetch_add(&g_local_next, 1u, __ATOMIC_RELAXED) + 1u;
                out_obj = O2N_IPC_LOCAL_ID_BASE + ((n & 0xFFFFu) ? (n & 0xFFFFu) : 1u);
                result = 0u;
            } else {
                if (first_seen(c->iface, c->req.cmd, 0u))
                    O2N_INFO("ipc %s %s %u: Switch 2 command answered unknown",
                             c->name, o2n_iface_name(c->iface), c->req.cmd);
                result = O2N_IPC_RC_UNKNOWN_COMMAND;
            }
        }
    }

reply:
    write_reply(msg, cap, result, out_size ? out : NULL, out_size,
                out_obj ? &out_obj : NULL, out_obj ? 1u : 0u);
    if (out_obj) obj_set_tag(c->handle, out_obj, child, out_tag);
    if (close_out && n_close) {
        uint32_t nc = 0;
        for (uint32_t i = 0; i < c->req.num_move; i++) {
            uint32_t idx = c->req.num_copy + i;
            if (idx < O2N_IPC_MAX_HANDLES) close_out[nc++] = c->req.handles[idx];
        }
        *n_close = nc;
    }
    c->local = true;
    return true;
}

static void dump_words(const char *what, const uint8_t *b) {
    char hex[16u * 9u + 8u];
    size_t pos = 0;
    for (int i = 0; i < 16; i++)
        pos += (size_t)o2n_snprintf(hex + pos, sizeof(hex) - pos,
                                    i ? " %08x" : "%08x", o2n_rd32(b + (size_t)i * 4u));
    O2N_INFO("ipc raw %s: %s", what, hex);
}

static const char *kind_of(const O2nIpcMsg *r) {
    if (r->tipc) return "tipc";
    if (r->control) return "ctrl";
    if (r->type == 2u) return "close";
    if (r->cmif) return "cmif";
    return "hipc";
}

static size_t b64url(const uint8_t *in, size_t n, char *out) {
    static const char k_tbl[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    size_t o = 0;
    for (size_t i = 0; i < n; i += 3u) {
        uint32_t v = (uint32_t)in[i] << 16;
        if (i + 1u < n) v |= (uint32_t)in[i + 1u] << 8;
        if (i + 2u < n) v |= (uint32_t)in[i + 2u];
        out[o++] = k_tbl[(v >> 18) & 63u];
        out[o++] = k_tbl[(v >> 12) & 63u];
        if (i + 1u < n) out[o++] = k_tbl[(v >> 6) & 63u];
        if (i + 2u < n) out[o++] = k_tbl[v & 63u];
    }
    out[o] = '\0';
    return o;
}

static bool acc_ssl_fix(O2nIpcCall *c, void *msg, size_t cap,
                        const O2nIpcMsg *resp, uint32_t *result) {
    if (!c->parsed || !c->req.cmif || c->req.control || c->local || !c->req.domain) return false;
    static uint32_t s_acc_log;
    if (c->iface == O2N_IF_ACC_MANAGER && c->req.cmd == 1u && *result == 0u &&
        resp->payload_size >= 8u) {
        g_acc_nsa = o2n_rd64(resp->payload);
        return false;
    }
    if (c->iface == O2N_IF_ACC_MANAGER && c->req.cmd == 0u && *result != 0u) {
        *result = 0u;
        return write_reply(msg, cap, 0u, NULL, 0u, NULL, 0u);
    }
    if ((c->iface == O2N_IF_ACC_ASYNC || c->iface == O2N_IF_ACC_LICENSE_ASYNC) &&
        c->req.cmd == 3u && *result != 0u) {
        if (__atomic_fetch_add(&s_acc_log, 1u, __ATOMIC_RELAXED) < 4u)
            O2N_INFO("ipc %s: acc async cmd 3 result 0x%x rewritten to 0", c->name, *result);
        *result = 0u;
        return write_reply(msg, cap, 0u, NULL, 0u, NULL, 0u);
    }
    if (c->iface == O2N_IF_ACC_LICENSE_ASYNC && c->req.cmd == 100u) {
        uint8_t out[4];
        o2n_wr32(out, 1u);
        *result = 0u;
        return write_reply(msg, cap, 0u, out, 4u, NULL, 0u);
    }
    if (c->iface == O2N_IF_ACC_MANAGER && (c->req.cmd == 3u || c->req.cmd == 4u)) {
        static const char k_hdr[] = "{\"alg\":\"none\",\"typ\":\"JWT\"}";
        char pay[64];
        size_t pl = (size_t)o2n_snprintf(pay, sizeof(pay), "{\"sub\":\"%016lx\"}",
                                         (unsigned long)g_acc_nsa);
        char tok[160];
        size_t n = b64url((const uint8_t *)k_hdr, sizeof(k_hdr) - 1u, tok);
        tok[n++] = '.';
        n += b64url((const uint8_t *)pay, pl, tok + n);
        tok[n++] = '.';
        tok[n] = '\0';
        if (!c->req.num_recv || c->req.recv_size < n || !g_acc_nsa) {
            O2N_ERR("ipc %s: cannot write ID token cache (recv=%lu need=%lu nsa=%lx)",
                    c->name, (unsigned long)c->req.recv_size, (unsigned long)n,
                    (unsigned long)g_acc_nsa);
            return false;
        }
        o2n_memcpy((void *)(uintptr_t)c->req.recv_addr, tok, n);
        if (__atomic_fetch_add(&s_acc_log, 1u, __ATOMIC_RELAXED) < 4u)
            O2N_INFO("ipc %s: synthesized unsigned ID token (%lu bytes)", c->name, (unsigned long)n);
        uint8_t out[4];
        o2n_wr32(out, (uint32_t)n);
        *result = 0u;
        return write_reply(msg, cap, 0u, out, 4u, NULL, 0u);
    }
    if (c->iface == O2N_IF_SSL_ROOT && g_cloud_ca) {
        uint32_t need = (uint32_t)(0x18u + g_cloud_ca_size);
        if (c->req.cmd == 3u) {
            uint8_t out[4];
            o2n_wr32(out, need);
            *result = 0u;
            return write_reply(msg, cap, 0u, out, 4u, NULL, 0u);
        }
        if (c->req.cmd == 2u) {
            if (!c->req.num_recv || c->req.recv_size < need) {
                O2N_ERR("ipc %s: ssl CA buffer too small (%lu < %u)",
                        c->name, (unsigned long)c->req.recv_size, need);
                return false;
            }
            uint8_t *dst = (uint8_t *)(uintptr_t)c->req.recv_addr;
            o2n_wr32(dst, 1u);
            o2n_wr32(dst + 4u, 1u);
            wr64_le(dst + 8u, g_cloud_ca_size);
            wr64_le(dst + 16u, 0x18ull);
            o2n_memcpy(dst + 0x18u, g_cloud_ca, g_cloud_ca_size);
            uint8_t out[4];
            o2n_wr32(out, 1u);
            *result = 0u;
            return write_reply(msg, cap, 0u, out, 4u, NULL, 0u);
        }
    }
    return false;
}

static void ssl_import_ca(O2nIpcCall *c, void *msg, size_t cap, uint32_t ctx) {
    size_t len = cap < LDN_MSG_MAX ? cap : LDN_MSG_MAX;
    if (!g_cloud_ca || !c->send || len < 0x50u) return;
    uint8_t saved[LDN_MSG_MAX];
    o2n_memcpy(saved, msg, len);
    uint8_t *b = (uint8_t *)msg;
    o2n_memset(b, 0, 0x50u);
    o2n_wr32(b, 4u | (1u << 20));
    o2n_wr32(b + 4u, 17u);
    a_desc_write(b + 8u, (uint64_t)(uintptr_t)g_cloud_ca, g_cloud_ca_size);
    b[32] = 1u;
    o2n_wr32(b + 36u, ctx);
    o2n_wr32(b + 48u, MAGIC_SFCI);
    o2n_wr32(b + 56u, 4u); /* ImportServerPki */
    o2n_wr32(b + 64u, 1u); /* DER */
    uint32_t krc = c->send(c->send_ctx, c->handle, msg, cap);
    o2n_memcpy(msg, saved, len);
    static uint32_t s_ca_log;
    if (krc) O2N_ERR("ipc %s: ImportServerPki failed (kernel 0x%x)", c->name, krc);
    else if (__atomic_fetch_add(&s_ca_log, 1u, __ATOMIC_RELAXED) < 4u)
        O2N_INFO("ipc %s: imported cloud CA (%lu bytes) into SSL context %u",
                 c->name, (unsigned long)g_cloud_ca_size, ctx);
}

void o2n_ipc_end(O2nIpcCall *c, uint32_t kernel_rc, void *msg, size_t cap, int trace_mode) {
    if (c->scratch && g_scratch_free) {
        g_scratch_free(c->scratch);
        c->scratch = NULL;
    }

    O2nIpcMsg resp;
    o2n_memset(&resp, 0, sizeof(resp));
    bool have_resp = false;
    uint32_t result = kernel_rc;

    if (kernel_rc == 0u && c->parsed && c->req.type != 2u) {
        int rmode = c->req.tipc ? O2N_IPC_RESPONSE_TIPC : O2N_IPC_RESPONSE_CMIF;
        if (o2n_ipc_parse(msg, cap, rmode, &resp) == 0) {
            have_resp = true;
            result = resp.result;
            if (acc_ssl_fix(c, msg, cap, &resp, &result))
                have_resp = (o2n_ipc_parse(msg, cap, rmode, &resp) == 0);
        }
    }

    bool closed = (c->parsed && c->req.type == 2u && kernel_rc == O2N_IPC_KERNEL_SESSION_CLOSED);
    bool fail = (result != 0u && !closed);
    c->result = result;

    __atomic_store_n(&g_vib_trace, (trace_mode != O2N_TRACE_OFF) ? 1u : 0u, __ATOMIC_RELAXED);
    if (trace_mode != O2N_TRACE_OFF && have_resp && c->parsed && c->req.cmif && !c->req.control &&
        o2n_strncmp(c->name, "hid", 3u) == 0 && c->req.cmd == 200u && resp.payload_size >= 8u) {
        O2N_INFO("vibration: device info type=%u pos=%u",
                 o2n_rd32(resp.payload), o2n_rd32(resp.payload + 4u));
    }

    if (have_resp && result == 0u && c->parsed && c->req.control && c->req.cmd == 0u &&
        resp.payload_size >= 4u) {
        domain_make(c->handle);
        uint32_t root_id = o2n_rd32(resp.payload);
        O2nIface rif = o2n_iface_root(c->name);
        if (rif != O2N_IF_NONE) {
            obj_set(c->handle, root_id, rif);
            O2N_INFO("ipc %s: domain root object %u is %s",
                     c->name, root_id, o2n_iface_name(rif));
        }
    }

    if (have_resp && !c->local) {
        if (c->iface == O2N_IF_LDN_USER && c->req.cmif && c->req.cmd != 206u &&
            ldn_dump_cmd(c->req.cmd))
            ldn_dump(c, c->req.cmd, msg, cap, true);
        bsd_log_reply(c, &resp, result);
    }

    if (have_resp && result == 0u && !c->local && resp.domain &&
        resp.num_out_objects >= 1u && resp.payload_size >= 4u) {
        uint32_t oid = o2n_rd32(resp.payload);
        if (c->iface == O2N_IF_SSL_ROOT && !c->req.control && c->req.cmif &&
            (c->req.cmd == 0u || c->req.cmd == 100u)) {
            ssl_import_ca(c, msg, cap, oid);
            o2n_ipc_parse(msg, cap, O2N_IPC_RESPONSE_CMIF, &resp);
        }
        uint32_t eff_cmd = c->sent_as >= 0 ? (uint32_t)c->sent_as : c->req.cmd;
        O2nIface ch = o2n_iface_child(c->iface, eff_cmd);
        if (ch != O2N_IF_NONE && !o2n_iface_local(ch))
            obj_set(c->handle, oid, ch);
    }

    file_size_reply(c, kernel_rc, &resp, have_resp, result);
    save_size_reply(c, &resp, have_resp, result);

    if (kernel_rc == 0u && !c->local && c->parsed && c->req.domain && c->req.domain_cmd == 2u)
        obj_del(c->handle, c->req.object_id);

    if (have_resp && result == 0u && !c->local && c->iface == O2N_IF_AM_APP_FUNCS &&
        c->req.cmd == 21u && resp.payload_size >= 8u &&
        (size_t)(resp.payload - (const uint8_t *)msg) + 8u <= cap) {
        desired_language((uint8_t *)msg + (resp.payload - (const uint8_t *)msg));
    }

    if (c->dump) {
        dump_words("request", g_dump_req);
        if (kernel_rc == 0u && cap >= 64u) dump_words("response", (const uint8_t *)msg);
    }

    if (have_resp && result == 0u && resp.num_move > 0u && !c->local) {
        uint32_t hidx = resp.num_copy < O2N_IPC_MAX_HANDLES ? resp.num_copy : 0u;
        uint32_t h = resp.handles[hidx];
        if (c->sm_get) {
            o2n_ipc_name_handle(h, c->sm_name);
            if (c->aud_open) sess_set_kind(h, SESS_AUD);
            else if (o2n_strcmp(c->sm_name, "ldr:ro") == 0) sess_set_kind(h, SESS_RO);
            else if (o2n_strcmp(c->sm_name, "pl:u") == 0) sess_set_kind(h, SESS_PL);
            else if (o2n_strcmp(c->sm_name, "fsp-srv") == 0) sess_set_kind(h, SESS_FS);
            else if (o2n_strcmp(c->sm_name, "aoc:u") == 0 && g_aoc_count > 0u) sess_set_kind(h, SESS_AOC);
        } else if (!resp.domain) {
            char nm[O2N_IPC_NAME_MAX];
            o2n_snprintf(nm, sizeof(nm), "%s:%u", c->name, c->req.cmd);
            o2n_ipc_name_handle(h, nm);
            if (o2n_strcmp(c->name, "ldn:u") == 0 && !c->req.control && c->req.cmd == 0u) {
                sess_set_kind(h, SESS_LDN);
            } else if (c->req.control && (c->req.cmd == 2u || c->req.cmd == 4u)) {
                domain_share(c->handle, h);
                uint8_t pk = sess_kind(c->handle);
                if (pk != SESS_PLAIN) sess_set_kind(h, pk);
            }
        }
    }

    if (kernel_rc == 0u && !closed) {
        applet_end(c, result);
        am_note(c, have_resp ? &resp : NULL);
    }

    uint32_t calls = 0, fails = 0;
    count(key_of(c->name, &c->req), c, fail, &calls, &fails, &c->streak);
    if (trace_mode == O2N_TRACE_OFF) return;
    if (!(trace_mode == O2N_TRACE_ALL || calls < 3u || (fail && fails < 6u))) return;

    int lvl = (calls == 0u || fail) ? O2N_LOG_INFO : O2N_LOG_DEBUG;
    if (closed) {
        o2n_log(lvl, "ipc %s close: connection closed (kernel 0x%x, the usual answer to a close)",
                c->name, kernel_rc);
        return;
    }
    char extra[64];
    extra[0] = '\0';
    if (c->req.domain && c->req.domain_cmd == 2u) {
        o2n_strlcpy(extra, c->local ? " (close object, local)" : " (close object)", sizeof(extra));
    } else if (c->local) {
        o2n_strlcpy(extra, " (local)", sizeof(extra));
    } else if (c->sent_as >= 0) {
        o2n_snprintf(extra, sizeof(extra), " (sent as %d)", c->sent_as);
    } else if (c->sm_get) {
        o2n_snprintf(extra, sizeof(extra), " \"%s\"", c->sm_name);
    }
    if (kernel_rc != 0u) {
        o2n_log(lvl, "ipc %s %s %u%s: kernel 0x%x",
                c->name, kind_of(&c->req), c->req.cmd, extra, kernel_rc);
        return;
    }
    if (!have_resp) {
        o2n_log(lvl, "ipc %s %s %u%s: done (type %u)",
                c->name, kind_of(&c->req), c->req.cmd, extra, c->req.type);
        return;
    }
    char hs[48];
    hs[0] = '\0';
    if (resp.num_copy || resp.num_move || resp.num_out_objects)
        o2n_snprintf(hs, sizeof(hs), " [copy %u move %u obj %u]",
                     resp.num_copy, resp.num_move, resp.num_out_objects);
    o2n_log(lvl, "ipc %s %s %u%s -> 0x%x%s",
            c->name, kind_of(&c->req), c->req.cmd, extra, result, hs);
}
