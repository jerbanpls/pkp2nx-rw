/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* The draw dump, a diagnostic. Writes all that is replayed in N presents to
 * logs/draw-dump.bin, whatever the diagnostics setting is: each record as a
 * line of text (rec_text),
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
    DD_MEM_SSBO, DD_MEM_INDIRECT,
    DD_MEM_TEXTURE = 8,  /* a texture descriptor, as the GPU reads it */
    DD_MEM_SAME = 0x100, /* flag: without the bytes, as they are those of the last entry
                            with this address and size */
};
enum {
    DD_TEX_FINI = 1,   /* finalized */
    DD_TEX_GONE = 2,   /* not there any more, or another one */
    DD_TEX_FAILED = 4, /* could not be read */
    DD_TEX_FULL = 8,   /* DD_TEX_TOTAL was used up */
};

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
#define DD_PRESENT_SECONDS 8ull
#define DD_TICKS_A_SECOND 19200000ull
#define DD_STICKS_FRAMES 2u /* N of the draw_dump_sticks setting */

/* --- writing the file */

/* A file written through a large buffer: the game waits for each write to the
   card. */
#define DUMP_BUFFER (2u << 20)
typedef struct {
    FILE *file;
    uint8_t *buf;
    uint32_t used;
    bool failed;    /* the card refused a part: nothing more is written */
    uint64_t bytes; /* of all entries */
} DumpOut;

/* Sends the buffer to the card, where it stays if the game crashes later. */
static void dump_send(DumpOut *o)
{
    if (o->used && !o->failed) {
        o->failed = fwrite(o->buf, o->used, 1, o->file) != 1 || fflush(o->file) != 0;
        if (o->failed) {
            O2N_ERR("NVN draw dump: the card did not take a part of it; the dump ends here");
        } else {
            fsync(fileno(o->file));
        }
    }
    o->used = 0;
}

static void dump_add(DumpOut *o, const void *data, uint32_t size)
{
    const uint8_t *from = data;
    while (size && !o->failed) {
        const uint32_t room = DUMP_BUFFER - o->used, now = size < room ? size : room;
        memcpy(o->buf + o->used, from, now);
        o->used += now;
        from += now;
        size -= now;
        if (o->used == DUMP_BUFFER) {
            dump_send(o);
        }
    }
}

/* An entry of a header and n bytes of data. */
static void dump_entry(DumpOut *o, uint32_t tag, const void *hdr, uint32_t hdr_size,
                       const void *data, uint32_t n)
{
    static const uint8_t zero[4];
    const uint32_t len = (hdr_size + n + 3) & ~3u;
    dump_add(o, (const uint32_t[2]){tag, len}, 8);
    dump_add(o, hdr, hdr_size);
    dump_add(o, data, n);
    dump_add(o, zero, len - hdr_size - n);
    o->bytes += 8 + len;
}

/* --- what the entries begin with */

/* DD_TAG_REC */
typedef struct DdRec {
    uint32_t queue; /* from 1 */
    uint32_t op;
    uint64_t present, record;
} DdRec;

/* DD_TAG_MEM */
typedef struct {
    uint32_t kind;     /* DD_MEM_* */
    uint32_t slot;
    uint64_t addr;     /* the GPU's */
    uint32_t size;
    uint32_t stride;
    int32_t first;     /* the first vertex */
    uint32_t queue;    /* from 1 */
} DdMem;

/* DD_TAG_TEX */
typedef struct {
    uint32_t slot, w, rows, h, fmt, bw, bh, bpb, full_w, full_h, flags, zero;
    uint64_t gpu;
} DdTexHdr;

/* --- until it starts */

enum { DD_NEW /* no request was looked for yet */, DD_ARMED, DD_RUNS, DD_OFF };
enum { DD_AT_PRESENT, DD_ON_KEPT, DD_ON_SHADER, DD_ON_SIZE, DD_ON_STICKS };

/* What a request asks for. */
typedef struct {
    int trig; /* DD_AT_PRESENT..., -1: it has none of the forms */
    unsigned long from, frames, w, h, not_before;
    unsigned long long key;
} DdAsk;

/* What led to the event a dump waits for, such as the writes into a texture
   whose first reader starts it: the last DD_LINES records that are
   REC_WRITES. */
#define DD_LINES 2048u
typedef struct {
    DdRec rec;
    char text[152]; /* cut to this */
} DdLine;

