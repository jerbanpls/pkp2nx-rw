/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- draw dump (diagnostic) ---------------------------------------------------------
 *
 * Writes all that is replayed in N presents to logs/draw-dump.bin, whatever
 * the diagnostics setting is: each record as a line of text (cap_format),
 * and for each draw its indices, the vertices in its range from every vertex
 * buffer, and the buffers of its vertex and fragment stages; for each
 * texture bind the texture's and the sampler's descriptor. It is for a
 * glitch that is there for a frame or two in hundreds, where one needs the
 * numbers of that frame; the frame capture has a fixed frame and only the
 * first words of a buffer.
 *
 * A file starts it, O2N_DRAWDUMP_NAME in the game's folder or, as with
 * older titles, O2N_DRAWDUMP_FILE. It is deleted then, so that the next
 * start does not write over the dump. It says when:
 *   "after M frames N"       from present M on
 *   "on kept frames N"       at the first draw into a texture the game had
 *                            finalized (o2n/texkeep.h)
 *   "on shader K frames N"   at the first draw with the shader key K (16 hex
 *                            digits) in its vertex or fragment stage
 *   "on size WxH frames N"   at the first write into a texture of that size:
 *                            a pass, a clear, a copy or an image bind
 *   "on sticks frames N"     once both sticks of a controller are pressed in
 *                            (looked at in each present), for a player who
 *                            sees the picture
 * The last four may have " after M" at the end: not before present M. The
 * draw_dump_sticks setting is "on sticks" without a file.
 *
 * The file: "O2NDRAW1", then entries {u32 tag, u32 bytes behind these two, a
 * multiple of 4}:
 *   1 a record     {u32 queue, u32 op, u64 present, u64 record, text}
 *   2 memory       {u32 kind, u32 stage or slot, u64 GPU address, u32 bytes,
 *                  u32 stride, i32 first vertex, u32 queue, the bytes}
 *   3 a present    {u64 n}
 *   4 a texture    {u32 slot, width, rows here, height, NVN format, block
 *                  width, block height, bytes per block, first width, first
 *                  height (o2n_nvn_abi full_w: made smaller in place), flags,
 *                  0, u64 GPU address, the rows without gaps}
 * Kinds of memory: DD_MEM_*. Flags of a texture: DD_TEX_*.
 *
 * The textures come last, when the queues are idle: the first level of those
 * the draws read in the fragment stage or drew into. One that was drawn once
 * and is read for many frames still has what its readers saw. */
enum { DD_TAG_REC = 1, DD_TAG_MEM, DD_TAG_PRESENT, DD_TAG_TEX }; /* in the file, as all here */
enum {
    DD_MEM_INDEX = 1, DD_MEM_VERTEX, DD_MEM_UBO,
    DD_MEM_SAMPLER,        /* a sampler descriptor */
    DD_MEM_UBO_UPDATE = 5, /* bytes written by a record, at buffer + offset */
    DD_MEM_SSBO = 6,
    DD_MEM_INDIRECT = 7,
    DD_MEM_TEXTURE = 8,   /* a texture descriptor, as the GPU reads it */
    DD_MEM_SAME = 0x100, /* flag: without the bytes, as they are those of the last entry
                            with this address and size */
};
enum {
    DD_TEX_FINI = 1,   /* finalized */
    DD_TEX_GONE = 2,   /* not there any more, or another one */
    DD_TEX_FAILED = 4, /* could not be read */
    DD_TEX_FULL = 8,   /* DD_TEX_TOTAL was used up */
};

#define DD_BUF (2u << 20) /* one write to the card; the game waits for each */
#define DD_FILE_MAX (512ull << 20)
#define DD_IDX_MAX (64u << 10) /* of a draw's indices, */
#define DD_VB_MAX (256u << 10) /* of its vertices in one buffer, */
#define DD_UBO_MAX (64u << 10) /* of one uniform or storage buffer */
#define DD_TEX_MAX 512u
#define DD_TEX_BYTES (8u << 20)    /* of a texture, */
#define DD_TEX_TOTAL (48ull << 20) /* of all */
#define DD_TEX_SMALL (1u << 20)    /* up to this they come first */
/* No present may take longer, or the dump ends: with much CPU-uncached
   memory to read it can, and the game's present gives up after 20 s. */
#define DD_PRESENT_TICKS (8ull * 19200 * 1000)
#define DD_STICKS_FRAMES 2u /* N of the draw_dump_sticks setting */

typedef struct {
    uint32_t queue, op;
    uint64_t present, record;
} DdRec;

typedef struct {
    uint32_t kind;     /* DD_MEM_* */
    uint32_t slot;
    uint64_t addr;     /* the GPU's */
    uint32_t size;
    uint32_t stride;
    int32_t first;     /* the first vertex */
    uint32_t queue;    /* from 1 */
} DdMem;

/* What was last written for an address. */
#define DD_SEEN 4096u /* a power of two */
typedef struct {
    uint64_t addr, size, hash, present;
} DdSeen;

typedef struct {
    uint32_t slot, w, h, fmt;
    uint64_t gpu;
    uint64_t last; /* its last use, by g_dd.tex_seq */
    bool big;      /* over DD_TEX_SMALL */
} DdTex;

/* What led to the event a dump waits for, such as the writes into a texture
   whose first reader starts it: the lines of the last DD_RING records that are
   REC_WRITES. */
#define DD_RING_TEXT 152u /* a line, cut to this */
#define DD_RING 2048u     /* lines */
typedef struct {
    DdRec rec;
    char text[DD_RING_TEXT];
} DdRing;

