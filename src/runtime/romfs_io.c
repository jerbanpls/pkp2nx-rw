/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Serves the game's reads of its RomFS. The image exists only as a list of
   files (o2n/romfs.h): each read is cut where one of them ends, and every
   piece comes from the image's tables, the start reader's memory, the overlay
   pack or a file on the SD card. From top to bottom: requests to the card, the
   read-ahead window, files opened late, reads, and what is told about them.
   All on the game's threads, so without the C library. */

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

#define UL(x) ((unsigned long)(x))
#define ODD_LOGS 8u /* lines about one kind of odd read */
#define RECENT 16384u /* reads that are remembered */

/* img is stored last and loaded first. */
static struct {
    const O2nRomfsImage *img;
    O2nRomfsFiles files;
} g_slot[1 + O2N_IPC_AOC_MAX];
#define GAME g_slot[0].files

struct O2nRomfsCounts g_o2n_romfs;

/* The game's last reads, to see later which of them wrote to an address. */
static struct {
    uint32_t next; /* how many there have been */
    struct Recent {
        uint64_t off;  /* in the image */
        uint64_t addr; /* in the game's memory */
        uint32_t size;
        uint32_t seq; /* the read's number from 1; 0: being written */
    } read[RECENT];
} g_recent;

/* The overlay: ranges of files that come from a pack file instead. */
static struct {
    const O2nRovl *range; /* stored last */
    uint32_t count;
    O2nRomfsSource pack;
    uint64_t bytes; /* read from it */
    uint8_t seen[O2N_ROVL_MAX];
} g_ovl;

static bool few(uint32_t *told) {
    return __atomic_fetch_add(told, 1u, __ATOMIC_RELAXED) < ODD_LOGS;
}

static bool first(uint8_t *seen) {
    return __atomic_exchange_n(seen, 1u, __ATOMIC_RELAXED) == 0u;
}

static const char *name_of(uint32_t entry) {
    const char *const name = GAME.note ? GAME.note[entry].name : NULL;
    return name ? name : "?";
}

/* --- requests to the SD card ------------------------------------------------------ */

#define MSG_BYTES 0x100u
#define SFCI 0x49434653u
#define PATH_BYTES 0x301u /* the service takes the terminator, too */

/* The thread's message buffer, cleared. In words: the kernel's part, then for a
   domain 4 words with the object, then the command. */
static uint32_t *message(void) {
    uint32_t *const w = armGetTls();
    o2n_memset(w, 0, MSG_BYTES);
    return w;
}

/* Sends what is in the buffer; the answer, if it is a good one. */
static uint32_t ask(uint32_t session, O2nIpcMsg *answer) {
    const uint32_t rc = svcSendSyncRequest(session);
    if (rc)
        return rc;
    if (o2n_ipc_parse(armGetTls(), MSG_BYTES, O2N_IPC_RESPONSE_CMIF, answer) != 0 || !answer->cmif)
        return O2N_FS_RC_OUT_OF_RANGE;
    return answer->result;
}

/* IFile::Read. */
uint32_t o2n_card_read(const O2nCardFile *f, uint64_t off, uint64_t addr, uint64_t size,
                       uint64_t *got) {
    uint32_t *const w = message();
    w[0] = 4u | 1u << 24; /* a request with one output buffer: its size, then where */
    w[1] = f->object ? 18u : 14u;
    w[2] = (uint32_t)size;
    w[3] = (uint32_t)addr;
    w[4] = 1u | (uint32_t)(addr >> 36 & 0x3FFFFF) << 2 | (uint32_t)(size >> 32 & 15) << 24 |
           (uint32_t)(addr >> 32 & 15) << 28;
    uint32_t *cmd = w + 8;
    if (f->object) {
        cmd[0] = 1u | 40u << 16;
        cmd[1] = f->object;
        cmd += 4;
    }
    cmd[0] = SFCI; /* command 0, option 0 */
    o2n_wr64(cmd + 6, off);
    o2n_wr64(cmd + 8, size);

    O2nIpcMsg answer;
    const uint32_t rc = ask(f->session, &answer);
    if (rc == 0u)
        *got = answer.payload && answer.payload_size >= 8u ? o2n_rd64(answer.payload) : 0u;
    return rc;
}