/* A queue's binding for vertices, and how many slots NVN has. */
#define DD_VB_SLOTS 16u
typedef struct {
    uint64_t addr, size;
    uint32_t stride, divisor;
} DdVb;

/* What the present gate did with the draws of a queue, as last marked. */
enum { DD_FATE_NONE, DD_FATE_RUNS, DD_FATE_LEFT_OUT };

static struct {
    uint32_t state;
    DdAsk ask;
    char request[O2N_PATH_MAX + 32]; /* the file that asked, "" for the setting */
    enum { PADS_UNTOLD, PADS_READ, PADS_UNREADABLE } pads; /* what the log has of them */
    DdLine *before; /* a ring, NULL for none */
    uint32_t nbefore; /* lines so far */
    uint64_t tick;    /* of the last present */
    DdVb vb[NVN_MAX_QUEUES][DD_VB_SLOTS]; /* kept from the arming on */
    uint8_t fate[NVN_MAX_QUEUES];
} g_dd;

/* --- while it runs */

/* What was last written for an address. */
#define DD_SEEN 4096u /* a power of two */
typedef struct {
    uint64_t addr, size, hash, present;
} DdSeen;

/* A texture to read at the end: how its entry begins, as far as it is known
   when a draw uses it. A slot can get another texture meanwhile, which then
   has a place of its own. */
typedef struct {
    DdTexHdr hdr;
    uint64_t used; /* the use, all counted, that was its last */
    bool big;      /* over DD_TEX_SMALL */
} DdTex;

static struct {
    DumpOut out;
    uint64_t first, last; /* presents */
    uint64_t recs, draws;
    uint8_t *indices; /* of a draw */
    DdSeen *seen;
    DdTex tex[DD_TEX_MAX];
    uint32_t ntex;
    uint64_t uses;
} g_run;

/* Goes to a state, and has the replay show the records that it needs. The
   vertex buffers are followed while armed too, as a draw that starts the dump
   reads from those bound before. */
static void dd_enter(uint32_t state)
{
    const bool runs = state == DD_RUNS, armed = state == DD_ARMED;
    const bool looks =
        armed && (g_dd.before || g_dd.ask.trig == DD_ON_SHADER || g_dd.ask.trig == DD_ON_SIZE);
    g_dd.state = state;
    o2n_nvn_rx_put(RX_DD | RX_DD_VB,
                   (runs || looks ? RX_DD : 0) | (runs || armed ? RX_DD_VB : 0));
}

static void dd_text(const DdRec *rec, const char *text)
{
    dump_entry(&g_run.out, DD_TAG_REC, rec, sizeof(*rec), text, (uint32_t)strlen(text));
}

static DdRec dd_rec(const NvnQueueHost *q, uint32_t op)
{
    return (DdRec){queue_index(q) + 1, op, g_pres.seen, q->records};
}

/* "op: values", in the size bytes at to. */
static void dd_line(char *to, size_t size, const CapRec *rec)
{
    CapText t = {to, size, 0};
    cap_text_add(&t, "%s: ", op_name(rec->op));
    rec_text(to + t.len, size - t.len, rec);
}

/* Whether the dump has these bytes of this address already. Memory is looked
   at once a present, as the CPU seldom writes between draws and reads from
   CPU-uncached memory are slow; so the hash also goes by 8 bytes. */
