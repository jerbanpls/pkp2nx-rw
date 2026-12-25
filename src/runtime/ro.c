/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Modules that the game loads while it runs: the answers to its session with
   ldr:ro. ipc_fs.c takes the request apart, src/common/nro.c decides about the
   module. Here is what these two need of the system, the module's name for the
   log and for backtraces, and a copy of the module on the SD card.

   All of it runs on the graphics service's thread, one request at a time, so
   the state needs no lock. A game thread waits for the answer and no picture is
   shown meanwhile: nothing here may wait for the game. */

#include <switch.h>

#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/config.h"
#include "o2n/gamelog.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/heapalias.h"
#include "o2n/ipc.h"
#include "o2n/loader.h"
#include "o2n/log.h"
#include "o2n/nro.h"
#include "o2n/util.h"
#include "word_lock.h"

#define LU(x) ((unsigned long)(x))

#define ANSWER_WITHIN_MS 30000u  /* what the game's thread waits at most */
#define FIND_GUARD       0x10000 /* unmapped on both sides of a module */
#define SAVE_WITHIN_MS   10000u  /* of that, what the copy on the card may take */
#define SAVE_PIECE       (1u << 20)
#define PART_SUFFIX      ".part"

/* What nro.c keeps. The parts that no boot changes are here from the start. */
static O2nRo g_ro = {
    .enter.game_log = (uintptr_t)&o2n_game_log_entry,
    .enter.probes = (uintptr_t)&o2n_probe_entry,
};

static uint64_t ms_since(u64 begun)
{
    return armTicksToNs(armGetSystemTick() - begun) / 1000000;
}

/* --- the game's memory ----------------------------------------------------------- */

static uint32_t sys_commit(O2nRoRange r)
{
    return o2n_gate_commit(r.addr, r.size);
}

static void sys_hold(O2nRoRange image, O2nRoRange bss)
{
    o2n_gate_hold(image.addr, image.size, bss.addr, bss.size);
}

static bool sys_readable(O2nRoRange r)
{
    return o2n_gate_readable(r.addr, r.size);
}

/* The heap shown as an alias is module code to the kernel, not heap. */
static bool is_heap(const MemoryInfo *block, uint64_t at)
{
    return block->type == MemType_Heap ||
           (block->type == MemType_ModuleCodeMutable && o2n_heap_inside(at, 1));
}

/* The kernel makes code only of plain memory, and its refusal would not say
   which part of the range was not. */
static bool sys_plain(O2nRoRange r)
{
    static uint32_t told;
    const uint64_t end = r.addr + r.size;
    MemoryInfo block;
    u32 page;
    for (uint64_t at = r.addr; at < end; at = block.addr + block.size) {
        if (R_FAILED(svcQueryMemory(&block, &page, at))) {
            return false;
        }
        if (is_heap(&block, at) && block.perm == Perm_Rw && block.attr == 0) {
            continue;
        }
        if (told < 4) {
            told++;
            O2N_ERR("ldr:ro: 0x%lx: memory 0x%lx..0x%lx has state 0x%x, perm %u, attr 0x%x; a "
                    "module's memory must be plain read-write (0x5, 3, 0)",
                    LU(at), LU(block.addr), LU(block.addr + block.size), block.type, block.perm,
                    block.attr);
        }
        return false;
    }
    return true;
}

/* --- memory of our own, and the helpers ------------------------------------------ */

static void sys_digest(O2nRoRange r, uint8_t out[32])
{
    /* with the processor's SHA instructions */
    sha256CalculateHash(out, (const void *)(uintptr_t)r.addr, r.size);
}

/* For code of ours: whole pages, because it is mapped, and nothing old in it. */
static void *sys_code_pages(uint64_t size)
{
    void *pages = memalign(O2N_RO_PAGE, size);
    if (pages) {
        return memset(pages, 0, size);
    }
    const struct mallinfo heap = mallinfo();
    O2N_ERR("ldr:ro: no 0x%lx bytes in the runtime heap for a patch area (%lu KiB in use, %lu KiB "
            "free in the arena)",
            LU(size), LU(heap.uordblks) / 1024, LU(heap.fordblks) / 1024);
    return NULL;
}