enum { DD_NEW, DD_ARMED, DD_RUNS, DD_OFF };
enum { DD_AT_PRESENT, DD_ON_KEPT, DD_ON_SHADER, DD_ON_SIZE, DD_ON_STICKS };
static struct {
    uint8_t state; /* DD_NEW: the file was not looked for yet */
    uint8_t trig;
    /* The request. */
    uint64_t from, frames; /* from: DD_AT_PRESENT, and later the first present */
    uint64_t key;
    uint32_t w, h;
    uint64_t not_before;
    /* Written before the start. */
    DdRing *ring;
    uint32_t ring_n;   /* so many so far */
    uint8_t pad_told;  /* DD_ON_STICKS: 1 the controllers can be read, 2 they cannot */
    /* Kept from the arming on: what is bound to each queue's vertex buffer
       slots. */
    struct {
        uint64_t addr, size;
        uint32_t stride, divisor;
    } vb[NVN_MAX_QUEUES][16];
    /* The dump. */
    FILE *f;
    bool failed;
    uint8_t *buf;
    uint32_t used;     /* bytes in buf */
    uint8_t *ibuf;     /* a draw's indices */
    DdSeen *seen;
    uint64_t to;       /* the last present */
    uint64_t t0;       /* tick of the last present */
    uint64_t bytes, recs, draws;
    DdTex tex[DD_TEX_MAX];
    uint32_t ntex;
    uint64_t tex_seq;
} g_dd;

static char g_dd_request[O2N_PATH_MAX + 32]; /* the file, "" for the setting */

/* The record extras follow the state above. */
static void dd_rx_update(void)
{
    const bool armed = g_dd.state == DD_ARMED, runs = g_dd.state == DD_RUNS;
    const bool watch = armed && (g_dd.ring || g_dd.trig == DD_ON_SHADER || g_dd.trig == DD_ON_SIZE);
    rx_set(RX_DD_VB, armed || runs);
    rx_set(RX_DD, runs || watch);
}

static void dd_flush(void)
{
    const uint32_t n = g_dd.used;
    g_dd.used = 0;
    if (!n || g_dd.failed) {
        return;
    }
    if (fwrite(g_dd.buf, n, 1, g_dd.f) == 1 && fflush(g_dd.f) == 0) {
        fsync(fileno(g_dd.f)); /* it stays if the game crashes later */
    } else {
        O2N_ERR("NVN draw dump: the card did not take a part of it; the dump ends here");
        g_dd.failed = true;
    }
}

/* Appends n bytes at p to the file, through the buffer. */
static void dd_put(const void *p, uint32_t n)
{
    for (const uint8_t *s = p; n && !g_dd.failed;) {
        const uint32_t room = DD_BUF - g_dd.used, part = n < room ? n : room;
        memcpy(g_dd.buf + g_dd.used, s, part);
        s += part;
        n -= part;
        g_dd.used += part;
        if (part == room) {
            dd_flush();
        }
    }
}

/* An entry of a header and n bytes of data. */
static void dd_entry(uint32_t tag, const void *hdr, uint32_t hdr_size, const void *data, uint32_t n)
{
    static const uint8_t zero[4];
    const uint32_t len = (hdr_size + n + 3) & ~3u;
    dd_put((const uint32_t[2]){tag, len}, 8);
    dd_put(hdr, hdr_size);
    dd_put(data, n);
    dd_put(zero, len - hdr_size - n);
    g_dd.bytes += 8 + len;
}

static void dd_text(const DdRec *rec, const char *text)
{
    dd_entry(DD_TAG_REC, rec, sizeof(*rec), text, (uint32_t)strlen(text));
}

static DdRec dd_rec(const NvnQueueHost *q, uint32_t op)
{
    return (DdRec){queue_index(q) + 1, op, g_presents_seen, q->records};
}

/* Whether the dump has these bytes of this address already. Memory is looked
   at once a present, as the CPU seldom writes between draws and reads from
   CPU-uncached memory are slow; so the hash also goes by 8 bytes. */
static bool dd_known(uint64_t addr, const uint8_t *p, uint32_t size)
{
    DdSeen *s = &g_dd.seen[((addr >> 4) ^ (addr >> 20) ^ size) & (DD_SEEN - 1)];
    const bool there = s->addr == addr && s->size == size;
    if (there && s->present == g_presents_seen) {
        return true;
    }
    uint64_t hash = 0xcbf29ce484222325ull; /* FNV-1a */
    uint32_t at = 0;
    for (uint64_t w; at + 8 <= size; at += 8) {
        memcpy(&w, p + at, 8);
        hash = (hash ^ w) * 0x100000001b3ull;
    }
    for (; at < size; at++) {
        hash = (hash ^ p[at]) * 0x100000001b3ull;
    }
    const bool same = there && s->hash == hash;
    *s = (DdSeen){addr, size, hash, g_presents_seen};
    return same;
}

/* Writes the size bytes at a GPU address, which the CPU has at p. NULL: it
   cannot read them, and the entry says 0 bytes. */
static void dd_mem_at(const NvnQueueHost *q, uint32_t kind, uint32_t slot, uint64_t addr,
                      const void *p, uint32_t size, uint32_t stride, int32_t first)
{
    size = p ? size : 0;
    DdMem m = {kind, slot, addr, size, stride, first, queue_index(q) + 1};
    if (size >= 64 && dd_known(addr, p, size)) {
        m.kind |= DD_MEM_SAME;
        size = 0;
    }
    dd_entry(DD_TAG_MEM, &m, sizeof(m), p, size);
}

static void dd_mem(const NvnQueueHost *q, uint32_t kind, uint32_t slot, uint64_t addr,
                   uint32_t size, uint32_t stride, int32_t first)
{
    dd_mem_at(q, kind, slot, addr, addr && size ? cap_cpu(addr, size) : NULL, size, stride, first);
}

/* A draw reads or writes this texture, which is to be read at the end. The
   one used longest ago makes room. */