static bool dd_known(uint64_t addr, const uint8_t *p, uint32_t size)
{
    DdSeen *s = &g_run.seen[((addr >> 4) ^ (addr >> 20) ^ size) & (DD_SEEN - 1)];
    const bool there = s->addr == addr && s->size == size;
    if (there && s->present == g_pres.seen) {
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
    *s = (DdSeen){addr, size, hash, g_pres.seen};
    return same;
}

/* Writes the memory m names, which the CPU has at p. NULL: it cannot read it,
   and the entry says 0 bytes. */
static void dd_mem_at(const NvnQueueHost *q, DdMem m, const void *p)
{
    m.size = p ? m.size : 0;
    m.queue = queue_index(q) + 1;
    uint32_t n = m.size;
    if (n >= 64 && dd_known(m.addr, p, n)) {
        m.kind |= DD_MEM_SAME;
        n = 0;
    }
    dump_entry(&g_run.out, DD_TAG_MEM, &m, sizeof(m), p, n);
}

static void dd_mem(const NvnQueueHost *q, DdMem m)
{
    dd_mem_at(q, m, cpu_view(m.addr, m.size));
}

/* The place for a texture among those to read: its own, a new one, or that of
   the texture not used for longest. */
static DdTex *dd_tex_place(const DdTexHdr *is)
{
    DdTex *oldest = NULL;
    for (uint32_t i = 0; i < g_run.ntex; i++) {
        DdTex *const t = &g_run.tex[i];
        if (t->hdr.slot == is->slot && t->hdr.w == is->w && t->hdr.h == is->h &&
            t->hdr.fmt == is->fmt) {
            return t;
        }
        if (!oldest || t->used < oldest->used) {
            oldest = t;
        }
    }
    DdTex *const place = g_run.ntex < DD_TEX_MAX ? &g_run.tex[g_run.ntex++] : oldest;
    *place = (DdTex){.hdr = *is};
    return place;
}

/* A draw reads from or draws into this texture, so it is read at the end. */
static void dd_tex_use(uint32_t slot)
{
    const NvnTexHost *const h = slot ? nvn_tex_host(slot) : NULL;
    if (h && h->ok && !h->buffer) {
        const DdTexHdr is = {
            .slot = slot, .w = h->width, .h = h->height, .fmt = h->format, .gpu = h->gpu};
        dd_tex_place(&is)->used = ++g_run.uses;
    }
}

static uint32_t call_texels(NvnCall *c);

/* Reads region r of a texture into buf, as the game does with NC_TEXELS. */
static bool dd_read(uint32_t slot, const NvnCopyRegion *r, uint8_t *buf)
{
    NvnCall c = {.op = NC_TEXELS, .a = {0, slot, 1}, .p = {NULL, r}, .out = {buf}};
    return !call_texels(&c);
}

/* A texture's first level in blocks of its format. */
typedef struct {
    uint64_t row, rows; /* bytes, and how many; row 0: the format is not known */
} DdBlocks;

static DdBlocks dd_tex_blocks(DdTexHdr *hd)
{
    const O2nNvnFormat *const f = o2n_nvn_format(hd->fmt);
    const O2nBlock b = o2n_dk_block(f ? f->image : 0);
    hd->bw = b.w;
    hd->bh = b.h;
    hd->bpb = b.bytes;
    return (DdBlocks){(uint64_t)((hd->w + hd->bw - 1) / hd->bw) * hd->bpb,
                      (hd->h + hd->bh - 1) / hd->bh};
}

/* Fills in what the live texture says. False: it is another one now, or a
   copy of it to a buffer can fault, as from depth, multisampled and 3D
   textures. */
static bool dd_tex_live(DdTexHdr *hd)
{
    const NvnTexHost *const h = nvn_tex_host(hd->slot);
    const bool same = h && h->ok && h->width == hd->w && h->height == hd->h &&
                      h->format == hd->fmt && h->gpu == hd->gpu;
    if (!same) {
        hd->flags = DD_TEX_GONE;
        return false;
    }
    hd->flags = h->fini ? DD_TEX_FINI : 0;
    hd->full_w = h->full_w;
    hd->full_h = h->full_h;
    return !depth_format(hd->fmt) && h->samples <= 1 && !is_3d(h);
}

/* Writes one texture's first level, as much of it as fits DD_TEX_BYTES and
   left. Returns the bytes that were read. */
static uint64_t dd_texture(DdTexHdr hd, uint8_t *buf, uint64_t left)
{
    const DdBlocks b = dd_tex_blocks(&hd);
    const bool can = dd_tex_live(&hd) && buf && b.row;
    uint64_t n = 0; /* rows of blocks that were read */
    if (can && left < b.row) {
        hd.flags |= DD_TEX_FULL;
    } else if (can) {
        const uint64_t fit = (left < DD_TEX_BYTES ? left : DD_TEX_BYTES) / b.row;
        n = fit < b.rows ? fit : b.rows;
        hd.rows = n * hd.bh < hd.h ? (uint32_t)n * hd.bh : hd.h;
        const NvnCopyRegion r = {0, 0, 0, (int32_t)hd.w, (int32_t)hd.rows, 1};
        if (!n || !dd_read(hd.slot, &r, buf)) {
            hd.flags |= DD_TEX_FAILED;
            hd.rows = 0;
            n = 0;
        }
    }
    dump_entry(&g_run.out, DD_TAG_TEX, &hd, sizeof(hd), buf, (uint32_t)(n * b.row));
    return n * b.row;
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
    return x->used > y->used ? -1 : x->used < y->used;
}

/* Reads the textures the draws used, once the GPU has drawn them. */
static void dd_textures(void)
{
    const uint32_t n = g_run.ntex;
    if (!n || g_run.out.failed) {
        return;
    }
    for (const NvnQueueHost *q = g_nvn.queues; q < g_nvn.queues + NVN_MAX_QUEUES; q++) {
        if (q->q) {
            dkQueueWaitIdle(q->q);
        }
    }
    for (uint32_t i = 0; i < n; i++) {
        const DdBlocks b = dd_tex_blocks(&g_run.tex[i].hdr);
        g_run.tex[i].big = b.row * b.rows > DD_TEX_SMALL;
    }
    qsort(g_run.tex, n, sizeof(g_run.tex[0]), dd_tex_order);
    uint32_t read = 0;
    uint64_t bytes = 0;
    uint8_t *const room = malloc(DD_TEX_BYTES);
    for (uint32_t i = 0; i < n; i++) {
        const uint64_t got = dd_texture(g_run.tex[i].hdr, room, DD_TEX_TOTAL - bytes);
        bytes += got;
        read += got != 0;
    }
    free(room);
    O2N_INFO("NVN draw dump: it has the contents of %u textures, of %u that its draws read",
             read, n);
}

/* No dump any more, for good. */
static void dd_off(void)
{
    dd_enter(DD_OFF); /* first, so that the replay leaves the memory alone */
    free(g_run.out.buf);
    free(g_run.indices);
    free(g_run.seen);
    free(g_dd.before);
    g_dd.before = NULL;
    memset(&g_run, 0, sizeof(g_run));
}

static void dd_close(void)
{
    DumpOut *const o = &g_run.out;
    dump_send(o); /* the records are safe, whatever reading the textures does */
    dd_textures();
    dump_send(o);
    const bool whole = fclose(o->file) == 0 && !o->failed;
    char path[O2N_PATH_MAX];
    o2n_log_path(path, sizeof(path), "draw-dump.bin");
    O2N_INFO("NVN draw dump: %s %lu records with %lu draws, %lu KiB, from present %lu to %lu, in "
             "%s",
             whole ? "wrote" : "could not write all of", LU(g_run.recs), LU(g_run.draws),
             LU(o->bytes >> 10), LU(g_run.first), LU(g_run.last), path);
    dd_off();
}

/* Writes the lines kept from before the dump, oldest first, and drops them.
   Returns how many. */
static uint32_t dd_before_write(void)
{
    const uint32_t end = g_dd.before ? g_dd.nbefore : 0;
    const uint32_t start = end > DD_LINES ? end - DD_LINES : 0;
    for (uint32_t i = start; i < end; i++) {
        const DdLine *const l = &g_dd.before[i % DD_LINES];
        char line[sizeof(l->text) + 16];
        o2n_snprintf(line, sizeof(line), "before start: %s", l->text);
        dd_text(&l->rec, line);
    }
    free(g_dd.before);
    g_dd.before = NULL;
    return end - start;
}

/* The dump's memory and its file. False: it has not got all. */
static bool dd_open(void)
{
    g_run.indices = malloc(DD_IDX_MAX);
    g_run.out.buf = malloc(DUMP_BUFFER);
    g_run.seen = calloc(DD_SEEN, sizeof(g_run.seen[0]));
    if (g_run.indices && g_run.out.buf && g_run.seen) {
        g_run.out.file = log_fopen("draw-dump.bin", "wb");
    }
    return g_run.out.file != NULL;
}

/* Starts the dump, at the present the game is at. */
static void dd_start(void)
{
    if (!dd_open()) {
        O2N_ERR("NVN draw dump: left out: it got no memory, or no file");
        dd_off();
        return;
    }
    if (g_dd.request[0]) {
        remove(g_dd.request); /* a request is good for one dump */
    }
    /* The frames count from the present that was asked for. */
    g_run.first = g_pres.seen;
    g_run.last = g_dd.ask.frames +
                 (g_dd.ask.trig == DD_AT_PRESENT ? g_dd.ask.from : g_run.first);
    g_dd.tick = armGetSystemTick();
    dd_enter(DD_RUNS);
    dump_add(&g_run.out, "O2NDRAW1", 8);
    const uint32_t before = dd_before_write();
    O2N_INFO("NVN draw dump: runs from present %lu on; before it stand %u writes and program "
             "binds from earlier",
             LU(g_run.first), before);
}

/* Whether the dump waits for an event of this kind, which counts by now. */
static bool dd_waits(int trig)
{
    return g_dd.state == DD_ARMED && g_dd.ask.trig == trig &&
           g_pres.seen >= g_dd.ask.not_before;
}

/* target_kept_note: the game draws into, or copies from or to, a texture it
   has finalized. */
static void dd_kept_target(const RecTarget *t, const NvnTexHost *h)
{
    if (dd_waits(DD_ON_KEPT)) {
        O2N_INFO("NVN draw dump: texture %u (%ux%u, NVN format 0x%x) is drawn into after the game "
                 "finalized it",
                 t->tex, h->width, h->height, h->format);
        dd_start();
    }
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
    _Static_assert(offsetof(HidSharedMemory, npad) == 0x9A00, "where the system has the pads");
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

/* Tells what a request asks for. False: nothing that there is. */
static bool dd_ask_log(const DdAsk *ask)
{
    const DdAsk a = *ask;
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
                g_dd.request);
        return false;
    }
    if (a.not_before) {
        O2N_INFO("NVN draw dump: before present %lu the trigger is ignored", a.not_before);
    }
    return true;
}