/* --- mapping --------------------------------------------------------------------- */

/* Held from the search to the mapping: no other thread of ours may take the range
   between. */
static void sys_claim(void)
{
    virtmemLock();
}

static void sys_settle(void)
{
    virtmemUnlock();
}

static uint64_t sys_room(uint64_t size)
{
    return (uint64_t)(uintptr_t)virtmemFindCodeMemory(size, FIND_GUARD);
}

/* With the heap shown twice, the kernel takes the memory where it really lies
   (`from`), and it must not be shown to the game as long as it is code. */
static void show_again(uint64_t src, uint64_t from, uint64_t size)
{
    if (from != src) {
        const uint32_t rc = o2n_heap_reshow(src, size);
        if (rc) {
            O2N_ERR("ldr:ro: 0x%lx bytes of the game's heap at 0x%lx cannot be shown to it again: "
                    "0x%x; the game will crash when it uses them",
                    LU(size), LU(src), rc);
        }
    }
}

static uint32_t sys_show(O2nRoAlias a)
{
    Handle self;
    uint32_t rc = o2n_own_process(&self);
    if (!self) {
        return rc;
    }
    const O2nHeapHidden lent = o2n_heap_lend(a.src.addr, a.src.size);
    const uint64_t from = lent.at;
    rc = lent.rc;
    if (from) {
        rc = svcMapProcessCodeMemory(self, a.dst, from, a.src.size);
        if (R_FAILED(rc)) {
            show_again(a.src.addr, from, a.src.size);
        }
    }
    return rc;
}

static uint32_t sys_hide(O2nRoAlias a)
{
    const uint64_t from = o2n_heap_b(a.src.addr);
    Handle self;
    uint32_t rc = o2n_own_process(&self);
    if (self) {
        rc = svcUnmapProcessCodeMemory(self, a.dst, from, a.src.size);
        if (R_SUCCEEDED(rc)) {
            show_again(a.src.addr, from, a.src.size);
        }
    }
    return rc;
}

static uint32_t sys_protect(O2nRoRange r, uint32_t perm)
{
    Handle self;
    const uint32_t rc = o2n_own_process(&self);
    return self ? svcSetProcessMemoryPermission(self, r.addr, r.size, perm) : rc;
}

/* --- a copy on the SD card ------------------------------------------------------- */

/* A module's shaders are inside it, and only the running game has it unpacked:
   the PC's shader extractor works on this copy. No failure here may touch the
   load itself. */

typedef struct {
    char part[O2N_PATH_MAX];     /* the name while it is being written */
    char file[O2N_PATH_MAX];     /* its name once it is whole */
    size_t folder;               /* how much of these is the folder */
} CopyPath;

static bool copy_path(CopyPath *p, const char *id)
{
    const char *const base = g_o2n_gfx.game_dir; /* "": none */
    const int chars = snprintf(p->part, sizeof(p->part), "%s/%s/%s.nro" PART_SUFFIX, base,
                               O2N_MODULE_DIR, id);
    if (!*base || chars < 0 || (size_t)chars >= sizeof(p->part)) {
        return false;
    }
    o2n_strlcpy(p->file, p->part, (size_t)chars + 1 - strlen(PART_SUFFIX));
    p->folder = (size_t)(strrchr(p->file, '/') - p->file);
    return true;
}

/* In large pieces: each is one request to the card. Returns how much it took:
   on a card too slow for all of it in time, errno says ETIMEDOUT. */