static void dd_tex_add(uint32_t slot)
{
    const NvnTexHost *const h = slot ? nvn_tex_host(slot) : NULL;
    const bool image = h && h->ok && !h->buffer;
    if (!image) {
        return;
    }
    const uint64_t now = ++g_dd.tex_seq;
    DdTex *old = g_dd.tex;
    for (DdTex *t = g_dd.tex; t < g_dd.tex + g_dd.ntex; t++) {
        if (t->slot == slot && t->w == h->width && t->h == h->height && t->fmt == h->format) {
            t->last = now;
            return;
        }
        old = t->last < old->last ? t : old;
    }
    if (g_dd.ntex < DD_TEX_MAX) {
        old = &g_dd.tex[g_dd.ntex++];
    }
    *old = (DdTex){.slot = slot, .w = h->width, .h = h->height, .fmt = h->format, .gpu = h->gpu,
                   .last = now};
}

static uint32_t texels(uint32_t slot, bool read, const NvnView *view, const NvnCopyRegion *rg,
                       const void *src, void *dst, uint64_t raw_src, uint64_t raw_len, void *raw);

/* The entry of a texture. */
typedef struct {
    uint32_t slot, w, rows, h, fmt, bw, bh, bpb, full_w, full_h, flags, zero;
    uint64_t gpu;
} DdTexHdr;

/* The block size of its format in a DdTexHdr; bpb 0: not known. */
static void dd_tex_block(DdTexHdr *hd, const O2nNvnFormat *f)
{
    hd->bw = hd->bh = 1;
    hd->bpb = f ? o2n_dk_format_block(f->image, &hd->bw, &hd->bh) : 0;
}

/* Writes one texture's first level, as much of it as fits DD_TEX_BYTES and
   *left. True: it was read. */
static bool dd_texture(const DdTex *t, uint8_t *buf, uint64_t *left)
{
    const NvnTexHost *h = nvn_tex_host(t->slot);
    const O2nNvnFormat *f = o2n_nvn_format(t->fmt);
    DdTexHdr hd = {.slot = t->slot, .w = t->w, .h = t->h, .fmt = t->fmt, .gpu = t->gpu};
    dd_tex_block(&hd, f);
    const uint64_t row = (uint64_t)((t->w + hd.bw - 1) / hd.bw) * hd.bpb;
    uint64_t total = 0;
    bool can = false;
    if (h && h->ok && h->width == t->w && h->height == t->h && h->format == t->fmt &&
        h->gpu == t->gpu) {
        hd.full_w = h->full_w;
        hd.full_h = h->full_h;
        hd.flags = h->fini ? DD_TEX_FINI : 0;
        /* A copy from depth, a multisampled or a 3D texture to a buffer can
           fault. */
        can = buf && row && !(f->flags & O2N_FMT_DEPTH) && h->samples <= 1 &&
              h->target != NVN_TARGET_3D;
    } else {
        hd.flags = DD_TEX_GONE;
    }
    if (can && *left < row) {
        hd.flags |= DD_TEX_FULL;
    } else if (can) {
        const uint64_t cap = (*left < DD_TEX_BYTES ? *left : DD_TEX_BYTES) / row;
        const uint64_t all = (t->h + hd.bh - 1) / hd.bh, blocks = cap < all ? cap : all;
        const uint64_t rows = blocks * hd.bh < t->h ? blocks * hd.bh : t->h;
        const NvnCopyRegion r = {0, 0, 0, (int32_t)t->w, (int32_t)rows, 1};
        if (blocks && texels(t->slot, true, NULL, &r, NULL, buf, 0, 0, NULL) == 0) {
            hd.rows = (uint32_t)rows;
            total = blocks * row;
            *left -= total;
        } else {
            hd.flags |= DD_TEX_FAILED;
        }
    }
    dd_entry(DD_TAG_TEX, &hd, sizeof(hd), buf, (uint32_t)total);
    return total != 0;
}

/* Small textures first, or a few targets of a frame's size would take all of
   DD_TEX_TOTAL from an effect's noise or mask. Then the last used first: the
   interface is drawn last, and is what a viewer saw. */
static int dd_tex_order(const void *a, const void *b)
{
    const DdTex *x = a, *y = b;
    if (x->big != y->big) {
        return x->big ? 1 : -1;
    }
    return x->last > y->last ? -1 : x->last < y->last;
}

/* The bytes of the first level of a texture that draws read. */
static uint64_t dd_tex_size(const DdTex *t)
{
    DdTexHdr hd;
    dd_tex_block(&hd, o2n_nvn_format(t->fmt));
    const uint64_t across = (t->w + hd.bw - 1) / hd.bw, down = (t->h + hd.bh - 1) / hd.bh;
    return across * down * hd.bpb;
}

static void dd_texels(void)
{
    const uint32_t n = g_dd.ntex;
    if (!n || g_dd.failed) {
        return;
    }
    for (const NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q); /* what they drew is in the textures then */
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        g_dd.tex[i].big = dd_tex_size(&g_dd.tex[i]) > DD_TEX_SMALL;
    }
    qsort(g_dd.tex, n, sizeof(g_dd.tex[0]), dd_tex_order);
    uint32_t read = 0;
    uint64_t left = DD_TEX_TOTAL;
    uint8_t *const room = malloc(DD_TEX_BYTES);
    for (const DdTex *t = g_dd.tex; t < g_dd.tex + n; t++) {
        read += dd_texture(t, room, &left) ? 1 : 0;
    }
    free(room);
    O2N_INFO("NVN draw dump: it has the contents of %u textures, of %u that its draws read",
             read, n);
}

/* No dump any more: the memory for it goes back. */
static void dd_off(void)
{
    void *const mem[] = {g_dd.buf, g_dd.ibuf, g_dd.seen, g_dd.ring};
    g_dd.state = DD_OFF;
    g_dd.f = NULL;
    g_dd.buf = NULL;
    g_dd.ibuf = NULL;
    g_dd.seen = NULL;
    g_dd.ring = NULL;
    dd_rx_update(); /* the replay leaves the records alone from here on */
    for (uint32_t i = 0; i < sizeof(mem) / sizeof(mem[0]); i++) {
        free(mem[i]);
    }
}

