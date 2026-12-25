/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */
/* A part of nvn_dk.c, which includes it. */

/* --- a GPU channel that failed ---------------------------------------------------- */

/* A page fault, a bad method or a timeout kills the queue's GPU channel, but
   deko3d (release build, its own report compiled out) only says "out of
   memory" or "fail" later on. So the error is read from the channel itself:
   the NvGpuChannel DK_QUEUE_CHANNEL_OFFSET bytes into deko3d's Queue (0.5.0:
   Queue::checkError hands this + 0x18 to
   nvGpuChannelGetErrorNotification). */
static struct QueueFault {
    bool logged;         /* gpu_error_report wrote its report */
    uint64_t submit;     /* the submit before which the error was first seen, or 0 */
    uint64_t recs[2];    /* the records of the submit before that one */
    uint64_t last[2];    /* the records of the last submit */
    uint32_t behind;     /* the most lists the GPU was behind at a submit before any fault, */
    uint64_t behind_at;  /* and which submit: a report compares its own count with it */
} g_fault[NVN_MAX_QUEUES];

/* dq's channel, or NULL when it does not look like one that was set up. */
static NvGpuChannel *channel_of(DkQueue dq)
{
    NvGpuChannel *ch = dq ? (NvGpuChannel *)((uint8_t *)dq + DK_QUEUE_CHANNEL_OFFSET) : NULL;
    return ch && ch->base.has_init && ch->base.fd ? ch : NULL;
}

/* --- whose memory a GPU address is */

/* The next pool in use after slot *s (0 to start), NULL after the last. */
static const NvnPoolHost *next_pool(uint32_t *s)
{
    for (const uint32_t top = nvn_pools_top(); *s < top;) {
        const NvnPoolHost *h = &g_nvn.pools[(*s)++];
        if (h->used) {
            return h;
        }
    }
    return NULL;
}

/* The next texture slot after *s (0 to start) that ever had its block made,
   in use or not; NULL after the last. */
static const NvnTexHost *next_tex(uint32_t *s)
{
    while (*s < NVN_TEX_BLOCK * NVN_TEX_BLOCKS) {
        const NvnTexHost *t = nvn_tex_host(++*s);
        if (t) {
            return t;
        }
        *s += NVN_TEX_BLOCK - 1; /* no such block */
    }
    return NULL;
}

static bool in_span(uint64_t addr, uint64_t at, uint64_t size)
{
    return addr >= at && addr - at < size;
}

/* How far addr is outside [at, at + size). */
static uint64_t span_gap(uint64_t addr, uint64_t at, uint64_t size)
{
    return addr < at ? at - addr : addr - at < size ? 0 : addr - (at + size) + 1;
}

/* A finalized texture stays known until its slot is taken again. */
static const char *tex_state(const NvnTexHost *t)
{
    return !t->used ? "freed" : !t->ok ? "no image" : t->fini ? "finalized, kept" : "live";
}

/* Adds the textures (in any state) with storage in [lo, hi) of the pool, six
   at most: depth formats first, then the nearest to pool offset at. They tell
   what a block or an image mapping held. */