static uint64_t write_pieces(int fd, const uint8_t *data, uint64_t size)
{
    const u64 begun = armGetSystemTick();
    uint64_t left = size;
    ssize_t put = 1;
    while (left && put > 0) {
        if (ms_since(begun) > SAVE_WITHIN_MS) {
            errno = ETIMEDOUT;
            break;
        }
        put = write(fd, data, left < SAVE_PIECE ? left : SAVE_PIECE);
        if (put > 0) {
            data += put;
            left -= (uint64_t)put;
        }
    }
    return size - left;
}

/* 0, or the errno of what failed first. The final name is given last, so a file
   that has it is whole, whenever the console was switched off. */
static int write_copy(const CopyPath *p, const void *data, uint64_t size, uint64_t *done)
{
    int why = 0;
    *done = 0;
    errno = EIO; /* for a write that ends early without a reason */
    const int fd = open(p->part, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) {
        why = errno;
    } else {
        *done = write_pieces(fd, data, size);
        if (*done < size) {
            why = errno;
        }
        if (close(fd) != 0 && !why) {
            why = errno;
        }
    }
    if (!why) {
        remove(p->file); /* on the SD card, rename does not replace */
        if (rename(p->part, p->file) != 0) {
            why = errno;
        }
    }
    if (why) {
        remove(p->part);
    }
    return why;
}

static void sys_save(const O2nRoModule *m)
{
    const void *const img = (const void *)(uintptr_t)m->nro_src;
    const uint64_t size = m->nro_size;
    const char *const name = m->name;
    CopyPath path;
    struct stat st;
    char id[33];
    uint64_t done;
    o2n_build_id_hex(m->build_id, id);
    if (!copy_path(&path, id)) {
        O2N_ERR("ldr:ro: %s (build %s) is not saved: the game's folder on the SD card is not known "
                "or its path is too long",
                name, id);
        return;
    }
    if (stat(path.file, &st) == 0 && (uint64_t)st.st_size == size) {
        return; /* from an earlier start */
    }
    const u64 begun = armGetSystemTick();
    path.file[path.folder] = 0;
    if (mkdir(path.file, 0777) != 0 && errno != EEXIST) {
        const int why = errno;
        O2N_ERR("ldr:ro: %s (build %s) is not saved: making %s failed (errno %d)", name, id,
                path.file, why);
        return;
    }
    path.file[path.folder] = '/';
    const int why = write_copy(&path, img, size, &done);
    if (why) {
        O2N_ERR("ldr:ro: no copy of %s (build %s) on the SD card: %s got %lu of its %lu bytes, then "
                "error %d (%s). The PC's shader extractor cannot do this module without the copy; "
                "the next start of the game tries again",
                name, id, path.file, LU(done), LU(size), why, strerror(why));
        return;
    }
    O2N_INFO("module saved: %s build %s, %lu.%lu MiB in %lu ms -> %s (sdftp.py pull-modules copies "
             "it to the PC for the shader extractor)",
             name, id, LU(size >> 20), LU((size & 0xFFFFF) * 10 >> 20), LU(ms_since(begun)),
             path.file);
}

static const O2nRoOps k_system = {
    .commit = sys_commit,
    .hold = sys_hold,
    .plain = sys_plain,
    .readable = sys_readable,
    .digest = sys_digest,
    .code_pages = sys_code_pages,
    .free_pages = free,
    .claim = sys_claim,
    .room = sys_room,
    .settle = sys_settle,
    .show = sys_show,
    .hide = sys_hide,
    .protect = sys_protect,
    .save = sys_save,
};

/* --- names for code addresses ---------------------------------------------------- */

/* Any thread reads the gate's list at any moment without a lock, a crashing one
   too. An entry with end 0 matches no address, so end is what switches one on
   and off: written last when it is filled, and first (and only) when it goes. */