/* The request's text, of a file in the game's folder or, as with older
   titles, on the card. g_dd.request: which one, "" if there is none. */
static bool dd_request_read(char *text, size_t size)
{
    FILE *f = NULL;
    if (g_o2n_gfx.game_dir[0]) {
        o2n_snprintf(g_dd.request, sizeof(g_dd.request), "%s/%s", g_o2n_gfx.game_dir, O2N_DRAWDUMP_NAME);
        f = fopen(g_dd.request, "r");
    }
    if (!f) {
        o2n_snprintf(g_dd.request, sizeof(g_dd.request), "%s", O2N_DRAWDUMP_FILE);
        f = fopen(g_dd.request, "r");
    }
    if (!f) {
        g_dd.request[0] = 0;
        return false;
    }
    text[fread(text, 1, size - 1, f)] = 0;
    fclose(f);
    return true;
}

/* At the first present: looks for a request, or else at the setting. */
static uint32_t dd_arm(void)
{
    char text[96]; /* more than the longest form with its numbers */
    if (dd_request_read(text, sizeof(text))) {
        g_dd.ask = dd_ask(text);
        if (!dd_ask_log(&g_dd.ask)) {
            return DD_OFF;
        }
        /* No lines from before for a present, which is known beforehand, nor
           for the sticks: what the player sees was drawn long before, and each
           write until then would cost the time to write its line. */
        if (g_dd.ask.trig != DD_AT_PRESENT && g_dd.ask.trig != DD_ON_STICKS) {
            g_dd.before = calloc(DD_LINES, sizeof(g_dd.before[0])); /* NULL: without */
        }
        return DD_ARMED;
    }
    if (!g_o2n_gfx.draw_dump_sticks) {
        return DD_OFF;
    }
    g_dd.ask = (DdAsk){.trig = DD_ON_STICKS, .frames = DD_STICKS_FRAMES};
    O2N_INFO("NVN draw dump: draw_dump_sticks is on: clicking both sticks together dumps the "
             "%u presents after it",
             DD_STICKS_FRAMES);
    return DD_ARMED;
}