static void add_textures_there(Text *out, uint32_t pool, uint64_t lo, uint64_t hi, uint64_t at)
{
    enum { SHOWN = 6 };
    const uint64_t not_depth = 1ull << 62;
    struct {
        uint64_t rank;
        uint32_t slot;
    } best[SHOWN];
    uint32_t n = 0, all = 0, slot = 0;
    for (const NvnTexHost *t; (t = next_tex(&slot)) != NULL;) {
        const bool placed = t->pool == pool && t->bytes && t->poff >= 0;
        if (!placed || (uint64_t)t->poff >= hi || (uint64_t)t->poff + t->bytes <= lo) {
            continue;
        }
        const O2nNvnFormat *const f = o2n_nvn_format(t->format);
        all++;
        uint64_t rank = span_gap(at, (uint64_t)t->poff, t->bytes) & (not_depth - 1);
        rank |= f && (f->flags & O2N_FMT_DEPTH) ? 0 : not_depth;
        uint32_t i = n < SHOWN ? n++ : SHOWN;
        for (; i > 0 && best[i - 1].rank > rank; i--) {
            if (i < SHOWN) {
                best[i] = best[i - 1];
            }
        }
        if (i < SHOWN) {
            best[i].rank = rank;
            best[i].slot = slot;
        }
    }
    for (uint32_t i = 0; i < n && text_room(out, 150); i++) {
        const NvnTexHost *t = nvn_tex_host(best[i].slot);
        text_add(out,
                 "; that is in texture %u (%ux%u format 0x%x, +0x%lx, 0x%lx bytes, image "
                 "0x%lx+0x%lx, %s)",
                 best[i].slot, t->width, t->height, t->format, UL(t->poff), UL(t->bytes),
                 UL(tex_img_gpu(t)), UL(t->ibytes), tex_state(t));
    }
    if (!all) {
        text_add(out, "; no texture's storage there");
    } else if (all > SHOWN) {
        text_add(out, "; %u textures there in all", all);
    }
}

/* Each of these says what addr is when it knows it, and returns true then. */

static bool addr_in_texture(uint64_t addr, Text *out)
{
    uint32_t s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        if (t->used && in_span(addr, t->gpu, t->bytes)) {
            text_add(out, "texture %u (%ux%u format 0x%x, pool %u, +0x%lx of 0x%lx)", s, t->width,
                     t->height, t->format, t->pool, UL(addr - t->gpu), UL(t->bytes));
            return true;
        }
    }
    s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        const uint64_t img = tex_img_gpu(t);
        if (img && in_span(addr, img, t->ibytes)) {
            text_add(out,
                     "texture %u's image (%ux%u format 0x%x, in pool %u, its first level %u, %s), "
                     "0x%lx into its 0x%lx bytes",
                     s, t->width, t->height, t->format, t->pool, t->cut, tex_state(t),
                     UL(addr - img), UL(t->ibytes));
            return true;
        }
    }
    return false;
}

/* The runtime's own image mappings over a pool's blocks. */
static bool addr_in_image_mapping(uint64_t addr, Text *out)
{
    const uint64_t around = 0x200000;
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t off = 0;
        const char *kind = o2n_nvn_ximg_find(h->ximg, addr, &off, false);
        if (kind) {
            text_add(out, "pool %u offset 0x%lx, by its %s image mapping at 0x%lx, in which no "
                          "image lies there",
                     s, UL(off), kind, UL(addr - off));
            add_textures_there(out, s, off > around ? off - around : 0, off + around, off);
            return true;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            kind = o2n_nvn_ximg_find(e->ximg, addr, &off, false);
            if (kind) {
                text_add(out,
                         "pool %u, offset 0x%lx: the block's %s mapping for images at 0x%lx, which "
                         "covers 0x%lx..0x%lx (the plain one is at 0x%lx), at a place without an "
                         "image",
                         s, UL(e->lo + off), kind, UL(addr - off), UL(e->lo), UL(e->hi),
                         UL(e->gpu));
                add_textures_there(out, s, e->lo, e->hi, e->lo + off);
                return true;
            }
        }
    }
    return false;
}

