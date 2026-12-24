/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch/arm/counter.h>
#include <switch/arm/tls.h>
#include <switch/kernel/svc.h>
#include <switch/types.h>

#include "o2n/gate.h"
#include "o2n/ipc.h"
#include "o2n/log.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/spin.h"
#include "o2n/util.h"
#include "romfs_ahead.h"

#define MAGIC_SFCI 0x49434653u
#define IPC_BUFFER 0x100u
#define FS_PATH_BUF 0x301u
#define ODD_LOGS 8u

typedef struct {
    const O2nRomfsImage *img;
    const O2nRomfsHandle *handles;
} RomSlot;

typedef struct {
    uint64_t addr;
    uint64_t off;
    uint32_t size;
    uint32_t seq;
} Recent;

static const O2nRomfsImage *g_img;
static const O2nRomfsHandle *g_handles;
static RomSlot g_slots[1 + O2N_IPC_AOC_MAX];
static const char *const *g_names;
static O2nRomfsFileStat *g_fstat;

static uint32_t g_short_logged;
static uint32_t g_pad_logged;
static uint32_t g_end_logged;
static uint32_t g_touched;
static uint64_t g_reads;
static uint64_t g_bytes;
static uint64_t g_read_ticks;
static uint64_t g_read_max;

/* The overlay: ranges of files that come from a pack file instead. */
static uint32_t g_novl;
static const O2nRovl *g_ovl;
static O2nRomfsHandle g_ovl_pack;
static uint64_t g_ovl_bytes;             /* read from it */
static uint8_t g_ovl_seen[O2N_ROVL_MAX]; /* a range's first read is logged */

/* Read-ahead: one buffer, for the file that is read in order. */
static uint32_t g_ahead_on;
static O2nSpin g_ahead_lock = O2N_SPIN_INIT;
static O2nRomfsAhead g_ahead;
static _Alignas(4096) uint8_t g_ahead_bytes[O2N_ROMFS_AHEAD_CAP];
static uint64_t g_ahead_hits;
static uint64_t g_ahead_fills;
static uint64_t g_ahead_hit_bytes;

/* Files that are opened at a read, and closed when others need the place. */
static O2nRomfsLazy *g_lazy;
static const char *g_root; /* the folder they are in */
static uint32_t g_fs_session;
static uint32_t g_fs_object;
static O2nSpin g_lazy_lock = O2N_SPIN_INIT;
static uint32_t g_hand; /* the next place to look at */
static int32_t g_slot[O2N_ROMFS_LAZY_OPEN];
static uint32_t g_lazy_opens;
static uint32_t g_lazy_closes;
static uint32_t g_open_failed;

static Recent g_recent[O2N_ROMFS_RECENT];
static uint32_t g_recent_next;

static const char *name_of(uint32_t entry) {
    return (g_names && g_names[entry]) ? g_names[entry] : "?";
}

static void note_recent(uint64_t off, uint64_t addr, uint64_t size) {
    uint32_t n = __atomic_fetch_add(&g_recent_next, 1u, __ATOMIC_RELAXED);
    Recent *r = &g_recent[n % O2N_ROMFS_RECENT];
    __atomic_store_n(&r->seq, 0u, __ATOMIC_RELAXED);
    r->addr = addr;
    r->off = off;
    r->size = size > 0xFFFFFFFFull ? 0xFFFFFFFFu : (uint32_t)size;
    __atomic_store_n(&r->seq, n + 1u, __ATOMIC_RELEASE);
}

static void log_one_recent(const O2nRomfsImage *img, const char *why,
                           uint32_t ago, const Recent *r) {
    O2nRomfsSpan s;
    if (o2n_romfs_span(img, r->off, r->size ? r->size : 1u, &s) &&
        s.kind == O2N_ROMFS_SPAN_FILE) {
        O2N_INFO("romfs: %s read %u reads ago: 0x%x bytes of %s at +0x%lx into 0x%lx..0x%lx",
                 why, ago, r->size, name_of(img->files[s.file].entry),
                 (unsigned long)s.file_off, (unsigned long)r->addr,
                 (unsigned long)(r->addr + r->size));
    } else {
        O2N_INFO("romfs: %s read %u reads ago: 0x%x bytes at image 0x%lx (not file data) into 0x%lx..0x%lx",
                 why, ago, r->size, (unsigned long)r->off,
                 (unsigned long)r->addr, (unsigned long)(r->addr + r->size));
    }
}