/* The same of a file of the image. In parts, there is more than one to read
   from: up to the end of the one that has off. */
static uint32_t source_read(const O2nRomfsSource *s, uint64_t off, uint64_t addr, uint64_t size,
                            uint64_t *got) {
    if (!s->parts.count)
        return o2n_card_read(&s->own, off, addr, size, got);
    O2nRomfsPartSpot at;
    if (!o2n_romfs_part_at(s->parts.size, s->parts.count, s->parts.from + off, &at)) {
        *got = 0;
        return 0;
    }
    return o2n_card_read(&s->parts.file[at.part], at.offset, addr, at.left < size ? at.left : size,
                         got);
}

/* --- the read-ahead window ---------------------------------------------------------- */

/* One buffer, for the file that is read in order just now. */
static struct {
    uint32_t on;
    O2nSpin lock;
    O2nRomfsAhead state;
} g_ahead = {.lock = O2N_SPIN_INIT};
static _Alignas(4096) uint8_t g_window[O2N_ROMFS_AHEAD_CAP];

/* Reads plan->refill bytes from off on, which the asked ones start. */
static void window_fill(const O2nRomfsSource *s, uint64_t off, O2nRomfsReadPlan *plan) {
    uint64_t came = 0;
    const uint32_t rc = source_read(s, off, (uintptr_t)g_window, plan->refill, &came);
    plan->hit = rc == 0u && came >= plan->size && came <= plan->refill;
    plan->skip = 0;
    g_ahead.state.buffered = plan->hit ? (uint32_t)came : 0u;
    if (plan->hit) {
        g_ahead.state.start = off;
        __atomic_fetch_add(&g_o2n_romfs.window.fills, 1u, __ATOMIC_RELAXED);
    }
}

/* False: the read has to go the plain way, for the reader's own error if there
   is one. A thread does not wait for the window. */
static bool window_read(const O2nRomfsSource *s, uint32_t file, uint64_t off, uint64_t addr,
                        uint64_t size) {
    if (!__atomic_load_n(&g_ahead.on, __ATOMIC_ACQUIRE) || !o2n_spin_trylock(&g_ahead.lock))
        return false;
    O2nRomfsReadPlan plan =
        o2n_romfs_ahead_plan(&g_ahead.state, file, off, UINT64_MAX / 2u, size);
    if (plan.refill)
        window_fill(s, off, &plan);
    const bool served = plan.hit && o2n_gate_writable(addr, size);
    if (served)
        o2n_memcpy((void *)(uintptr_t)addr, g_window + plan.skip, size);
    o2n_spin_unlock(&g_ahead.lock);
    if (served) {
        __atomic_fetch_add(&g_o2n_romfs.window.hits, 1u, __ATOMIC_RELAXED);
        __atomic_fetch_add(&g_o2n_romfs.window.hit_bytes, size, __ATOMIC_RELAXED);
    }
    return served;
}

/* --- files opened late ---------------------------------------------------------------- */

/* With more files than may be open, some are opened at their first read and
   closed when others need the place. A reader adds itself to readers before it
   looks at the object; who closes takes the object away before looking at
   readers. In one order for all (SEQ_CST), so one of them sees the other. */
static struct {
    O2nSpin lock;                       /* for all that opens or closes */
    int32_t entry[O2N_ROMFS_LATE_OPEN]; /* of the file in each place; -1: free */
    uint32_t hand;                      /* the place to look at next */
    uint32_t failed;
} g_open = {.lock = O2N_SPIN_INIT};

/* IFileSystem::OpenFile for reading. */
static uint32_t card_open(const char path[PATH_BYTES], uint32_t *object) {
    const uint64_t at = (uintptr_t)path;
    uint32_t *const w = message();
    w[0] = 4u | 1u << 16; /* a request with one static buffer: the path */
    w[1] = 13u;
    w[2] = (uint32_t)(at >> 36 & 0x3F) << 6 | (uint32_t)(at >> 32 & 15) << 12 | PATH_BYTES << 16;
    w[3] = (uint32_t)at;
    w[4] = 1u | 20u << 16; /* the domain's part */
    w[5] = GAME.card.object;
    w[8] = SFCI;
    w[10] = 8u;
    w[12] = 1u;

    O2nIpcMsg answer;
    const uint32_t rc = ask(GAME.card.session, &answer);
    if (rc)
        return rc;
    const bool has = answer.domain && answer.num_out_objects && answer.payload_size >= 4u;
    *object = has && answer.payload ? o2n_rd32(answer.payload) : 0u;
    return *object ? 0u : O2N_FS_RC_OUT_OF_RANGE;
}