static bool addr_in_pool(uint64_t addr, Text *out)
{
    uint32_t s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        if (h->state == 1 && h->gpu && in_span(addr, h->gpu, h->size)) {
            text_add(out, "pool %u offset 0x%lx (whole-pool block)", s, UL(addr - h->gpu));
            return true;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            if (in_span(addr, e->gpu, e->hi - e->lo)) {
                const uint64_t off = e->lo + (addr - e->gpu);
                text_add(out,
                         "pool %u, offset 0x%lx: a block for 0x%lx..0x%lx, at 0x%lx on the GPU, "
                         "where no texture is",
                         s, UL(off), UL(e->lo), UL(e->hi), UL(e->gpu));
                add_textures_there(out, s, e->lo, e->hi, off);
                return true;
            }
        }
    }
    /* On a Switch 2 the GPU also sees a pool at the CPU's own address
       (o2n/nvn_vmap.h), so a game may hand over a plain pointer in a command
       whose addresses the runtime does not move (nvn.c lists those it does). */
    s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t off;
        if (!(h->flags & NVN_POOL_VIRTUAL) &&
            o2n_cpuaddr_in_pool(addr, 1, (uint64_t)(uintptr_t)h->cpu, h->size, &off) ==
                O2N_CPUADDR_IN) {
            text_add(out, "a CPU pointer used on the GPU: pool %u's memory + 0x%lx", s, UL(off));
            return true;
        }
    }
    return false;
}

/* What was there and is gone: a finalized texture's storage, or a range
   o2n_nvn_gone_note was told of (the newest first). */
static bool addr_was_there(uint64_t addr, Text *out)
{
    static const char gone[] = "no texture or pool block now; ";
    uint32_t s = 0;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        if (!t->used && t->gpu && in_span(addr, t->gpu, t->bytes)) {
            text_add(out,
                     "%stexture %u was there (%ux%u format 0x%x, pool %u, +0x%lx of 0x%lx), "
                     "finalized",
                     gone, s, t->width, t->height, t->format, t->pool, UL(addr - t->gpu),
                     UL(t->bytes));
            return true;
        }
    }
    const uint32_t noted = g_gone_n;
    for (uint32_t back = 1; back <= noted && back <= GONE_N; back++) {
        const uint32_t i = (noted - back) % GONE_N;
        const uint64_t at = g_gone[i].gpu, size = g_gone[i].size;
        const uint32_t slot = g_gone[i].slot;
        if (!in_span(addr, at, size)) {
            continue;
        }
        const unsigned long off = UL(addr - at), ago = UL(submits_all() - g_gone[i].submits);
        if (slot == GONE_ANY) {
            text_add(out,
                     "%sthe runtime had a deko3d block of its own there (+0x%lx of 0x%lx), which "
                     "it destroyed %lu submits before",
                     gone, off, UL(size), ago);
        } else if (slot) {
            text_add(out,
                     "%spool %u had a GPU block there (+0x%lx of 0x%lx), which went away with it "
                     "%lu submits before",
                     gone, slot, off, UL(size), ago);
        } else {
            text_add(out,
                     "%sthe runtime had an image mapping there (+0x%lx of 0x%lx), which it removed "
                     "%lu submits before",
                     gone, off, UL(size), ago);
        }
        return true;
    }
    return false;
}

/* Never mapped: what lies nearest. A level that texture_size left out is
   just below its texture's image. */