static int64_t file_before(const O2nRomfsImage *img, uint64_t off) {
    uint32_t lo = 0, hi = img->file_count;
    while (lo < hi) {
        uint32_t mid = lo + (hi - lo) / 2u;
        if (img->files[mid].offset < off)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return lo > 0u ? (int64_t)img->files[lo - 1u].entry : -1;
}

static void count_file(const O2nRomfsImage *img, const O2nRomfsSpan *s, bool new_read) {
    if (!g_fstat)
        return;
    uint32_t e = img->files[s->file].entry;
    O2nRomfsFileStat *st = &g_fstat[e];
    if (new_read)
        __atomic_fetch_add(&st->reads, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&st->bytes, s->len, __ATOMIC_RELAXED);
    if (__atomic_exchange_n(&st->seen, 1u, __ATOMIC_RELAXED) == 0u) {
        uint32_t n = __atomic_add_fetch(&g_touched, 1u, __ATOMIC_RELAXED);
        O2N_INFO("romfs: first read of %s: 0x%lx bytes at +0x%lx of 0x%lx (file %u of %u read)",
                 name_of(e), (unsigned long)s->len, (unsigned long)s->file_off,
                 (unsigned long)img->files[s->file].size, n, img->file_count);
    }
}

static uint32_t file_read(const O2nRomfsHandle *h, uint64_t off,
                          uint64_t addr, uint64_t size, uint64_t *got) {
    off += h->base;
    if (h->nparts == 0u)
        return o2n_romfs_file_read(h, off, addr, size, got);
    uint32_t k = 0;
    uint64_t in = 0, left = 0;
    if (!o2n_romfs_part_at(h->part_sizes, h->nparts, off, &k, &in, &left)) {
        *got = 0;
        return 0;
    }
    return o2n_romfs_file_read(&h->parts[k], in, addr, size < left ? size : left, got);
}

static uint32_t ahead_read(const O2nRomfsHandle *h, uint32_t entry, uint64_t off,
                           uint64_t addr, uint64_t size, uint64_t *got) {
    if (!__atomic_load_n(&g_ahead_on, __ATOMIC_ACQUIRE) ||
        !o2n_spin_trylock(&g_ahead_lock))
        return file_read(h, off, addr, size, got);

    O2nRomfsReadPlan plan = o2n_romfs_ahead_plan(&g_ahead, entry, off, UINT64_MAX / 2u, size);
    if (plan.refill != 0u) {
        uint64_t buffered = 0;
        uint32_t rc = file_read(h, off, (uintptr_t)g_ahead_bytes, plan.refill, &buffered);
        if (rc == 0u && buffered >= plan.size && buffered <= plan.refill) {
            g_ahead.start = off;
            g_ahead.buffered = (uint32_t)buffered;
            plan.hit = true;
            plan.skip = 0;
            __atomic_fetch_add(&g_ahead_fills, 1u, __ATOMIC_RELAXED);
        } else {
            g_ahead.buffered = 0;
        }
    }

    if (plan.hit && o2n_gate_writable(addr, plan.size)) {
        o2n_memcpy((void *)(uintptr_t)addr, g_ahead_bytes + plan.skip, plan.size);
        *got = plan.size;
        o2n_spin_unlock(&g_ahead_lock);
        __atomic_fetch_add(&g_ahead_hits, 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_ahead_hit_bytes, plan.size, __ATOMIC_RELAXED);
        return 0;
    }

    o2n_spin_unlock(&g_ahead_lock);
    return file_read(h, off, addr, size, got);
}

static uint32_t raw_open(const char *path, uint32_t *obj) {
    uint8_t *m = (uint8_t *)armGetTls();
    o2n_memset(m, 0, IPC_BUFFER);
    uint64_t a = (uintptr_t)path;
    o2n_wr32(m + 0, 4u | (1u << 16));
    o2n_wr32(m + 4, 13u);
    o2n_wr32(m + 8, ((uint32_t)((a >> 36) & 0x3Fu) << 6) |
                        ((uint32_t)((a >> 32) & 0xFu) << 12) |
                        ((uint32_t)FS_PATH_BUF << 16));
    o2n_wr32(m + 12, (uint32_t)a);
    m[16] = 1u;
    m[18] = 20u;
    o2n_wr32(m + 20, g_fs_object);
    o2n_wr32(m + 32, MAGIC_SFCI);
    o2n_wr32(m + 40, 8u);
    o2n_wr32(m + 48, 1u);

    uint32_t rc = svcSendSyncRequest(g_fs_session);
    if (rc != 0u)
        return rc;
    O2nIpcMsg r;
    if (o2n_ipc_parse(m, IPC_BUFFER, O2N_IPC_RESPONSE_CMIF, &r) != 0 || !r.cmif)
        return O2N_FS_RC_OUT_OF_RANGE;
    if (r.result != 0u)
        return r.result;
    *obj = (r.domain && r.num_out_objects >= 1u && r.payload && r.payload_size >= 4u)
               ? o2n_rd32(r.payload)
               : 0u;
    return *obj != 0u ? 0u : O2N_FS_RC_OUT_OF_RANGE;
}

static void raw_close(uint32_t object) {
    uint8_t *m = (uint8_t *)armGetTls();
    o2n_memset(m, 0, IPC_BUFFER);
    o2n_wr32(m + 0, 4u);
    o2n_wr32(m + 4, 8u);
    m[16] = 2u;
    o2n_wr32(m + 20, object);
    (void)svcSendSyncRequest(g_fs_session);
}

static bool lazy_path(uint32_t entry, char *buf) {
    o2n_memset(buf, 0, FS_PATH_BUF);
    const char *parts[3] = {g_root, "/", g_names ? g_names[entry] : NULL};
    size_t n = 0;
    for (int i = 0; i < 3; i++) {
        const char *s = parts[i];
        if (!s)
            return false;
        while (*s) {
            if (n + 1u >= FS_PATH_BUF)
                return false;
            buf[n++] = *s++;
        }
    }
    return true;
}

static int lazy_slot(void) {
    for (uint32_t k = 0; k < O2N_ROMFS_LAZY_OPEN; k++) {
        if (g_slot[k] < 0)
            return (int)k;
    }
    for (uint32_t step = 0; step < 3u * O2N_ROMFS_LAZY_OPEN; step++) {
        uint32_t k = g_hand;
        g_hand = (g_hand + 1u) % O2N_ROMFS_LAZY_OPEN;
        O2nRomfsLazy *z = &g_lazy[g_slot[k]];
        if (__atomic_exchange_n(&z->used, 0u, __ATOMIC_RELAXED) != 0u)
            continue;
        if (__atomic_load_n(&z->refs, __ATOMIC_SEQ_CST) != 0u)
            continue;
        uint32_t obj = __atomic_exchange_n(&z->object, 0u, __ATOMIC_SEQ_CST);
        if (__atomic_load_n(&z->refs, __ATOMIC_SEQ_CST) != 0u) {
            __atomic_store_n(&z->object, obj, __ATOMIC_SEQ_CST);
            continue;
        }
        raw_close(obj);
        __atomic_fetch_add(&g_lazy_closes, 1u, __ATOMIC_RELAXED);
        g_slot[k] = -1;
        return (int)k;
    }
    return -1;
}

static uint32_t lazy_open(uint32_t entry, O2nRomfsLazy *z, uint32_t *obj) {
    char path[FS_PATH_BUF];
    uint32_t rc = lazy_path(entry, path) ? 0u : O2N_FS_RC_OUT_OF_RANGE;
    if (rc == 0u) {
        o2n_spin_lock(&g_lazy_lock);
        *obj = __atomic_load_n(&z->object, __ATOMIC_SEQ_CST);
        if (*obj == 0u) {
            int k = lazy_slot();
            if (k < 0) {
                rc = O2N_FS_RC_OUT_OF_RANGE;
            } else {
                rc = raw_open(path, obj);
                if (rc == 0u) {
                    __atomic_store_n(&z->object, *obj, __ATOMIC_SEQ_CST);
                    g_slot[k] = (int32_t)entry;
                    __atomic_fetch_add(&g_lazy_opens, 1u, __ATOMIC_RELAXED);
                }
            }
        }
        o2n_spin_unlock(&g_lazy_lock);
    }
    if (rc != 0u && __atomic_fetch_add(&g_open_failed, 1u, __ATOMIC_RELAXED) < ODD_LOGS) {
        O2N_ERR("romfs: %s could not be opened when the game read it: 0x%x (%u opened late so far, %u closed again)",
                name_of(entry), rc,
                __atomic_load_n(&g_lazy_opens, __ATOMIC_RELAXED),
                __atomic_load_n(&g_lazy_closes, __ATOMIC_RELAXED));
    }
    return rc;
}

static uint32_t lazy_take(uint32_t entry, O2nRomfsLazy *z, O2nRomfsHandle *h) {
    __atomic_fetch_add(&z->refs, 1u, __ATOMIC_SEQ_CST);
    uint32_t obj = __atomic_load_n(&z->object, __ATOMIC_SEQ_CST);
    uint32_t rc = obj != 0u ? 0u : lazy_open(entry, z, &obj);
    if (rc != 0u) {
        __atomic_fetch_sub(&z->refs, 1u, __ATOMIC_SEQ_CST);
        return rc;
    }
    __atomic_store_n(&z->used, 1u, __ATOMIC_RELAXED);
    O2nRomfsHandle open;
    o2n_memset(&open, 0, sizeof(open));
    open.object = obj;
    open.session = g_fs_session;
    *h = open;
    return 0;
}

static void lazy_give(O2nRomfsLazy *z) {
    __atomic_fetch_sub(&z->refs, 1u, __ATOMIC_SEQ_CST);
}

static uint32_t read_with(const O2nRomfsHandle *h, uint32_t entry,
                          uint64_t off, uint64_t addr, uint64_t size) {
    for (uint64_t done = 0, got; done < size; done += got) {
        got = 0;
        const uint32_t rc =
            ahead_read(h, entry, off + done, addr + done, size - done, &got);
        if (rc != 0u) {
            O2N_ERR("romfs: IFile Read of file %u at 0x%lx (0x%lx bytes): 0x%x",
                    entry, (unsigned long)(off + done), (unsigned long)(size - done), rc);
            return rc;
        }
        if (got == 0u) {
            if (__atomic_exchange_n(&g_short_logged, 1u, __ATOMIC_RELAXED) == 0u) {
                O2N_ERR("romfs: file %u ended at 0x%lx, before its size at boot",
                        entry, (unsigned long)(off + done));
            }
            return O2N_FS_RC_OUT_OF_RANGE;
        }
    }
    return 0;
}

/* From the file itself, whether it is open all the time or at reads. */
static uint32_t own_read(uint32_t entry, uint64_t off, uint64_t addr, uint64_t size) {
    O2nRomfsLazy *z = g_lazy ? &g_lazy[entry] : NULL;
    if (!z || !z->lazy)
        return read_with(&g_handles[entry], entry, off, addr, size);
    O2nRomfsHandle taken;
    const uint32_t no = lazy_take(entry, z, &taken);
    if (no != 0u)
        return no;
    const uint32_t rc = read_with(&taken, entry, off, addr, size);
    lazy_give(z);
    return rc;
}

/* From the overlay's pack file, at `pack`; k: the range, for the log. */
static uint32_t pack_read(uint32_t entry, uint32_t k, uint64_t off,
                          uint64_t pack, uint64_t addr, uint64_t size) {
    if (k < O2N_ROVL_MAX && __atomic_exchange_n(&g_ovl_seen[k], 1u, __ATOMIC_RELAXED) == 0u) {
        O2N_INFO("romfs: overlay range %u is in use: %s is read from %s at +0x%lx",
                 k, name_of(entry), O2N_ROVL_NAME, (unsigned long)off);
    }
    for (uint64_t done = 0, got; done < size; done += got) {
        got = 0;
        const uint32_t rc =
            o2n_romfs_file_read(&g_ovl_pack, pack + done, addr + done, size - done, &got);
        if (rc == 0u && got != 0u)
            continue;
        O2N_ERR("romfs: %s: reading 0x%lx bytes at 0x%lx for %s: 0x%x, and %lu bytes came",
                O2N_ROVL_NAME, (unsigned long)(size - done), (unsigned long)(pack + done),
                name_of(entry), rc, (unsigned long)got);
        return rc ? rc : O2N_FS_RC_OUT_OF_RANGE;
    }
    __atomic_fetch_add(&g_ovl_bytes, size, __ATOMIC_RELAXED);
    return 0;
}

/* Whose read it is: of an add-on, of the game's image, or of that but ahead
   of the game, which is not counted. */
typedef enum { READ_SLOT, READ_GAME, READ_AHEAD } Reader;

static uint32_t span_read(const O2nRomfsImage *img, const O2nRomfsHandle *handles,
                          Reader reader, uint64_t off, uint64_t addr, uint64_t size) {
    const bool primary = reader == READ_GAME;
    if (!img || !handles)
        return O2N_FS_RC_OUT_OF_RANGE;
    uint64_t asked = size;
    uint64_t start = off;
    uint64_t t0 = primary ? armGetSystemTick() : 0u;
    int64_t last_entry = -1;

    if (primary)
        note_recent(off, addr, size);
    const bool have = primary && o2n_start_reads_serve(off, addr, size);

    while (size != 0u) {
        O2nRomfsSpan s;
        if (!o2n_romfs_span(img, off, size, &s)) {
            if (primary && __atomic_fetch_add(&g_end_logged, 1u, __ATOMIC_RELAXED) < ODD_LOGS) {
                O2N_ERR("romfs: the image is 0x%lx bytes long; a read of [0x%lx, +0x%lx) wants more",
                        (unsigned long)img->size, (unsigned long)start, (unsigned long)asked);
            }
            return O2N_FS_RC_OUT_OF_RANGE;
        }
        void *const to = (void *)(uintptr_t)addr;
        if (s.kind == O2N_ROMFS_SPAN_MEM) {
            if (!have)
                o2n_memcpy(to, s.mem, s.len);
        } else if (s.kind == O2N_ROMFS_SPAN_ZERO) {
            if (!have)
                o2n_memset(to, 0, s.len);
            if (primary && off >= O2N_ROMFS_PARTITION &&
                __atomic_fetch_add(&g_pad_logged, 1u, __ATOMIC_RELAXED) < ODD_LOGS) {
                int64_t e = file_before(img, off);
                O2N_INFO("romfs: a read of [0x%lx, +0x%lx) covers 0x%lx padding bytes at 0x%lx (after %s)",
                         (unsigned long)start, (unsigned long)asked, (unsigned long)s.len,
                         (unsigned long)off, e >= 0 ? name_of((uint32_t)e) : "the header");
            }
        } else if (reader == READ_SLOT) {
            uint32_t e = img->files[s.file].entry;
            uint32_t rc = read_with(&handles[e], e, s.file_off, addr, s.len);
            if (rc != 0u)
                return rc;
        } else {
            uint32_t e = img->files[s.file].entry;
            if (primary)
                count_file(img, &s, last_entry != (int64_t)e);
            last_entry = (int64_t)e;
            const O2nRovl *ov = __atomic_load_n(&g_ovl, __ATOMIC_ACQUIRE);
            uint64_t done = have ? s.len : 0u; /* it is in memory already */
            while (done < s.len) {
                uint64_t pack = UINT64_MAX;
                uint64_t n = s.len - done;
                uint32_t k = UINT32_MAX;
                if (ov)
                    n = o2n_rovl_piece(ov, g_novl, e, s.file_off + done, n, &pack, &k);
                const uint64_t at = s.file_off + done, dst = addr + done;
                const uint32_t rc = pack != UINT64_MAX ? pack_read(e, k, at, pack, dst, n)
                                                       : own_read(e, at, dst, n);
                if (rc != 0u)
                    return rc;
                done += n;
            }
        }
        size -= s.len;
        addr += s.len;
        off += s.len;
    }

    if (primary) {
        uint64_t dt = armGetSystemTick() - t0;
        __atomic_fetch_add(&g_read_ticks, dt, __ATOMIC_RELAXED);
        uint64_t m = __atomic_load_n(&g_read_max, __ATOMIC_RELAXED);
        while (dt > m &&
               !__atomic_compare_exchange_n(&g_read_max, &m, dt, true,
                                            __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
        }
        __atomic_fetch_add(&g_reads, 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_bytes, asked, __ATOMIC_RELAXED);
    }
    return 0;
}

void o2n_romfs_io_log_recent(uint64_t lo, uint64_t hi, uint32_t max, uint32_t latest) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    if (!img)
        return;
    uint32_t next = __atomic_load_n(&g_recent_next, __ATOMIC_ACQUIRE);
    uint32_t have = next < O2N_ROMFS_RECENT ? next : O2N_ROMFS_RECENT;
    uint32_t shown = 0;

    for (uint32_t ago = 1u; ago <= have && shown < max; ago++) {
        uint32_t n = next - ago;
        uint32_t idx = n % O2N_ROMFS_RECENT;
        if (__atomic_load_n(&g_recent[idx].seq, __ATOMIC_ACQUIRE) != n + 1u)
            continue;
        Recent r = g_recent[idx];
        if (r.seq != n + 1u)
            continue;
        if (r.addr < hi && r.addr + r.size > lo) {
            log_one_recent(img, "nearby", ago, &r);
            shown++;
        }
    }
    O2N_INFO("romfs: %u of the last %u reads wrote into 0x%lx..0x%lx",
             shown, have, (unsigned long)lo, (unsigned long)hi);

    uint32_t limit = have < latest ? have : latest;
    for (uint32_t ago = 1u; ago <= limit; ago++) {
        uint32_t n = next - ago;
        Recent r = g_recent[n % O2N_ROMFS_RECENT];
        if (r.seq == n + 1u)
            log_one_recent(img, "latest", ago, &r);
    }
}

void o2n_romfs_io_set_read_ahead(bool on) {
    __atomic_store_n(&g_ahead_on, on ? 1u : 0u, __ATOMIC_RELEASE);
}

void o2n_romfs_io_ahead_stats(uint64_t *hits, uint64_t *fills, uint64_t *hit_bytes) {
    *hits = __atomic_load_n(&g_ahead_hits, __ATOMIC_RELAXED);
    *fills = __atomic_load_n(&g_ahead_fills, __ATOMIC_RELAXED);
    *hit_bytes = __atomic_load_n(&g_ahead_hit_bytes, __ATOMIC_RELAXED);
}

void o2n_romfs_io_stats(uint64_t *reads, uint64_t *bytes) {
    *reads = __atomic_load_n(&g_reads, __ATOMIC_RELAXED);
    *bytes = __atomic_load_n(&g_bytes, __ATOMIC_RELAXED);
}

uint64_t o2n_romfs_io_ticks(void) {
    return __atomic_load_n(&g_read_ticks, __ATOMIC_RELAXED);
}

uint64_t o2n_romfs_io_take_max(void) {
    return __atomic_exchange_n(&g_read_max, 0u, __ATOMIC_RELAXED);
}

void o2n_romfs_io_files(uint32_t *read, uint32_t *total) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    *read = __atomic_load_n(&g_touched, __ATOMIC_RELAXED);
    *total = img ? img->file_count : 0u;
}