static void card_close(uint32_t object) {
    uint32_t *const w = message();
    w[0] = 4u;
    w[1] = 8u;
    w[4] = 2u; /* the domain's: close */
    w[5] = object;
    svcSendSyncRequest(GAME.card.session);
    __atomic_fetch_add(&g_o2n_romfs.late_closes, 1u, __ATOMIC_RELAXED);
}

/* Closes the file in a place if it was not read since the last look, and
   nobody reads it now. */
static bool place_empty(uint32_t place) {
    O2nRomfsLate *const f = &GAME.late[g_open.entry[place]];
    if (__atomic_exchange_n(&f->recent, 0u, __ATOMIC_RELAXED) ||
        __atomic_load_n(&f->readers, __ATOMIC_SEQ_CST))
        return false;
    const uint32_t object = __atomic_exchange_n(&f->object, 0u, __ATOMIC_SEQ_CST);
    if (__atomic_load_n(&f->readers, __ATOMIC_SEQ_CST)) { /* one came in between */
        __atomic_store_n(&f->object, object, __ATOMIC_SEQ_CST);
        return false;
    }
    card_close(object);
    g_open.entry[place] = -1;
    return true;
}

/* A free place, for which a file may be closed; O2N_ROMFS_LATE_OPEN: all are
   being read. */
static uint32_t place_find(void) {
    uint32_t place = 0;
    while (place < O2N_ROMFS_LATE_OPEN && g_open.entry[place] >= 0)
        place++;
    /* Three rounds: the first may only take away the marks. */
    for (uint32_t looks = 3u * O2N_ROMFS_LATE_OPEN; place == O2N_ROMFS_LATE_OPEN && looks; looks--) {
        const uint32_t at = g_open.hand;
        g_open.hand = (at + 1u) % O2N_ROMFS_LATE_OPEN;
        if (place_empty(at))
            place = at;
    }
    return place;
}

/* folder/name, with zeros up to the end. */
static bool late_path(uint32_t entry, char path[PATH_BYTES]) {
    const char *const name = GAME.note ? GAME.note[entry].name : NULL;
    if (!GAME.folder || !name)
        return false;
    o2n_memset(path, 0, PATH_BYTES);
    const size_t dir = o2n_strlcpy(path, GAME.folder, PATH_BYTES);
    if (dir + 1u >= PATH_BYTES)
        return false;
    path[dir] = '/';
    return o2n_strlcpy(path + dir + 1u, name, PATH_BYTES - dir - 1u) < PATH_BYTES - dir - 1u;
}

/* The object of a file that was closed when its reader looked. */
static uint32_t late_open(uint32_t entry, uint32_t *object) {
    uint32_t *const kept = &GAME.late[entry].object;
    char path[PATH_BYTES];
    uint32_t rc = O2N_FS_RC_OUT_OF_RANGE;
    if (late_path(entry, path)) {
        o2n_spin_lock(&g_open.lock);
        *object = __atomic_load_n(kept, __ATOMIC_SEQ_CST);
        const uint32_t place = *object ? 0u : place_find();
        if (*object) {
            rc = 0; /* another reader was first */
        } else if (place < O2N_ROMFS_LATE_OPEN && (rc = card_open(path, object)) == 0u) {
            __atomic_store_n(kept, *object, __ATOMIC_SEQ_CST);
            __atomic_fetch_add(&g_o2n_romfs.late_opens, 1u, __ATOMIC_RELAXED);
            g_open.entry[place] = (int32_t)entry;
        }
        o2n_spin_unlock(&g_open.lock);
    }
    if (rc && few(&g_open.failed))
        O2N_ERR("romfs: %s could not be opened when the game read it: 0x%x (%u opened late so far, %u closed again)",
                name_of(entry), rc, __atomic_load_n(&g_o2n_romfs.late_opens, __ATOMIC_RELAXED),
                __atomic_load_n(&g_o2n_romfs.late_closes, __ATOMIC_RELAXED));
    return rc;
}