static void dd_close(void)
{
    dd_flush(); /* the records are safe, whatever reading the textures does */
    dd_texels();
    dd_flush();
    const bool closed = fclose(g_dd.f) == 0;
    dd_off();
    char path[O2N_PATH_MAX];
    o2n_log_path(path, sizeof(path), "draw-dump.bin");
    O2N_INFO("NVN draw dump: %s %lu records with %lu draws, %lu KiB, from present %lu to %lu, in "
             "%s",
             closed && !g_dd.failed ? "wrote" : "could not write all of", LU(g_dd.recs),
             LU(g_dd.draws), LU(g_dd.bytes >> 10), LU(g_dd.from), LU(g_dd.to), path);
}

/* Writes what the ring kept of the time before the dump, oldest first, and
   drops it. Returns how many entries. */
static uint32_t dd_ring_write(void)
{
    const uint32_t end = g_dd.ring_n;
    uint32_t n = 0;
    if (g_dd.ring) {
        n = end < DD_RING ? end : DD_RING;
    }
    for (uint32_t left = n; left; left--) {
        const DdRing *const e = &g_dd.ring[(end - left) % DD_RING];
        char line[DD_RING_TEXT + 16];
        o2n_snprintf(line, sizeof(line), "before start: %s", e->text);
        dd_text(&e->rec, line);
    }
    return n;
}

/* Starts the dump, at present n. */
static void dd_start(uint64_t n)
{
    g_dd.ibuf = malloc(DD_IDX_MAX);
    g_dd.buf = malloc(DD_BUF);
    g_dd.seen = calloc(DD_SEEN, sizeof(*g_dd.seen));
    const bool memory = g_dd.ibuf && g_dd.buf && g_dd.seen;
    g_dd.f = memory ? log_fopen("draw-dump.bin", "wb") : NULL;
    if (!g_dd.f) {
        O2N_ERR("NVN draw dump: left out: it got no memory, or no file");
        dd_off();
        return;
    }
    if (g_dd_request[0]) { /* a request is good for one dump */
        remove(g_dd_request);
    }
    /* The frames count from the present that was asked for. */
    const uint64_t first = g_dd.trig == DD_AT_PRESENT ? g_dd.from : n;
    g_dd.from = n;
    g_dd.to = first + g_dd.frames;
    g_dd.t0 = armGetSystemTick();
    g_dd.state = DD_RUNS;
    dd_put("O2NDRAW1", 8);
    const uint32_t before = dd_ring_write();
    dd_rx_update(); /* it looks at the ring too */
    free(g_dd.ring);
    g_dd.ring = NULL;
    O2N_INFO("NVN draw dump: runs from present %lu on; before it stand %u writes and program "
             "binds from earlier",
             LU(n), before);
}

/* Whether the dump waits for an event of this kind, which counts by now. */
static bool dd_waits(uint32_t trig)
{
    return g_dd.state == DD_ARMED && g_dd.trig == trig && g_presents_seen >= g_dd.not_before;
}

/* target_view: the game draws into a texture it has finalized. Before the
   first present that is the self-test. */
static void dd_kept(uint32_t slot, const NvnTexHost *h)
{
    const bool wanted = g_presents_seen && dd_waits(DD_ON_KEPT);
    if (!wanted) {
        return;
    }
    O2N_INFO("NVN draw dump: texture %u (%ux%u, NVN format 0x%x) is drawn into after the game "
             "finalized it",
             slot, h->width, h->height, h->format);
    dd_start(g_presents_seen);
}

/* The newest entry of a controller kind's ring, by its sampling number: *n.
   NULL: none has been written. */
static const HidNpadCommonStateAtomicStorage *dd_newest(const HidNpadCommonLifo *l, uint64_t *n)
{
    const HidNpadCommonStateAtomicStorage *found = NULL;
    *n = 0;
    for (const HidNpadCommonStateAtomicStorage *e = l->storage; e < l->storage + 17; e++) {
        const uint64_t k = __atomic_load_n(&e->sampling_number, __ATOMIC_ACQUIRE);
        if (k && k >= *n) {
            *n = k;
            found = e;
        }
    }
    return found;
}

/* Whether all of `buttons` are down on one kind of controller: 1 or 0 (none
   are on one that is not connected). -1: it has no state, or the newest one
   was written again while it was read (its number is another then). */
static int dd_down(const HidNpadCommonLifo *l, uint64_t buttons)
{
    uint64_t n;
    const HidNpadCommonStateAtomicStorage *const e = dd_newest(l, &n);
    if (!e) {
        return -1;
    }
    const uint64_t now = __atomic_load_n(&e->state.buttons, __ATOMIC_ACQUIRE);
    const uint32_t attr = __atomic_load_n(&e->state.attributes, __ATOMIC_ACQUIRE);
    if (__atomic_load_n(&e->sampling_number, __ATOMIC_ACQUIRE) != n) {
        return -1;
    }
    return (attr & HidNpadAttribute_IsConnected) && (now & buttons) == buttons;
}

/* Whether a controller (players 1 to 8 and handheld; Pro Controller, handheld,
   two Joy-Con) has both sticks pressed in: 1 or 0, or -1 if none can be read.
   From the game's HID shared memory, laid out as libnx's HidSharedMemory. */
static int dd_sticks_in(void)
{
    enum { PADS = 9, KINDS = 3 };
    _Static_assert(sizeof(HidSharedMemory) == O2N_HID_SHMEM_SIZE, "HID shared memory size");
    const uintptr_t at = (uintptr_t)__atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_ACQUIRE);
    if (!at) {
        return -1;
    }
    const HidNpadSharedMemoryEntry *const pads = ((const HidSharedMemory *)at)->npad.entries;
    int best = -1;
    for (uint32_t i = 0; i < PADS * KINDS && best < 1; i++) {
        const HidNpadInternalState *const pad = &pads[i / KINDS].internal_state;
        const HidNpadCommonLifo *const kind[KINDS] = {&pad->full_key_lifo, &pad->handheld_lifo,
                                                      &pad->joy_dual_lifo};
        const int down = dd_down(kind[i % KINDS], HidNpadButton_StickL | HidNpadButton_StickR);
        best = down > best ? down : best;
    }
    return best;
}