void o2n_romfs_io_set(const O2nRomfsImage *img, const O2nRomfsHandle *handles,
                      const char *const *names, O2nRomfsFileStat *stats) {
    g_handles = handles;
    g_names = names;
    g_fstat = stats;
    g_slots[0].handles = handles;
    __atomic_store_n(&g_slots[0].img, img, __ATOMIC_RELEASE);
    __atomic_store_n(&g_img, img, __ATOMIC_RELEASE);
}

void o2n_romfs_io_set_slot(uint32_t slot, const O2nRomfsImage *img,
                           const O2nRomfsHandle *handles) {
    if (slot == 0u || slot > O2N_IPC_AOC_MAX)
        return;
    g_slots[slot].handles = handles;
    __atomic_store_n(&g_slots[slot].img, img, __ATOMIC_RELEASE);
}

void o2n_romfs_io_set_lazy(O2nRomfsLazy *lazy, uint32_t session,
                           uint32_t fs_object, const char *root) {
    for (uint32_t i = 0; i < O2N_ROMFS_LAZY_OPEN; i++)
        g_slot[i] = -1;
    g_hand = 0;
    g_fs_session = session;
    g_fs_object = fs_object;
    g_root = root;
    g_lazy = lazy;
}

void o2n_romfs_io_set_overlay(const O2nRovl *ov, uint32_t n, const O2nRomfsHandle *pack) {
    g_ovl_pack = *pack;
    g_novl = n < O2N_ROVL_MAX ? n : O2N_ROVL_MAX;
    __atomic_store_n(&g_ovl, ov, __ATOMIC_RELEASE);
}