static void addr_nearest(uint64_t addr, Text *out)
{
    text_add(out, "nothing the game made: memory of the runtime, or none at all");
    const NvnTexHost *tex = NULL;
    uint32_t tex_slot = 0, s = 0;
    uint64_t tex_gap = UINT64_MAX;
    for (const NvnTexHost *t; (t = next_tex(&s)) != NULL;) {
        const uint64_t img = t->used && t->ibytes ? tex_img_gpu(t) : 0;
        const uint64_t gap = img ? span_gap(addr, img, t->ibytes) : UINT64_MAX;
        if (gap < tex_gap) {
            tex_gap = gap;
            tex = t;
            tex_slot = s;
        }
    }
    if (!tex) {
        return;
    }
    uint32_t block_pool = 0;
    uint64_t block_gap = UINT64_MAX;
    struct {
        const char *kind;
        uint32_t pool;
        uint64_t gap, lo, hi;
    } map = {.gap = UINT64_MAX};
    s = 0;
    for (const NvnPoolHost *h; (h = next_pool(&s)) != NULL;) {
        uint64_t gap = 0;
        const char *kind = o2n_nvn_ximg_find(h->ximg, addr, &gap, true);
        if (kind && gap < map.gap) {
            map.kind = kind, map.pool = s, map.gap = gap, map.lo = 0, map.hi = h->size;
        }
        for (const NvnRange *e = h->part.list; e; e = e->next) {
            gap = span_gap(addr, e->gpu, e->hi - e->lo);
            if (gap < block_gap) {
                block_gap = gap;
                block_pool = s;
            }
            kind = o2n_nvn_ximg_find(e->ximg, addr, &gap, true);
            if (kind && gap < map.gap) {
                map.kind = kind, map.pool = s, map.gap = gap, map.lo = e->lo, map.hi = e->hi;
            }
        }
    }
    const uint64_t img = tex_img_gpu(tex);
    text_add(out,
             "; nearest texture image: texture %u (%ux%u format 0x%x, pool %u, levels from %u, "
             "image at 0x%lx) 0x%lx %s; nearest block (pool %u) 0x%lx away",
             tex_slot, tex->width, tex->height, tex->format, tex->pool, tex->cut, UL(img),
             UL(tex_gap), addr < img ? "below it" : "past its end", block_pool, UL(block_gap));
    if (map.kind) {
        text_add(out, "; nearest image mapping: pool %u's %s one over 0x%lx..0x%lx, 0x%lx away",
                 map.pool, map.kind, UL(map.lo), UL(map.hi), UL(map.gap));
    }
}

/* Where the CPU sees n bytes of GPU memory that lie in one block of a pool
   (over all of it or a part); NULL when they do not. */
static const uint8_t *gpu_cpu_any(uint64_t gpu, uint64_t n)
{
    const uint8_t *cpu = o2n_nvn_gpu_to_cpu(gpu, n);
    if (cpu) {
        return cpu;
    }
    /* A partial block, then: of the pool at that address, or of any one if
       that is not known (below 0). */
    const int slot = o2n_nvn_gpu_pool(gpu);
    const uint32_t first = slot > 0 ? (uint32_t)slot - 1 : 0;
    const uint32_t end = slot >= 0 ? (uint32_t)slot : nvn_pools_top();
    for (uint32_t i = first; i < end && !cpu; i++) {
        const NvnPoolHost *h = &g_nvn.pools[i];
        cpu = h->used && h->cpu ? pool_part_cpu(h, gpu, n) : NULL;
    }
    return cpu;
}

/* --- texture descriptors: the eight words of a Maxwell texture header (deko3d's
   DkImageDescriptor) */

static uint64_t tic_addr(const uint32_t *w)
{
    return (uint64_t)(w[2] & 0xFFFFu) << 32 | w[1];
}

/* The header's kind: 0 is a texel buffer. */
static uint32_t tic_kind(const uint32_t *w)
{
    return w[2] >> 21 & 7u;
}

static void tic_size(const uint32_t *w, uint32_t size[3])
{
    size[0] = (w[4] & 0xFFFFu) + 1;
    size[1] = (w[5] & 0xFFFFu) + 1;
    size[2] = (w[5] >> 16 & 0x3FFFu) + 1;
}

/* At most how many bytes the image spans: 16 a texel, rounded up to the
   largest blocks, and a third more for the mip chain. */
static uint64_t tic_span(const uint32_t *w)
{
    if (tic_kind(w) == 0) {
        const uint64_t last = (uint64_t)w[3] << 16 | (w[4] & 0xFFFFu);
        return (last + 1) * 16;
    }
    uint32_t size[3];
    tic_size(w, size);
    const uint64_t pitch = O2N_ALIGN_UP((uint64_t)size[0] * 16, 64ull);
    const uint64_t rows = O2N_ALIGN_UP((uint64_t)size[1], 256ull);
    const uint64_t slices = size[2] > 1 ? O2N_ALIGN_UP((uint64_t)size[2], 32ull) : 1;
    const uint64_t top = pitch * rows * slices;
    return top + top / 3;
}