/* DD_ON_STICKS, at present n. That they can be read is told whenever it turns
   out, that they cannot only if nothing was by present 600. */
static void dd_sticks(uint64_t n)
{
    const int in = dd_sticks_in();
    const bool readable = in >= 0;
    if (readable && g_dd.pads != PADS_READ) {
        g_dd.pads = PADS_READ;
        O2N_INFO("NVN draw dump: watches the controllers since present %lu", LU(n));
    } else if (!readable && g_dd.pads == PADS_UNTOLD && n >= 600) {
        g_dd.pads = PADS_UNREADABLE;
        O2N_ERR("NVN draw dump: the sticks cannot start it: at present %lu the game's HID shared "
                "memory (%s) still has no controller state that can be read",
                LU(n), g_o2n_hid_shmem ? "mapped" : "not mapped");
    }
    if (in > 0) {
        O2N_INFO("NVN draw dump: present %lu: both sticks were clicked", LU(n));
        dd_start();
    }
}

/* At each present of the game, its n-th. */
static void dd_present(uint64_t n)
{
    g_dd.tick = armGetSystemTick();
    if (g_dd.state == DD_NEW) {
        dd_enter(dd_arm());
    }
    if (dd_waits(DD_AT_PRESENT) && n >= g_dd.ask.from) {
        dd_start();
    } else if (dd_waits(DD_ON_STICKS)) {
        dd_sticks(n);
    }
    if (g_dd.state == DD_RUNS) {
        dump_entry(&g_run.out, DD_TAG_PRESENT, &n, sizeof(n), NULL, 0);
        if (g_run.out.failed || n >= g_run.last || g_run.out.bytes >= DD_FILE_MAX) {
            dd_close();
        }
    }
}