/* What a request file asks for. */
typedef struct {
    int trig; /* DD_AT_PRESENT..., -1: it has none of the forms */
    unsigned long from, frames, w, h, not_before;
    unsigned long long key;
} DdAsk;

static DdAsk dd_ask(const char *text)
{
    DdAsk a = {.trig = -1};
    /* Each form has a word of its own, so at most one fits. */
    if (sscanf(text, " after %lu frames %lu", &a.from, &a.frames) == 2) {
        a.trig = DD_AT_PRESENT;
    } else if (sscanf(text, " on kept frames %lu", &a.frames) == 1) {
        a.trig = DD_ON_KEPT;
    } else if (sscanf(text, " on sticks frames %lu", &a.frames) == 1) {
        a.trig = DD_ON_STICKS;
    } else if (sscanf(text, " on shader %llx frames %lu", &a.key, &a.frames) == 2) {
        a.trig = a.key ? DD_ON_SHADER : -1;
    } else if (sscanf(text, " on size %lux%lu frames %lu", &a.w, &a.h, &a.frames) == 3) {
        a.trig = a.w && a.h ? DD_ON_SIZE : -1;
    }
    if (!a.frames) {
        a.trig = -1;
    }
    /* For a size or a shader the game also uses earlier, as in its loads. */
    const char *late = a.trig > DD_AT_PRESENT ? strstr(text, " after ") : NULL;
    if (late && sscanf(late, " after %lu", &a.not_before) != 1) {
        a.not_before = 0;
    }
    return a;
}

/* Reads a request into g_dd. False: it is none. */
static bool dd_parse(const char *text)
{
    const DdAsk a = dd_ask(text);
    switch (a.trig) {
    case DD_AT_PRESENT:
        O2N_INFO("NVN draw dump: will write presents %lu to %lu", a.from, a.from + a.frames);
        break;
    case DD_ON_KEPT:
        O2N_INFO("NVN draw dump: waits until the game draws into a texture that it had finalized, "
                 "and then takes %lu presents",
                 a.frames);
        break;
    case DD_ON_SHADER:
        O2N_INFO("NVN draw dump: waits until shader %016llx is drawn with, and then takes %lu "
                 "presents",
                 a.key, a.frames);
        break;
    case DD_ON_SIZE:
        O2N_INFO("NVN draw dump: waits for the first write into a texture of %lux%lu, then takes "
                 "%lu presents",
                 a.w, a.h, a.frames);
        break;
    case DD_ON_STICKS:
        O2N_INFO("NVN draw dump: waits for both sticks to be clicked together, and then takes %lu "
                 "presents",
                 a.frames);
        break;
    default:
        O2N_ERR("NVN draw dump: no dump: %s has none of the forms \"after M frames N\", \"on kept "
                "frames N\", \"on shader <16 hex digits> frames N\", \"on size WxH frames N\", "
                "\"on sticks frames N\" (all but the first may end in \"after M\")",
                g_dd_request);
        return false;
    }
    if (a.not_before) {
        O2N_INFO("NVN draw dump: before present %lu the trigger is ignored", a.not_before);
    }
    g_dd.trig = (uint8_t)a.trig;
    g_dd.from = a.from;
    g_dd.frames = a.frames;
    g_dd.key = a.key;
    g_dd.w = (uint32_t)a.w;
    g_dd.h = (uint32_t)a.h;
    g_dd.not_before = a.not_before;
    return true;
}

/* At the first present: looks for a request. */
static void dd_arm(void)
{
    g_dd.state = DD_OFF;
    snprintf(g_dd_request, sizeof(g_dd_request), "%s/%s", g_game_dir, O2N_DRAWDUMP_NAME);
    FILE *f = g_game_dir[0] ? fopen(g_dd_request, "r") : NULL;
    if (!f) {
        snprintf(g_dd_request, sizeof(g_dd_request), "%s", O2N_DRAWDUMP_FILE);
        f = fopen(g_dd_request, "r");
    }
    if (f) {
        char text[96];
        text[fread(text, 1, sizeof(text) - 1, f)] = 0;
        fclose(f);
        if (!dd_parse(text)) {
            return;
        }
        /* Not for the sticks: what the player sees was drawn long before, and
           each write until then would cost the time to write its line. */
        if (g_dd.trig != DD_AT_PRESENT && g_dd.trig != DD_ON_STICKS) {
            g_dd.ring = calloc(DD_RING, sizeof(*g_dd.ring)); /* NULL: without */
        }
    } else {
        g_dd_request[0] = 0;
        if (!g_o2n_gfx.draw_dump_sticks) {
            return;
        }
        g_dd.trig = DD_ON_STICKS;
        g_dd.frames = DD_STICKS_FRAMES;
        O2N_INFO("NVN draw dump: draw_dump_sticks is on: clicking both sticks together dumps the "
                 "%u presents after it",
                 DD_STICKS_FRAMES);
    }
    g_dd.state = DD_ARMED;
}

/* DD_ON_STICKS, at present n. */
static void dd_sticks(uint64_t n)
{
    const int in = dd_sticks_in();
    if (in >= 0 && g_dd.pad_told != 1) {
        g_dd.pad_told = 1;
        O2N_INFO("NVN draw dump: watches the controllers since present %lu", LU(n));
    } else if (in < 0 && !g_dd.pad_told && n >= 600) {
        O2N_ERR("NVN draw dump: the sticks cannot start it: at present %lu the game's HID shared "
                "memory (%s) still has no controller state that can be read",
                LU(n), g_o2n_hid_shmem ? "mapped" : "not mapped");
        g_dd.pad_told = 2;
    }
    if (in > 0) {
        O2N_INFO("NVN draw dump: present %lu: both sticks were clicked", LU(n));
        dd_start(n);
    }
}