/* The slot of the texture registered last under a descriptor's number, in
   the table of textures or of images; 0: none. */
static uint32_t reg_slot(bool image, uint32_t id)
{
    const NvnRegEntry *e = nvn_reg_find(image, id);
    return e ? e->slot : 0;
}

static void tic_log(uint32_t qi, uint32_t id, const uint32_t *w, const char *why)
{
    uint32_t texels[3];
    char words[8 * 9 + 1];
    tic_size(w, texels);
    for (uint32_t i = 0; i < 8; i++) {
        o2n_snprintf(words + 9 * i, sizeof(words) - 9 * i, " %08x", w[i]);
    }
    O2N_ERR("NVN:   queue %u texture descriptor %u %s: %ux%ux%u at 0x%lx (up to 0x%lx bytes), "
            "kind %u; last registered: texture %u, image %u; words%s",
            qi + 1, id, why, texels[0], texels[1], texels[2], UL(tic_addr(w)), UL(tic_span(w)),
            tic_kind(w), reg_slot(false, id), reg_slot(true, id), words);
}

/* One queue's bound descriptors after a page fault at addr. What a texture
   unit read is one whose image covers addr, or, for a fault at 0, one in use
   with image address 0. */
static void tic_scan_queue(uint32_t qi, uint64_t base, uint64_t ids, uint64_t addr)
{
    enum { LISTED = 6 }; /* of each kind */
    const uint32_t *w = (const uint32_t *)gpu_cpu_any(base, ids * 32);
    if (!w) {
        O2N_ERR("NVN:   no look at the texture descriptors of queue %u: 0x%lx (%lu of them) is not "
                "for the CPU",
                qi + 1, UL(base), UL(ids));
        return;
    }
    uint32_t used = 0, cover = 0, at_zero = 0, below_id = 0;
    uint64_t below = 0;
    for (uint32_t id = 0; id < ids; id++, w += 8) {
        const uint64_t img = tic_addr(w);
        if (!img) {
            const bool blank = !(w[0] | w[2] | w[3] | w[4] | w[5] | w[6] | w[7]);
            if (!blank && at_zero++ < LISTED) {
                tic_log(qi, id, w, "is used, yet its image is at address 0");
            }
            continue;
        }
        used++;
        if (img > addr) {
            continue;
        }
        if (addr - img < tic_span(w) && cover++ < LISTED) {
            tic_log(qi, id, w, "has the address of the fault in its image");
        }
        if (img >= below) {
            below = img;
            below_id = id;
        }
    }
    O2N_ERR("NVN:   queue %u has %lu texture descriptors at 0x%lx: %u are used, the images of %u "
            "cover the faulting address, those of %u are at 0; the last image that starts at or "
            "below it is of descriptor %u, at 0x%lx",
            qi + 1, UL(ids), UL(base), used, cover, at_zero, below_id, UL(below));
}

static void tic_scan_log(uint64_t addr)
{
    for (uint32_t qi = 0; qi < NVN_MAX_QUEUES; qi++) {
        const NvnQueueHost *q = &g_nvn.queues[qi];
        const uint64_t base = q->rs.bound.tex_pool[0], ids = q->rs.bound.tex_pool[1];
        uint32_t same = 0; /* the first queue with this pool */
        while (g_nvn.queues[same].rs.bound.tex_pool[0] != base) {
            same++;
        }
        if (q->q && base && ids && same == qi) {
            tic_scan_queue(qi, base, ids < NVN_REG_IDS ? ids : NVN_REG_IDS, addr);
        }
    }
}

/* --- the channel's error */

/* A page fault's info word is client << 8 | type; the names are nvgpu's, for
   the GPC clients and the MMU fault types. */