/* DD_ON_SIZE: whether the texture has the size. */
static bool dd_size_wanted(uint32_t slot)
{
    const NvnTexHost *const h = slot ? nvn_tex_host(slot) : NULL;
    return h && h->width == g_dd.ask.w && h->height == g_dd.ask.h;
}

/* And whether the record writes into one that has: a target it binds, an
   image, or where a copy or clear goes. */
static bool dd_writes_size(const CapRec *rec)
{
    static const struct {
        uint16_t op, slot_at;
    } k_to[] = {
        {OP_COPY_B2T, offsetof(RecCopyB2T, dst.tex)},
        {OP_COPY_T2T, offsetof(RecCopyT2T, dst.tex)},
        {OP_CLEAR_TEX, offsetof(RecClearTex, dst.tex)},
    };
    for (uint32_t i = 0; i < sizeof(k_to) / sizeof(k_to[0]); i++) {
        if (rec->op == k_to[i].op) {
            uint32_t slot;
            memcpy(&slot, (const uint8_t *)rec->pl + k_to[i].slot_at, sizeof(slot));
            return dd_size_wanted(slot);
        }
    }
    if (rec->op == OP_IMAGE) {
        const RecHandle *const r = rec->pl;
        const NvnRegEntry *const e = handle_reg(rec->op, r->handle);
        return e && dd_size_wanted(e->slot);
    }
    if (rec->op != OP_RENDER_TARGETS) {
        return false;
    }
    const RecRenderTargets *const r = rec->pl;
    bool any = dd_size_wanted(r->depth.tex);
    for (uint32_t i = 0; !any && i < r->ncolor && i < 8; i++) {
        any = dd_size_wanted(r->color[i].tex);
    }
    return any;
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
    return prog_has_key(rs->prog.gfx[DkStage_Vertex], g_dd.ask.key) ||
           prog_has_key(rs->prog.gfx[DkStage_Fragment], g_dd.ask.key);
}

/* Puts a mark behind a line's text; over its end if there is no room, so that
   the mark is always whole. */
static void dd_line_mark(DdLine *l, const char *mark)
{
    const size_t n = strlen(mark) + 1, len = strlen(l->text), last = sizeof(l->text) - n;
    memcpy(l->text + (len < last ? len : last), mark, n);
}

/* The present gate (o2n/pgate.h) chose for a record of a frame that is not
   shown whether it runs. The dump says so for each REC_WRITES record, and
   for a draw if it is not as for the one marked last on its queue. While the
   dump waits, the line kept of the record gets it. */
static void dd_gated(const NvnQueueHost *q, uint32_t op, bool left_out)
{
    const DdRec rec = dd_rec(q, op);
    const bool writes = rec_is(op, REC_WRITES);
    if (g_dd.state == DD_ARMED) {
        DdLine *const l = g_dd.before && g_dd.nbefore
                              ? &g_dd.before[(g_dd.nbefore - 1) % DD_LINES] : NULL;
        if (writes && l && l->rec.queue == rec.queue && l->rec.record == rec.record) {
            dd_line_mark(l, left_out ? " [not shown: left out]" : " [not shown: runs]");
        }
        return;
    }
    if (g_dd.state != DD_RUNS || rec.queue > NVN_MAX_QUEUES) {
        return;
    }
    uint8_t *const last = &g_dd.fate[rec.queue - 1];
    const uint8_t fate = left_out ? DD_FATE_LEFT_OUT : DD_FATE_RUNS;
    if (writes || (rec_is(op, REC_DRAWS) && *last != fate)) {
        *last = fate;
        dd_text(&rec, left_out ? "present gate: frame not shown: left out"
                               : "present gate: frame not shown: runs");
    }
}