uint32_t o2n_romfs_io_late_close(uint32_t entry) {
    if (!GAME.late || o2n_romfs_is_open(&GAME.source[entry]))
        return 0;
    o2n_spin_lock(&g_open.lock);
    const uint32_t object = __atomic_exchange_n(&GAME.late[entry].object, 0u, __ATOMIC_SEQ_CST);
    if (object) {
        card_close(object);
        for (uint32_t place = 0; place < O2N_ROMFS_LATE_OPEN; place++) {
            if (g_open.entry[place] == (int32_t)entry)
                g_open.entry[place] = -1;
        }
    }
    o2n_spin_unlock(&g_open.lock);
    return object;
}

/* --- reads of one file ------------------------------------------------------------------ */

/* All of it from an open file: the window's if ahead, else request after
   request. *done says how far it came; 0 returned before the end: the file is
   shorter. */
static uint32_t read_through(const O2nRomfsSource *s, uint32_t file, bool ahead, uint64_t off,
                             uint64_t addr, uint64_t size, uint64_t *done) {
    for (*done = 0; *done < size;) {
        const uint64_t left = size - *done;
        if (ahead && window_read(s, file, off + *done, addr + *done, left)) {
            *done = size;
            break;
        }
        uint64_t got = 0;
        const uint32_t rc = source_read(s, off + *done, addr + *done, left, &got);
        if (rc || !got)
            return rc;
        *done += got;
    }
    return 0;
}

/* A file of any image. The window is one for all of them, and must tell an
   add-on's from the game's of the same number. */
static uint32_t file_read(const O2nRomfsSource *s, uint32_t slot, uint32_t entry, uint64_t off,
                          uint64_t addr, uint64_t size) {
    static uint8_t short_told;
    const uint32_t file = slot * O2N_ROMFS_PACK_MAX_ENTRIES + entry;
    uint64_t done;
    const uint32_t rc = read_through(s, file, true, off, addr, size, &done);
    if (rc) {
        O2N_ERR("romfs: IFile Read of file %u at 0x%lx (0x%lx bytes): 0x%x", entry, UL(off + done),
                UL(size - done), rc);
        return rc;
    }
    if (done >= size)
        return 0;
    if (first(&short_told))
        O2N_ERR("romfs: file %u ended at 0x%lx, before its size at boot", entry, UL(off + done));
    return O2N_FS_RC_OUT_OF_RANGE;
}

/* A file of the game, open all the time or for this read. */
static uint32_t game_file_read(uint32_t entry, uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRomfsSource *const s = &GAME.source[entry];
    if (!GAME.late || o2n_romfs_is_open(s))
        return file_read(s, 0, entry, off, addr, size);

    O2nRomfsLate *const late = &GAME.late[entry];
    __atomic_fetch_add(&late->readers, 1u, __ATOMIC_SEQ_CST);
    O2nRomfsSource now = {.own = {GAME.card.session,
                                  __atomic_load_n(&late->object, __ATOMIC_SEQ_CST)}};
    uint32_t rc = now.own.object ? 0u : late_open(entry, &now.own.object);
    if (rc == 0u) {
        __atomic_store_n(&late->recent, 1u, __ATOMIC_RELAXED);
        rc = file_read(&now, 0, entry, off, addr, size);
    }
    __atomic_fetch_sub(&late->readers, 1u, __ATOMIC_SEQ_CST);
    return rc;
}

/* A piece of the overlay's range k, which is at `at` in the pack. */
static uint32_t overlay_read(uint32_t entry, uint32_t k, uint64_t off, uint64_t at, uint64_t addr,
                             uint64_t size) {
    if (k < O2N_ROVL_MAX && first(&g_ovl.seen[k]))
        O2N_INFO("romfs: overlay range %u is in use: %s is read from %s at +0x%lx", k,
                 name_of(entry), O2N_ROVL_NAME, UL(off));
    uint64_t done;
    const uint32_t rc = read_through(&g_ovl.pack, 0, false, at, addr, size, &done);
    if (done < size) {
        O2N_ERR("romfs: %s: reading 0x%lx bytes at 0x%lx for %s: 0x%x, and 0 bytes came",
                O2N_ROVL_NAME, UL(size - done), UL(at + done), name_of(entry), rc);
        return rc ? rc : O2N_FS_RC_OUT_OF_RANGE;
    }
    __atomic_fetch_add(&g_ovl.bytes, size, __ATOMIC_RELAXED);
    return 0;
}