static const char *fault_unit(uint32_t info)
{
    static const char *const k_unit[] = {
        "L1 0", "texture 0", "PE 0",
        "L1 1", "texture 1", "PE 1",
        "L1 2", "texture 2", "PE 2",
        "L1 3", "texture 3", "PE 3",
        "raster", "constant cache", "GPC control",
        "PROP 0", "PROP 1", "PROP 2", "PROP 3",
    };
    const uint32_t client = info >> 8 & 0xFFu;
    return client < sizeof(k_unit) / sizeof(k_unit[0]) ? k_unit[client] : "?";
}

static const char *fault_type(uint32_t info)
{
    /* The GMMU's fault types, by number. */
    static const char *const k_type[16] = {
        "no page directory entry",
        "page directory size",
        "no page table entry",
        "past the address space",
        "unbound instance",
        "privilege",
        "read-only page",
        "write-only page",
        "pitch mask",
        "work creation",
        "bad aperture",
        "compression",
        "page kind not supported",
        "region",
        "dual page tables",
        "poisoned",
    };
    return k_type[info & 0xFu];
}

static void page_fault_log(const char *who, const NvError *e)
{
    const uint32_t info = e->info[0];
    const uint64_t addr = (uint64_t)(e->info[1] & 0xFF) << 32 | e->info[2];
    char what[1024];
    g_fault_addr_set = true;
    g_fault_addr = addr;
    Text t = text_in(what, sizeof(what));
    if (!addr_in_texture(addr, &t) && !addr_in_image_mapping(addr, &t) &&
        !addr_in_pool(addr, &t) && !addr_was_there(addr, &t)) {
        addr_nearest(addr, &t);
    }
    O2N_ERR("NVN: %s: GPU page fault (info 0x%08x: unit %s, %s), %s at 0x%lx:", who, info,
            fault_unit(info), fault_type(info), e->info[3] == 2 ? "write" : "read", UL(addr));
    /* A log line ends at O2N_LOG_LINE_MAX bytes: one line for each part. */
    for (char *part = what, *next; part && *part; part = next) {
        next = strstr(part, "; ");
        if (next) {
            *next = 0;
            next += 2;
        }
        O2N_ERR("NVN:   %s", part);
    }
    /* What happened around the page. The depth targets bound lately may be
       older than what the recorder still holds. */
    img_near_log(addr);
    space_log(addr);
    o2n_nvn_kind_log(addr);
    depth_seen_log();
    color_seen_log(addr);
}

/* Why the GPU channel of dq failed; who names the queue in the log. */
static void gpu_channel_log(const char *who, DkQueue dq)
{
    const NvGpuChannel *ch = channel_of(dq);
    if (!ch) {
        O2N_ERR("NVN: %s: deko3d says that the GPU channel is lost; the driver gives no reason",
                who);
        return;
    }
    /* The ioctls, which give the same answer each time: libnx's
       nvGpuChannelGetErrorNotification waits for the error event first, and
       deko3d's own check has cleared that. */
    NvNotification n = {0};
    NvError e = {0};
    const Result rn = nvioctlChannel_GetErrorNotification(ch->base.fd, &n);
    const Result re = nvioctlChannel_GetErrorInfo(ch->base.fd, &e);
    const u32 *const w = e.info;
    O2N_ERR("NVN: %s: its GPU channel died: error 0x%x type %u info %08x %08x %08x %08x %08x %08x "
            "%08x %08x; notification 0x%x (status 0x%x, info32 %u, info16 %u)",
            who, re, e.type, w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], rn, n.status, n.info32,
            n.info16);
    if (R_FAILED(re)) {
        return;
    }
    switch (e.type) {
    case 1:
        page_fault_log(who, &e);
        break;
    case 2:
        O2N_ERR("NVN: %s: the GPU refused a method: [%04x:%03x] = 0x%08x (irq 0x%08x)", who, w[4],
                (w[1] & 0xffff) / 4, w[3], w[0]);
        break;
    case 4:
        O2N_ERR("NVN: %s: a GPU timeout: a shader or command took too long", who);
        break;
    default: /* The line above has the type. */
        break;
    }
}