/* Follows what is bound for vertices (RX_DD_VB): a buffer comes with one
   record, strides and divisors of all slots with another, two words each as in
   DkVtxBufferState. */
static void dd_follow_vb(const NvnQueueHost *q, uint32_t op, const void *pl)
{
    DdVb *const vb = g_dd.vb[queue_index(q)];
    const RecBuffer *const b = pl;
    const RecWords *const w = pl;
    if (op == OP_VBUF && b->slot < DD_VB_SLOTS) {
        vb[b->slot].addr = b->addr;
        vb[b->slot].size = b->size;
    }
    for (uint32_t i = 0; op == OP_VSTREAM && i < DD_VB_SLOTS; i++) {
        const bool set = i < w->n;
        vb[i].stride = set ? w->words[2 * i] : 0;
        vb[i].divisor = set ? w->words[2 * i + 1] : 0;
    }
}

/* The dump waits: is it this record? If not its line may be kept. */
static void dd_watch(const NvnQueueHost *q, const CapRec *rec)
{
    if (dd_waits(DD_ON_SIZE) && dd_writes_size(rec)) {
        O2N_INFO("NVN draw dump: something wrote to a texture of %lux%lu (%s)", g_dd.ask.w,
                 g_dd.ask.h, op_name(rec->op));
        dd_start(); /* with this record */
    } else if (g_dd.before && rec_is(rec->op, REC_WRITES)) {
        DdLine *const l = &g_dd.before[g_dd.nbefore++ % DD_LINES];
        l->rec = dd_rec(q, rec->op);
        dd_line(l->text, sizeof(l->text), rec);
    } else if (dd_waits(DD_ON_SHADER) && rec_is(rec->op, REC_READS) && dd_shader_bound(&q->rs)) {
        dd_start();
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
    const DdRows none = {0, -1};
    const uint32_t size = index_size(r->type);
    const uint64_t all = (uint64_t)r->count * size;
    const uint32_t bytes = all < DD_IDX_MAX ? (uint32_t)all : DD_IDX_MAX;
    const uint8_t *const ib = cpu_view(r->ib, bytes);
    dd_mem_at(q, (DdMem){.kind = DD_MEM_INDEX, .slot = size, .addr = r->ib, .size = bytes,
                         .first = r->base_vertex}, ib);
    if (!ib) {
        return none;
    }
    memcpy(g_run.indices, ib, bytes); /* CPU-uncached memory is read much faster like this */
    uint32_t lo = UINT32_MAX, hi = 0;
    for (uint32_t i = 0; i < bytes / size; i++) {
        const uint32_t ix = index_at(g_run.indices, size, i);
        lo = ix < lo ? ix : lo;
        hi = ix > hi ? ix : hi;
    }
    return lo > hi ? none : (DdRows){(int64_t)lo + r->base_vertex, (int64_t)hi + r->base_vertex};
}

static DdRows dd_instances(uint32_t base, uint32_t n)
{
    return (DdRows){base, (int64_t)base + (n ? n : 1) - 1};
}

/* The rows of each bound vertex buffer, as far as the buffer goes. */
static void dd_vertices(const NvnQueueHost *q, DdRows vertices, DdRows instances)
{
    for (uint32_t slot = 0; slot < DD_VB_SLOTS; slot++) {
        const DdVb b = g_dd.vb[queue_index(q)][slot];
        DdRows rows = vertices;
        if (b.divisor) { /* an instance reads row base + instance / divisor */
            rows.lo = instances.lo;
            rows.hi = instances.lo + (instances.hi - instances.lo) / b.divisor;
        }
        const uint64_t at = (uint64_t)rows.lo * b.stride;
        if (!b.addr || !b.stride || rows.lo < 0 || rows.hi < rows.lo || at >= b.size) {
            continue;
        }
        const uint64_t want = (uint64_t)(rows.hi - rows.lo + 1) * b.stride, left = b.size - at;
        const uint64_t most = left < DD_VB_MAX ? left : DD_VB_MAX;
        dd_mem(q, (DdMem){.kind = DD_MEM_VERTEX, .slot = slot, .addr = b.addr + at,
                          .size = (uint32_t)(want < most ? want : most), .stride = b.stride,
                          .first = (int32_t)rows.lo});
    }
}

/* A uniform or storage buffer, if one is bound. */
static void dd_buffer(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t b[2])
{
    if (b[0] && b[1]) {
        dd_mem(q, (DdMem){.kind = kind, .slot = slot, .addr = b[0],
                          .size = b[1] < DD_UBO_MAX ? (uint32_t)b[1] : DD_UBO_MAX});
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
                dd_tex_use(e ? e->slot : 0);
            }
        }
    }
    for (uint32_t i = 0; rs->rt.set && i < rs->rt.last.ncolor; i++) {
        dd_tex_use(rs->rt.last.color[i].tex);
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
        const RecDrawIndirect *r = pl;
        const bool indexed = op == OP_DRAW_IDX_INDIRECT;
        dd_mem(q, (DdMem){.kind = DD_MEM_INDIRECT, .slot = indexed, .addr = r->indirect,
                          .size = indexed ? 20 : 16});
    }
    dd_vertices(q, vertices, instances);
    for (uint32_t i = 0; i < 2 * 16; i++) { /* NVN's stages 0 and 1: vertex, fragment */
        const uint32_t stage = i / 16, slot = i % 16;
        dd_buffer(q, DD_MEM_UBO, stage << 8 | slot, q->rs.bound.ubo[stage][slot]);
        dd_buffer(q, DD_MEM_SSBO, stage << 8 | slot, q->rs.bound.ssbo[stage][slot]);
    }
    dd_draw_textures(&q->rs);
}