/* At each present of the game, its n-th. */
static void dd_present(uint64_t n)
{
    g_dd.t0 = armGetSystemTick();
    if (g_dd.state == DD_NEW) {
        dd_arm();
    }
    if (g_dd.state == DD_ARMED) {
        if (g_dd.trig == DD_AT_PRESENT && n >= g_dd.from) {
            dd_start(n);
        } else if (g_dd.trig == DD_ON_STICKS && n >= g_dd.not_before) {
            dd_sticks(n);
        }
    }
    if (g_dd.state == DD_RUNS) {
        dd_entry(DD_TAG_PRESENT, &n, sizeof(n), NULL, 0);
        if (g_dd.failed || n >= g_dd.to || g_dd.bytes >= DD_FILE_MAX) {
            dd_close();
        }
    }
    dd_rx_update();
}

/* What a record is to the diagnostics. */
enum {
    REC_WRITES = 1, /* it writes memory, or chooses what writes it */
    REC_DRAWS = 2,
    REC_LOOKS = 4,  /* it only changes how later draws look or where in their targets they
                       reach: no matter for what memory they write */
};
static const uint8_t k_rec_is[OP_COUNT] = {
    [OP_PROGRAM] = REC_WRITES,        [OP_IMAGE] = REC_WRITES,
    [OP_RENDER_TARGETS] = REC_WRITES, [OP_RESOLVE] = REC_WRITES,
    [OP_CLEAR_COLOR] = REC_WRITES,    [OP_CLEAR_DS] = REC_WRITES,
    [OP_CLEAR_TEX] = REC_WRITES,      [OP_CLEAR_BUF] = REC_WRITES,
    [OP_COPY_BUF] = REC_WRITES,       [OP_COPY_B2T] = REC_WRITES,
    [OP_COPY_T2B] = REC_WRITES,       [OP_COPY_T2T] = REC_WRITES,
    [OP_DISPATCH] = REC_WRITES,       [OP_DISPATCH_INDIRECT] = REC_WRITES,

    [OP_DRAW] = REC_DRAWS,            [OP_DRAW_IDX] = REC_DRAWS,
    [OP_DRAW_INDIRECT] = REC_DRAWS,   [OP_DRAW_IDX_INDIRECT] = REC_DRAWS,
    [OP_MULTI_DRAW_COUNT] = REC_DRAWS,

    [OP_STATE] = REC_LOOKS,           [OP_MULTISAMPLE] = REC_LOOKS,
    [OP_BLEND] = REC_LOOKS,           [OP_COLOR] = REC_LOOKS,
    [OP_CHMASK] = REC_LOOKS,          [OP_DEPTH_STENCIL] = REC_LOOKS,
    [OP_STENCIL] = REC_LOOKS,         [OP_DEPTH_BOUNDS] = REC_LOOKS,
    [OP_DEPTH_RANGES] = REC_LOOKS,    [OP_SCISSORS] = REC_LOOKS,
    [OP_POLYGON] = REC_LOOKS,         [OP_POLY_OFFSET] = REC_LOOKS,
    [OP_PRIM_RESTART] = REC_LOOKS,    [OP_PATCH_SIZE] = REC_LOOKS,
    [OP_SAMP_POOL] = REC_LOOKS,       [OP_SEP_SAMPLER] = REC_LOOKS,
};

static bool rec_is(uint32_t op, uint32_t what)
{
    return op < OP_COUNT && (k_rec_is[op] & what);
}

/* DD_ON_SIZE: whether the texture has the size. */
static bool dd_size_is(uint32_t slot)
{
    const NvnTexHost *h = slot ? nvn_tex_host(slot) : NULL;
    return h && h->width == g_dd.w && h->height == g_dd.h;
}

/* And whether the record writes into one that has. */
static bool dd_writes_size(uint32_t op, const void *pl)
{
    uint32_t slot = 0; /* what a copy or clear writes */
    switch (op) {
    case OP_COPY_B2T:
        slot = ((const RecCopyB2T *)pl)->dst.tex;
        break;
    case OP_COPY_T2T:
        slot = ((const RecCopyT2T *)pl)->dst.tex;
        break;
    case OP_CLEAR_TEX:
        slot = ((const RecClearTex *)pl)->dst.tex;
        break;
    case OP_IMAGE: {
        const NvnRegEntry *e = handle_reg(op, ((const RecHandle *)pl)->handle);
        slot = e ? e->slot : 0;
        break;
    }
    case OP_RENDER_TARGETS: {
        const RecRenderTargets *r = pl;
        bool any = dd_size_is(r->depth.tex);
        for (uint32_t i = 0; !any && i < r->ncolor && i < 8; i++) {
            any = dd_size_is(r->color[i].tex);
        }
        return any;
    }
    }
    return dd_size_is(slot); /* 0: none */
}

/* Whether a loaded program has a shader of that key. */
static bool prog_has_key(uint32_t slot, uint64_t key)
{
    const NvnProgHost *p = nvn_prog_host(slot);
    if (!p || p->state != 1) {
        return false;
    }
    uint32_t i = 0;
    while (i < p->n && !(p->sh[i] && p->sh[i]->key == key)) {
        i++;
    }
    return i < p->n;
}

/* DD_ON_SHADER: whether the vertex or the fragment program has the key. */
static bool dd_shader_bound(const NvnReplayState *rs)
{
    return prog_has_key(rs->prog.gfx[DkStage_Vertex], g_dd.key) ||
           prog_has_key(rs->prog.gfx[DkStage_Fragment], g_dd.key);
}

/* The present gate (o2n/pgate.h) chose for a record of a frame that is not
   shown whether it runs. The dump says so for each REC_WRITES record, and
   for a draw if it is not as for the one marked last on its queue. While the
   dump waits, the line in the ring gets it. */