static void name_code(uint64_t start, uint64_t end, const char *name)
{
    const uint32_t count = g_o2n_gate.module_count;
    uint32_t i = 0;
    while (i < count && g_o2n_gate.modules[i].end) {
        i++;
    }
    if (i >= O2N_GATE_MAX_MODULES) {
        O2N_INFO("ldr:ro: no room to name %s in the log (%u modules)", name, count);
        return;
    }
    O2nGateModule *entry = &g_o2n_gate.modules[i];
    if (i == count) {
        entry->end = 0; /* seen by no one before the count is raised */
        __atomic_store_n(&g_o2n_gate.module_count, count + 1, __ATOMIC_RELEASE);
    }
    entry->start = start;
    o2n_strlcpy(entry->name, name, sizeof(entry->name));
    __atomic_store_n(&entry->end, end, __ATOMIC_RELEASE);
}

/* The game's own modules lie elsewhere and keep their names. */
static void forget_names(uint64_t start, uint64_t end)
{
    for (uint32_t i = 0; i < g_o2n_gate.module_count; i++) {
        O2nGateModule *entry = &g_o2n_gate.modules[i];
        if (entry->end && entry->start >= start && entry->end <= end) {
            __atomic_store_n(&entry->end, 0, __ATOMIC_RELEASE);
        }
    }
}

/* --- the requests ---------------------------------------------------------------- */

static uint64_t end_of(const O2nRoModule *m)
{
    return m->base + m->nro_size + m->bss_size;
}

static void name_module(const O2nRoModule *m)
{
    char patch[sizeof(g_o2n_gate.modules[0].name)];
    o2n_strlcpy(patch, m->name, sizeof(patch));
    o2n_strlcat(patch, ".patch", sizeof(patch));
    name_code(m->base, end_of(m), m->name);
    name_code(m->start, m->base, patch);
}

static void log_module(const O2nRoModule *m, const O2nRoLoadInfo *info, uint64_t ms)
{
    const uint32_t *sites = info->st.sites;
    char id[33];
    o2n_build_id_hex(m->build_id, id);
    O2N_INFO_LONG("ldr:ro: %s build %s from 0x%lx (0x%lx bytes; text 0x%lx, ro 0x%lx, data 0x%lx; "
                  "bss 0x%lx bytes from 0x%lx): its SHA-256 is in a registered NRR; ret_pac %u nop "
                  "%u rcpc %u lse %u svc %u tick %u; patch area 0x%lx bytes, %lu words used; %d "
                  "hook(s); %d game_log/probe(s); %d profile patch(es); %u map retr%s; %lu ms",
                  m->name, id, LU(m->nro_src), LU(m->nro_size), LU(m->text_size), LU(m->ro_size),
                  LU(m->nro_size - m->text_size - m->ro_size), LU(m->bss_size), LU(m->bss_src),
                  sites[O2N_SITE_RET_PAC], sites[O2N_SITE_NOP], sites[O2N_SITE_RCPC],
                  sites[O2N_SITE_LSE], sites[O2N_SITE_SVC], sites[O2N_SITE_TICK],
                  LU(m->patch_size), LU(info->patch_used), info->hooks, info->entries,
                  info->patches, info->map_retries, info->map_retries == 1 ? "y" : "ies", LU(ms));
    /* As boot.c says it for the first modules: by these lines a reader finds
       code addresses. */
    O2N_INFO("mapped %-8s at 0x%lx (patch area at 0x%lx)", m->name, LU(m->base), LU(m->start));
}

/* arg: the module and its size, its zeroed memory and the size of that. */
static uint32_t load(O2nIpcRoReq *q)
{
    O2nRoLoadInfo did = {0};
    char why[200] = "";
    const u64 begun = armGetSystemTick();
    const uint32_t rc = o2n_ro_map(&g_ro, &k_system, q->arg[0], q->arg[1], q->arg[2], q->arg[3],
                                   &q->out, &did, why, sizeof(why));
    const uint64_t ms = ms_since(begun);
    if (rc) {
        O2N_ERR("ldr:ro: the module at 0x%lx (0x%lx bytes, and 0x%lx bytes of bss at 0x%lx) "
                "was refused after %lu ms: %s -> 0x%x",
                LU(q->arg[0]), LU(q->arg[1]), LU(q->arg[3]), LU(q->arg[2]), LU(ms), why, rc);
        return rc;
    }
    const O2nRoModule *const m = g_ro.mod + did.slot;
    name_module(m); /* the module's code runs as soon as the game has its answer */
    log_module(m, &did, ms);
    return 0;
}