/* What a notification says when there is no error info, or none with a type:
   0 nothing, 0x100 an error it does not name. */
static int notified_error(const NvNotification *n, bool named)
{
    if (!n->status) {
        return 0;
    }
    return named && n->info32 ? (int)n->info32 : 0x100;
}

/* Asks the driver, with the ioctls described at gpu_channel_log, what went
   wrong on the channel of queue qi. The answer is 0 for nothing and -1 if it
   cannot be read. Otherwise it is an NvError type (page fault 1, method error
   2, timeout 4); when there is no error info it is the type out of the
   notification (idle timeout 8, MMU fault 31, PBDMA error 32), and 0x100 if
   that is missing too. */
static int channel_error(uint32_t qi)
{
    NvNotification n = {0};
    NvError e = {0};
    const NvGpuChannel *const ch = channel_of(g_nvn.queues[qi].q);
    if (!ch) {
        ONCE("NVN: queue %u: it is in its error state, but its GPU channel could not be found",
             qi + 1);
        return -1;
    }
    const Result told = nvioctlChannel_GetErrorNotification(ch->base.fd, &n);
    if (R_FAILED(told)) {
        ONCE("NVN: queue %u: could not read what its GPU channel says about the error (0x%x)",
             qi + 1, told);
        return -1;
    }
    const Result asked = nvioctlChannel_GetErrorInfo(ch->base.fd, &e);
    if (R_FAILED(asked)) { /* 0x275c (IoctlFailed) happens */
        ONCE("NVN: queue %u: its GPU channel gives no details (0x%x); from the notification: "
             "status 0x%x, info32 %u, info16 %u",
             qi + 1, asked, n.status, n.info32, n.info16);
        return notified_error(&n, true);
    }
    return e.type ? (int)e.type : notified_error(&n, false);
}

/* --- how far the GPU got */

/* Counted back from seq (1: the list before it): the newest list from `from`
   to `to` back that the GPU passed; 0: none. A list with no report counts as
   not passed. */
static uint32_t back_to_passed(const QueueRing *r, uint32_t seq, uint32_t from, uint32_t to)
{
    for (uint32_t back = from; back <= to && back <= seq; back++) {
        if (list_passed(r, seq - back) == 1) {
            return back;
        }
    }
    return 0;
}

/* The newest list before seq that the GPU passed; ~0: none known. */
static uint32_t newest_passed(const QueueRing *r, uint32_t seq)
{
    const uint32_t back = back_to_passed(r, seq, 1, PROG_N);
    return back ? seq - back : ~0u;
}

/* The queue's last 16 lists, the newest first: their records, and the GPU's
   report on each with its raw timestamp. */
static void list_table_log(uint32_t qi, const QueueRing *r, bool in_submit)
{
    for (uint32_t back = 1; back <= 16 && back <= r->seq; back++) {
        const uint32_t s = r->seq - back, i = s % PROG_N;
        const volatile ProgSlot *const reports = r->reports.cpu;
        const uint64_t first = s ? r->lists[(s - 1) % PROG_N].last_rec + 1 : 1;
        const int passed = list_passed(r, s);
        O2N_ERR("NVN: queue %u: in list %u are the records %lu-%lu: %s (its report slot %s, "
                "timestamp 0x%lx)%s",
                qi + 1, s, UL(first), UL(r->lists[i].last_rec),
                passed == 1 ? "the GPU passed it" : passed == 0 ? "not passed" : "not known",
                r->lists[i].reports ? "armed" : "not armed", UL(reports ? reports[i].ts : 0),
                in_submit && back == 1 ? " (not sent yet)" : "");
    }
}