static uint8_t g_dd_fate[NVN_MAX_QUEUES]; /* the last mark: 0 none, 1 runs, 2 left out */

static void dd_gate(const NvnQueueHost *q, uint32_t op, bool dropped)
{
    const uint32_t qi = queue_index(q);
    const bool writes = rec_is(op, REC_WRITES);
    if (g_dd.state == DD_ARMED && g_dd.ring && g_dd.ring_n && writes) {
        DdRing *e = &g_dd.ring[(g_dd.ring_n - 1) % DD_RING];
        if (e->rec.queue == qi + 1 && e->rec.record == q->records) {
            const char *mark = dropped ? " [not shown: left out]" : " [not shown: runs]";
            const size_t n = strlen(mark) + 1, at = strlen(e->text), max = DD_RING_TEXT - n;
            memcpy(e->text + (at < max ? at : max), mark, n);
        }
        return;
    }
    const uint8_t fate = dropped ? 2 : 1;
    if (g_dd.state != DD_RUNS || qi >= NVN_MAX_QUEUES ||
        !(writes || (rec_is(op, REC_DRAWS) && g_dd_fate[qi] != fate))) {
        return;
    }
    g_dd_fate[qi] = fate;
    const DdRec rec = dd_rec(q, op);
    dd_text(&rec, dropped ? "present gate: frame not shown: left out"
                          : "present gate: frame not shown: runs");
}

/* Keeps what is bound for vertices (RX_DD_VB). */
static void dd_vb(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    const uint32_t qi = queue_index(q);
    if (qi < NVN_MAX_QUEUES && op == OP_VBUF) {
        const RecBuffer *const r = pl;
        if (r->slot < 16) {
            g_dd.vb[qi][r->slot].addr = r->addr;
            g_dd.vb[qi][r->slot].size = r->size;
        }
    } else if (qi < NVN_MAX_QUEUES && op == OP_VSTREAM) {
        const RecWords *r = pl; /* two words a slot, as DkVtxBufferState */
        for (uint32_t i = 0; i < 16; i++) {
            const bool set = i < r->n;
            g_dd.vb[qi][i].stride = set ? r->words[2 * i] : 0;
            g_dd.vb[qi][i].divisor = set ? r->words[2 * i + 1] : 0;
        }
    }
}

/* The dump waits: is it this record? If not it may go into the ring. */
static void dd_watch(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    if (g_presents_seen && dd_waits(DD_ON_SIZE) && dd_writes_size(op, pl)) {
        O2N_INFO("NVN draw dump: something wrote to a texture of %ux%u (%s)",
                 g_dd.w, g_dd.h, op_name(op));
        dd_start(g_presents_seen);
        return;
    }
    if (g_dd.ring && rec_is(op, REC_WRITES)) {
        DdRing *e = &g_dd.ring[g_dd.ring_n++ % DD_RING];
        e->rec = dd_rec(q, op);
        CapText t = {e->text, sizeof(e->text), 0};
        cap_text_add(&t, "%s: ", op_name(op));
        cap_format(t.s + t.len, t.size - t.len, op, pl, size);
        return;
    }
    if (dd_waits(DD_ON_SHADER) && rec_is(op, REC_DRAWS) && op != OP_MULTI_DRAW_COUNT &&
        dd_shader_bound(&q->rs)) {
        dd_start(g_presents_seen);
    }
}

/* The rows a draw reads from its vertex buffers: vertices, or instances
   before the divisor. None if hi < lo. */
typedef struct {
    int64_t lo, hi;
} DdRows;

/* Writes a draw's indices and finds its vertices. */
static DdRows dd_indices(const NvnQueueHost *q, const RecDrawIdx *r)
{
    const uint32_t size = index_size(r->type);
    const uint64_t all = (uint64_t)r->count * size;
    const uint32_t bytes = all < DD_IDX_MAX ? (uint32_t)all : DD_IDX_MAX;
    const uint8_t *ib = bytes ? cap_cpu(r->ib, bytes) : NULL;
    dd_mem_at(q, DD_MEM_INDEX, size, r->ib, ib, bytes, 0, r->base_vertex);
    if (!ib) {
        return (DdRows){0, -1};
    }
    memcpy(g_dd.ibuf, ib, bytes); /* CPU-uncached memory is read much faster like this */
    uint32_t lo = UINT32_MAX, hi = 0;
    for (uint32_t i = 0; i < bytes / size; i++) {
        const uint32_t ix = index_at(g_dd.ibuf, size, i);
        lo = ix < lo ? ix : lo;
        hi = ix > hi ? ix : hi;
    }
    if (lo > hi) {
        return (DdRows){0, -1};
    }
    return (DdRows){(int64_t)lo + r->base_vertex, (int64_t)hi + r->base_vertex};
}

static DdRows dd_instances(uint32_t base, uint32_t n)
{
    return (DdRows){base, (int64_t)base + (n ? n : 1) - 1};
}

/* The rows of each bound vertex buffer. */
static void dd_vertices(const NvnQueueHost *q, DdRows vertices, DdRows instances)
{
    for (uint32_t slot = 0; slot < 16; slot++) {
        const uint64_t addr = g_dd.vb[queue_index(q)][slot].addr;
        const uint64_t size = g_dd.vb[queue_index(q)][slot].size;
        const uint32_t stride = g_dd.vb[queue_index(q)][slot].stride;
        const uint32_t divisor = g_dd.vb[queue_index(q)][slot].divisor;
        DdRows rows = vertices;
        if (divisor) { /* an instance reads row base + instance / divisor */
            rows.lo = instances.lo;
            rows.hi = instances.lo + (instances.hi - instances.lo) / divisor;
        }
        if (!addr || !stride || rows.lo < 0 || rows.hi < rows.lo) {
            continue;
        }
        const uint64_t off = (uint64_t)rows.lo * stride;
        uint64_t n = (uint64_t)(rows.hi - rows.lo + 1) * stride;
        if (off >= size) {
            continue;
        }
        n = n < DD_VB_MAX ? n : DD_VB_MAX;
        n = n < size - off ? n : size - off;
        dd_mem(q, DD_MEM_VERTEX, slot, addr + off, (uint32_t)n, stride, (int32_t)rows.lo);
    }
}