/* A stretch of a file of the game: what the overlay has of it from there. */
static uint32_t overlaid_read(uint32_t entry, uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRovl *const range = __atomic_load_n(&g_ovl.range, __ATOMIC_ACQUIRE);
    if (!range)
        return game_file_read(entry, off, addr, size);
    uint32_t rc = 0;
    for (uint64_t n; size && !rc; off += n, addr += n, size -= n) {
        uint64_t at;
        uint32_t k;
        n = o2n_rovl_piece(range, g_ovl.count, entry, off, size, &at, &k);
        rc = at == UINT64_MAX ? game_file_read(entry, off, addr, n)
                              : overlay_read(entry, k, off, at, addr, n);
    }
    return rc;
}

/* --- reads of an image -------------------------------------------------------------------- */

/* An add-on's; the game's own; the game's data, but read ahead of it, which
   leaves no trace in the counts and the log. */
typedef enum { FOR_ADD_ON, FOR_GAME, AHEAD_OF_GAME } Reader;

static void count_file(const O2nRomfsImage *img, const O2nRomfsSpan *s) {
    if (!GAME.note)
        return;
    const O2nRomfsFile *const f = &img->files[s->file];
    O2nRomfsNote *const n = &GAME.note[f->entry];
    __atomic_fetch_add(&n->reads, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&n->bytes, s->len, __ATOMIC_RELAXED);
    if (__atomic_exchange_n(&n->seen, 1u, __ATOMIC_RELAXED))
        return;
    O2N_INFO("romfs: first read of %s: 0x%lx bytes at +0x%lx of 0x%lx (file %u of %u read)",
             name_of(f->entry), UL(s->len), UL(s->file_off), UL(f->size),
             __atomic_add_fetch(&g_o2n_romfs.files_read, 1u, __ATOMIC_RELAXED), img->file_count);
}

/* What ends before off, for the log. */
static const char *name_before(const O2nRomfsImage *img, uint64_t off) {
    uint32_t files = 0; /* in the order of their offsets */
    while (files < img->file_count && img->files[files].offset < off)
        files++;
    return files ? name_of(img->files[files - 1u].entry) : "the header";
}

/* have: the bytes are there already, and are only counted. */
static uint32_t image_read(uint32_t slot, const O2nRomfsImage *img, Reader who, bool have,
                           const uint64_t start, uint64_t addr, const uint64_t size) {
    static uint32_t end_told, pad_told;
    uint32_t rc = 0;
    O2nRomfsSpan s;
    for (uint64_t done = 0; done < size && !rc; done += s.len, addr += s.len) {
        const uint64_t off = start + done;
        if (!o2n_romfs_span(img, off, size - done, &s)) {
            if (who == FOR_GAME && few(&end_told))
                O2N_ERR("romfs: the image is 0x%lx bytes long; a read of [0x%lx, +0x%lx) wants more",
                        UL(img->size), UL(start), UL(size));
            return O2N_FS_RC_OUT_OF_RANGE;
        }
        void *const to = (void *)(uintptr_t)addr;
        if (s.kind == O2N_ROMFS_SPAN_FILE) {
            const uint32_t entry = img->files[s.file].entry;
            if (who == FOR_GAME)
                count_file(img, &s);
            if (who == FOR_ADD_ON)
                rc = file_read(&g_slot[slot].files.source[entry], slot, entry, s.file_off, addr, s.len);
            else if (!have)
                rc = overlaid_read(entry, s.file_off, addr, s.len);
            continue;
        }
        if (!have && s.kind == O2N_ROMFS_SPAN_MEM)
            o2n_memcpy(to, s.mem, s.len);
        else if (!have)
            o2n_memset(to, 0, s.len);
        if (s.kind == O2N_ROMFS_SPAN_ZERO && who == FOR_GAME && off >= O2N_ROMFS_PARTITION &&
            few(&pad_told))
            O2N_INFO("romfs: a read of [0x%lx, +0x%lx) covers 0x%lx padding bytes at 0x%lx (after %s)",
                     UL(start), UL(size), UL(s.len), UL(off), name_before(img, off));
    }
    return rc;
}