void o2n_romfs_io_report(void) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    if (!img || !g_fstat)
        return;
    O2N_INFO("romfs: %u of %u files read so far:",
             __atomic_load_n(&g_touched, __ATOMIC_RELAXED), img->file_count);
    if (g_lazy) {
        O2N_INFO("romfs: %u files opened at a read so far, %u closed for others, %u opens failed",
                 __atomic_load_n(&g_lazy_opens, __ATOMIC_RELAXED),
                 __atomic_load_n(&g_lazy_closes, __ATOMIC_RELAXED),
                 __atomic_load_n(&g_open_failed, __ATOMIC_RELAXED));
    }
    if (g_novl != 0u) {
        O2N_INFO("romfs: %lu KiB served from %s so far",
                 (unsigned long)(__atomic_load_n(&g_ovl_bytes, __ATOMIC_RELAXED) >> 10),
                 O2N_ROVL_NAME);
    }
    for (uint32_t i = 0; i < img->file_count; i++) {
        uint32_t e = img->files[i].entry;
        uint64_t reads = __atomic_load_n(&g_fstat[e].reads, __ATOMIC_RELAXED);
        if (reads != 0u) {
            uint64_t bytes = __atomic_load_n(&g_fstat[e].bytes, __ATOMIC_RELAXED);
            O2N_INFO("romfs:   %s: %lu reads, %lu KiB of %lu KiB",
                     name_of(e), (unsigned long)reads,
                     (unsigned long)(bytes >> 10),
                     (unsigned long)(img->files[i].size >> 10));
        }
    }
}