/* The descriptor id of a pool {address, count}. */
static void dd_desc(const NvnQueueHost *q, uint32_t kind, uint32_t slot, const uint64_t pool[2],
                    uint32_t id)
{
    if (pool[0] && id < pool[1]) {
        dd_mem(q, (DdMem){.kind = kind, .slot = slot, .addr = pool[0] + id * 32u, .size = 32});
    }
}

/* A record while the dump runs: its line, and the memory it is about. */
static void dd_write(const NvnQueueHost *q, const CapRec *rec)
{
    const DdRec head = dd_rec(q, rec->op);
    char line[224];
    dd_line(line, sizeof(line), rec);
    dd_text(&head, line);
    g_run.recs++;
    if (rec->op == OP_UPDATE_UBO && rec->size >= sizeof(RecUpdateUbo)) {
        const RecUpdateUbo *r = rec->pl;
        const uint32_t there = rec->size - (uint32_t)sizeof(*r);
        dd_mem_at(q, (DdMem){.kind = DD_MEM_UBO_UPDATE, .addr = r->ubo + r->off,
                             .size = r->size < there ? r->size : there}, r->data);
    } else if (rec->op == OP_TEXTURE) {
        const RecHandle *r = rec->pl;
        dd_desc(q, DD_MEM_SAMPLER, r->slot, q->rs.bound.samp_pool,
                (uint32_t)(r->handle >> 20) & 0xFFFu);
        dd_desc(q, DD_MEM_TEXTURE, r->slot, q->rs.bound.tex_pool, (uint32_t)r->handle & 0xFFFFFu);
    } else if (rec_is(rec->op, REC_READS)) {
        dd_draw(q, rec->op, rec->pl);
        g_run.draws++;
    }
}

/* Each record replayed while RX_DD is set. */
static void dd_record(const NvnQueueHost *q, const CapRec *rec)
{
    const uint32_t qi = queue_index(q);
    if (qi < NVN_MAX_QUEUES && !q->rs.unshown) { /* so the next one not shown is told of */
        g_dd.fate[qi] = DD_FATE_NONE;
    }
    dd_follow_vb(q, rec->op, rec->pl);
    if (g_dd.state == DD_ARMED) {
        dd_watch(q, rec);
    }
    if (g_dd.state != DD_RUNS) {
        return;
    }
    if (armGetSystemTick() - g_dd.tick > DD_PRESENT_SECONDS * DD_TICKS_A_SECOND) {
        O2N_ERR("NVN draw dump: %lu is the present where dumping had taken more than %llu s; it "
                "ends without reading the textures back, as the game gives a present up after 20 s",
                LU(g_pres.seen), DD_PRESENT_SECONDS);
        g_run.ntex = 0;
        dd_close();
        return;
    }
    dd_write(q, rec);
}