static void note_recent(uint64_t off, uint64_t addr, uint64_t size) {
    const uint32_t n = __atomic_fetch_add(&g_recent.next, 1u, __ATOMIC_RELAXED);
    struct Recent *const r = &g_recent.read[n % RECENT];
    __atomic_store_n(&r->seq, 0u, __ATOMIC_RELAXED);
    r->size = size < UINT32_MAX ? (uint32_t)size : UINT32_MAX;
    r->off = off;
    r->addr = addr;
    __atomic_store_n(&r->seq, n + 1u, __ATOMIC_RELEASE);
}

static uint32_t game_read(const O2nRomfsImage *img, uint64_t off, uint64_t addr, uint64_t size) {
    const uint64_t from = armGetSystemTick();
    note_recent(off, addr, size);
    const bool have = o2n_start_reads_serve(off, addr, size);
    const uint32_t rc = image_read(0, img, FOR_GAME, have, off, addr, size);
    if (rc)
        return rc;
    const uint64_t took = armGetSystemTick() - from;
    __atomic_fetch_add(&g_o2n_romfs.ticks, took, __ATOMIC_RELAXED);
    uint64_t longest = __atomic_load_n(&g_o2n_romfs.longest, __ATOMIC_RELAXED);
    while (longest < took &&
           !__atomic_compare_exchange_n(&g_o2n_romfs.longest, &longest, took, true,
                                        __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {
    }
    __atomic_fetch_add(&g_o2n_romfs.reads, 1u, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_o2n_romfs.bytes, size, __ATOMIC_RELAXED);
    return 0;
}

/* The image in a slot; NULL: none is served there. */
static const O2nRomfsImage *image_of(uint32_t slot) {
    return slot < O2N_ARRAY_SIZE(g_slot) ? __atomic_load_n(&g_slot[slot].img, __ATOMIC_ACQUIRE)
                                         : NULL;
}

uint32_t o2n_romfs_io_read_slot(uint32_t slot, uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRomfsImage *const img = image_of(slot);
    if (!img)
        return O2N_FS_RC_OUT_OF_RANGE;
    return slot ? image_read(slot, img, FOR_ADD_ON, false, off, addr, size)
                : game_read(img, off, addr, size);
}

uint32_t o2n_romfs_io_read_ahead(uint64_t off, uint64_t addr, uint64_t size) {
    const O2nRomfsImage *const img = image_of(0);
    return img ? image_read(0, img, AHEAD_OF_GAME, false, off, addr, size)
               : O2N_FS_RC_OUT_OF_RANGE;
}

uint32_t o2n_romfs_io_probe(uint32_t entry, uint64_t off, void *to, size_t size) {
    return image_of(0) ? game_file_read(entry, off, (uintptr_t)to, size) : O2N_FS_RC_OUT_OF_RANGE;
}

/* --- set at boot ----------------------------------------------------------------------------- */

void o2n_romfs_io_serve(uint32_t slot, const O2nRomfsImage *img, const O2nRomfsFiles *files) {
    if (slot >= O2N_ARRAY_SIZE(g_slot))
        return;
    if (slot == 0u) {
        g_open.hand = 0;
        for (uint32_t place = 0; place < O2N_ROMFS_LATE_OPEN; place++)
            g_open.entry[place] = -1;
        __atomic_store_n(&g_o2n_romfs.files, img ? img->file_count : 0u, __ATOMIC_RELAXED);
    }
    g_slot[slot].files = *files;
    __atomic_store_n(&g_slot[slot].img, img, __ATOMIC_RELEASE);
}

void o2n_romfs_io_overlay(const O2nRovl *range, uint32_t count, O2nCardFile pack) {
    g_ovl.count = count < O2N_ROVL_MAX ? count : O2N_ROVL_MAX;
    g_ovl.pack.own = pack;
    __atomic_store_n(&g_ovl.range, range, __ATOMIC_RELEASE);
}

void o2n_romfs_io_set_read_ahead(bool on) {
    __atomic_store_n(&g_ahead.on, on, __ATOMIC_RELEASE);
}

/* Not with files opened late: those reads take a lock that a thread above the
   game's must not wait for. */
bool o2n_romfs_io_image(uint64_t *size, uint64_t *key) {
    const O2nRomfsImage *const img = image_of(0);
    if (!img || GAME.late)
        return false;
    const uint64_t prime = 0x100000001b3ull; /* FNV-1a, a word at a time */
    *key = O2N_FNV64_INIT;
    for (const O2nRomfsFile *f = img->files; f < img->files + img->file_count; f++)
        *key = ((*key ^ f->offset) * prime ^ f->size) * prime;
    *size = img->size;
    return true;
}

/* --- in the log --------------------------------------------------------------------------------------- */

static uint64_t count64(const uint64_t *at) {
    return __atomic_load_n(at, __ATOMIC_RELAXED);
}

static uint32_t count32(const uint32_t *at) {
    return __atomic_load_n(at, __ATOMIC_RELAXED);
}

void o2n_romfs_io_report(void) {
    const O2nRomfsImage *const img = image_of(0);
    if (!img || !GAME.note)
        return;
    O2N_INFO("romfs: %u of %u files read so far:", count32(&g_o2n_romfs.files_read),
             img->file_count);
    if (GAME.late)
        O2N_INFO("romfs: %u files opened at a read so far, %u closed for others, %u opens failed",
                 count32(&g_o2n_romfs.late_opens), count32(&g_o2n_romfs.late_closes),
                 count32(&g_open.failed));
    if (g_ovl.count)
        O2N_INFO("romfs: %lu KiB served from %s so far", UL(count64(&g_ovl.bytes) >> 10),
                 O2N_ROVL_NAME);
    for (const O2nRomfsFile *f = img->files; f < img->files + img->file_count; f++) {
        const O2nRomfsNote *const n = &GAME.note[f->entry];
        const uint64_t reads = count64(&n->reads);
        if (reads)
            O2N_INFO("romfs:   %s: %lu reads, %lu KiB of %lu KiB", name_of(f->entry), UL(reads),
                     UL(count64(&n->bytes) >> 10), UL(f->size >> 10));
    }
}

/* Read number n + 1, if the ring still has it, whole. */
static bool recent_get(uint32_t n, struct Recent *r) {
    const struct Recent *const at = &g_recent.read[n % RECENT];
    if (__atomic_load_n(&at->seq, __ATOMIC_ACQUIRE) != n + 1u)
        return false;
    *r = *at;
    return r->seq == n + 1u;
}

static void log_recent(const O2nRomfsImage *img, const char *why, uint32_t ago, const struct Recent *r) {
    const unsigned long to = r->addr, end = r->addr + r->size;
    O2nRomfsSpan s = {.kind = -1};
    o2n_romfs_span(img, r->off, r->size + !r->size, &s);
    if (s.kind == O2N_ROMFS_SPAN_FILE)
        O2N_INFO("romfs: %s read %u reads ago: 0x%x bytes of %s at +0x%lx into 0x%lx..0x%lx", why,
                 ago, r->size, name_of(img->files[s.file].entry), UL(s.file_off), to, end);
    else
        O2N_INFO("romfs: %s read %u reads ago: 0x%x bytes at image 0x%lx (not file data) into 0x%lx..0x%lx",
                 why, ago, r->size, UL(r->off), to, end);
}

#define WRITERS_SHOWN 24u
#define LATEST_SHOWN 8u

void o2n_romfs_io_log_writers(uint64_t lo, uint64_t hi) {
    const O2nRomfsImage *const img = image_of(0);
    if (!img)
        return;
    const uint32_t next = __atomic_load_n(&g_recent.next, __ATOMIC_ACQUIRE);
    const uint32_t have = next < RECENT ? next : RECENT;
    struct Recent r;
    uint32_t shown = 0;
    for (uint32_t ago = 1; ago <= have && shown < WRITERS_SHOWN; ago++) {
        if (recent_get(next - ago, &r) && r.addr < hi && lo < r.addr + r.size) {
            log_recent(img, "nearby", ago, &r);
            shown++;
        }
    }
    O2N_INFO("romfs: %u of the last %u reads wrote into 0x%lx..0x%lx", shown, have, UL(lo), UL(hi));
    for (uint32_t ago = 1; ago <= have && ago <= LATEST_SHOWN; ago++) {
        if (recent_get(next - ago, &r))
            log_recent(img, "latest", ago, &r);
    }
}