uint32_t o2n_romfs_file_read(const O2nRomfsHandle *h, uint64_t off,
                             uint64_t addr, uint64_t size, uint64_t *got) {
    uint8_t *m = (uint8_t *)armGetTls();
    o2n_memset(m, 0, IPC_BUFFER);
    bool domain = (h->object != 0u);
    o2n_wr32(m + 0, 4u | (1u << 24));
    o2n_wr32(m + 4, domain ? 18u : 14u);
    o2n_wr32(m + 8, (uint32_t)size);
    o2n_wr32(m + 12, (uint32_t)addr);
    o2n_wr32(m + 16, 1u |
                         ((uint32_t)((addr >> 36) & 0x3FFFFFu) << 2) |
                         ((uint32_t)((size >> 32) & 0xFu) << 24) |
                         ((uint32_t)((addr >> 32) & 0xFu) << 28));
    uint8_t *p = m + 32;
    if (domain) {
        p[0] = 1u;
        p[2] = 40u;
        o2n_wr32(p + 4, h->object);
        p += 16;
    }
    o2n_wr32(p + 0, MAGIC_SFCI);
    o2n_wr32(p + 8, 0u);
    o2n_wr64(p + 24, off);
    o2n_wr64(p + 32, size);

    uint32_t rc = svcSendSyncRequest(h->session);
    if (rc != 0u)
        return rc;
    O2nIpcMsg r;
    if (o2n_ipc_parse(m, IPC_BUFFER, O2N_IPC_RESPONSE_CMIF, &r) != 0 || !r.cmif)
        return O2N_FS_RC_OUT_OF_RANGE;
    if (r.result != 0u)
        return r.result;
    *got = (r.payload && r.payload_size >= 8u) ? o2n_rd64(r.payload) : 0u;
    return 0;
}