/* A uniform or storage buffer, if one is bound. */
static void dd_buffer(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t b[2])
{
    if (b[0] && b[1]) {
        dd_mem(q, kind, slot, b[0], b[1] < DD_UBO_MAX ? (uint32_t)b[1] : DD_UBO_MAX, 0, 0);
    }
}

/* Notes the textures of a draw for the end. */
static void dd_draw_textures(const NvnReplayState *rs)
{
    const NvnProgHost *p = nvn_prog_host(rs->prog.gfx[DkStage_Fragment]);
    const uint32_t n = p && p->state == 1 ? p->n : 0;
    for (uint32_t i = 0; i < n; i++) {
        const NvnShader *s = p->sh[i];
        const uint32_t ntex = s && s->dk_stage == DkStage_Fragment ? s->ntex : 0;
        for (uint32_t k = 0; k < ntex; k++) {
            const uint32_t slot = s->tex[k].slot;
            const uint64_t handle = rs->bound.tex[NVN_STAGE_FRAGMENT][slot & 31];
            if (handle && !(slot & O2N_PACK_TEX_FROM_IMAGE)) {
                const NvnRegEntry *e = handle_reg(OP_TEXTURE, handle);
                dd_tex_add(e ? e->slot : 0);
            }
        }
    }
    for (uint32_t i = 0; rs->rt.set && i < rs->rt.last.ncolor; i++) {
        dd_tex_add(rs->rt.last.color[i].tex);
    }
}

/* What a draw reads. */
static void dd_draw(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    DdRows vertices = {0, -1}, instances = {0, -1};
    if (op == OP_DRAW) {
        const RecDraw *r = pl;
        vertices = (DdRows){r->first, (int64_t)r->first + r->count - 1};
        instances = dd_instances(r->base_instance, r->instances);
    } else if (op == OP_DRAW_IDX) {
        const RecDrawIdx *r = pl;
        vertices = dd_indices(q, r);
        instances = dd_instances(r->base_instance, r->instances);
    } else {
        /* The GPU may still write these: the CPU sees them as they are now. So
           there are no counts to take vertices by. */
        const bool indexed = op == OP_DRAW_IDX_INDIRECT;
        dd_mem(q, DD_MEM_INDIRECT, indexed, ((const RecDrawIndirect *)pl)->indirect,
               indexed ? 20 : 16, 0, 0);
    }
    dd_vertices(q, vertices, instances);
    for (uint32_t i = 0; i < 2 * 16; i++) { /* NVN's stages 0 and 1: vertex, fragment */
        const uint32_t stage = i / 16, slot = i % 16;
        dd_buffer(q, DD_MEM_UBO, stage << 8 | slot, q->rs.bound.ubo[stage][slot]);
        dd_buffer(q, DD_MEM_SSBO, stage << 8 | slot, q->rs.bound.ssbo[stage][slot]);
    }
    dd_draw_textures(&q->rs);
    g_dd.draws++;
}

/* The descriptor id of a pool {address, count}. */
static void dd_desc(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t pool[2],
                    uint32_t id)
{
    if (pool[0] && id < pool[1]) {
        dd_mem(q, kind, slot, pool[0] + id * 32u, 32, 0, 0);
    }
}

/* Each record replayed while RX_DD is set. */
static void dd_record(const NvnQueueHost *q, uint32_t op, const void *pl, uint32_t size)
{
    const uint32_t qi = queue_index(q);
    if (qi < NVN_MAX_QUEUES && !q->rs.unshown) {
        g_dd_fate[qi] = 0;
    }
    dd_vb(q, op, pl);
    if (g_dd.state == DD_ARMED) {
        dd_watch(q, op, pl, size);
    }
    if (g_dd.state != DD_RUNS) {
        return;
    }
    if (armGetSystemTick() - g_dd.t0 > DD_PRESENT_TICKS) {
        O2N_ERR("NVN draw dump: %lu is the present where dumping had taken more than %llu s; it "
                "ends without reading the textures back, as the game gives a present up after 20 s",
                LU(g_presents_seen), DD_PRESENT_TICKS / (19200ull * 1000));
        g_dd.ntex = 0;
        dd_close();
        return;
    }
    char line[224];
    CapText t = {line, sizeof(line), 0};
    cap_text_add(&t, "%s: ", op_name(op));
    cap_format(line + t.len, sizeof(line) - t.len, op, pl, size);
    const DdRec rec = dd_rec(q, op);
    dd_text(&rec, line);
    g_dd.recs++;
    if (op == OP_UPDATE_UBO && size >= sizeof(RecUpdateUbo)) {
        const RecUpdateUbo *r = pl;
        const uint32_t there = size - (uint32_t)sizeof(*r);
        dd_mem_at(q, DD_MEM_UBO_UPDATE, 0, r->ubo + r->off, r->data,
                  r->size < there ? r->size : there, 0, 0);
    } else if (op == OP_TEXTURE) {
        const RecHandle *r = pl;
        dd_desc(q, DD_MEM_SAMPLER, r->slot, q->rs.bound.samp_pool,
                (uint32_t)(r->handle >> 20) & 0xFFFu);
        dd_desc(q, DD_MEM_TEXTURE, r->slot, q->rs.bound.tex_pool, (uint32_t)r->handle & 0xFFFFFu);
    } else if (rec_is(op, REC_DRAWS) && op != OP_MULTI_DRAW_COUNT) {
        dd_draw(q, op, pl);
    }
}