static uint32_t unload(uint64_t base)
{
    char why[160] = "";
    int slot;
    /* Read now: the entry is empty once the module is gone. */
    struct { uint64_t start, end; } was = {0, 0};
    for (const O2nRoModule *m = g_ro.mod; m < g_ro.mod + O2N_RO_MAX_NRO; m++) {
        if (m->base == base) {
            was.start = m->start;
            was.end = end_of(m);
        }
    }
    const uint32_t rc = o2n_ro_unmap(&g_ro, &k_system, base, &slot, why, sizeof(why));
    if (rc) {
        O2N_ERR("ldr:ro: unloading the module at 0x%lx: %s -> 0x%x", LU(base), why, rc);
        return rc;
    }
    forget_names(was.start, was.end);
    O2N_INFO("ldr:ro: the module at 0x%lx is unloaded; the game has its buffers back", LU(base));
    return 0;
}

static uint32_t register_nrr(uint64_t addr, uint64_t size)
{
    char text[160] = "";
    const uint32_t rc = o2n_ro_register(&g_ro, &k_system, addr, size, text, sizeof(text));
    if (rc) {
        O2N_ERR("ldr:ro: registering the NRR at 0x%lx (0x%lx bytes): %s -> 0x%x", LU(addr),
                LU(size), text, rc);
    } else {
        O2N_INFO("ldr:ro: NRR at 0x%lx (0x%lx bytes) registered: %s", LU(addr), LU(size), text);
    }
    return rc;
}

static uint32_t unregister_nrr(uint64_t addr)
{
    const uint32_t rc = o2n_ro_unregister(&g_ro, addr);
    O2N_INFO("ldr:ro: unregistering the NRR at 0x%lx -> 0x%x", LU(addr), rc);
    return rc;
}

static uint32_t serve(void *request)
{
    O2nIpcRoReq *q = request;
    switch (q->cmd) {
    case 0:
        return load(q);
    case 1:
        return unload(q->arg[0]);
    case 2:
    case 10: /* the same with a process handle, which ipc_fs.c has dealt with */
        return register_nrr(q->arg[0], q->arg[1]);
    case 3:
        return unregister_nrr(q->arg[0]);
    default:
        return O2N_IPC_RC_UNKNOWN_COMMAND; /* ipc_fs.c lets none through as it is */
    }
}

uint32_t o2n_ro_answer(O2nIpcRoReq *q)
{
    /* Not the caller's own: an answer that comes too late is still written, and
       the caller's is on a stack that has moved on. Then no request follows. */
    static O2nIpcRoReq asked;
    static uint32_t one_at_a_time;
    word_lock_take(&one_at_a_time);
    uint32_t rc = O2N_RO_RC_INTERNAL;
    if (!o2n_gfx_stuck()) {
        asked = *q;
        rc = o2n_gfx_run(serve, &asked, ANSWER_WITHIN_MS);
        if (rc == 0) {
            q->out = asked.out;
        }
    }
    word_lock_drop(&one_at_a_time);
    return rc;
}

/* --- what every module gets, told once before the game runs ----------------------- */

void o2n_ro_setup(const O2nRoPlan *plan)
{
    /* Nothing is loaded or registered, whatever ran before. */
    memset(g_ro.lists, 0, sizeof(g_ro.lists));
    memset(g_ro.mod, 0, sizeof(g_ro.mod));
    g_ro.nids = 0;

    g_ro.by_name.at = g_o2n_gfx_sdk.hooks;
    g_ro.by_name.n = g_o2n_gfx_sdk.hook_count;
    g_ro.plan = *plan;
}