void o2n_romfs_io_lazy_close(uint32_t entry) {
    if (!g_lazy || !g_lazy[entry].lazy)
        return;
    o2n_spin_lock(&g_lazy_lock);
    uint32_t obj = __atomic_exchange_n(&g_lazy[entry].object, 0u, __ATOMIC_SEQ_CST);
    if (obj != 0u) {
        raw_close(obj);
        __atomic_fetch_add(&g_lazy_closes, 1u, __ATOMIC_RELAXED);
        for (uint32_t i = 0; i < O2N_ROMFS_LAZY_OPEN; i++) {
            if (g_slot[i] == (int32_t)entry)
                g_slot[i] = -1;
        }
    }
    o2n_spin_unlock(&g_lazy_lock);
}

void o2n_romfs_io_lazy_counts(uint32_t *opens, uint32_t *closes) {
    *opens = __atomic_load_n(&g_lazy_opens, __ATOMIC_RELAXED);
    *closes = __atomic_load_n(&g_lazy_closes, __ATOMIC_RELAXED);
}

uint32_t o2n_romfs_io_read_file(uint32_t entry, uint64_t off, uint64_t addr, uint64_t size) {
    return g_handles ? own_read(entry, off, addr, size) : O2N_FS_RC_OUT_OF_RANGE;
}

uint32_t o2n_romfs_io_read(uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    return span_read(img, g_handles, READ_GAME, off, addr, size);
}

uint32_t o2n_romfs_io_read_ahead(uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    return span_read(img, g_handles, READ_AHEAD, off, addr, size);
}

bool o2n_romfs_io_image(uint64_t *size, uint64_t *key) {
    const O2nRomfsImage *img = __atomic_load_n(&g_img, __ATOMIC_ACQUIRE);
    if (!img || g_lazy)
        return false;
    uint64_t k = 0xcbf29ce484222325ull; /* FNV-1a, a word at a time */
    for (uint32_t i = 0; i < img->file_count; i++) {
        k = (k ^ img->files[i].offset) * 0x100000001b3ull;
        k = (k ^ img->files[i].size) * 0x100000001b3ull;
    }
    *size = img->size;
    *key = k;
    return true;
}

uint32_t o2n_romfs_io_read_slot(uint32_t slot, uint64_t off, uint64_t addr, uint64_t size) {
    if (slot == 0u)
        return o2n_romfs_io_read(off, addr, size);
    if (slot > O2N_IPC_AOC_MAX)
        return O2N_FS_RC_OUT_OF_RANGE;
    const O2nRomfsImage *img = __atomic_load_n(&g_slots[slot].img, __ATOMIC_ACQUIRE);
    return span_read(img, g_slots[slot].handles, READ_SLOT, off, addr, size);
}
