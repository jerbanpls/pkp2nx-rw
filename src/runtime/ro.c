/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include <sys/stat.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <malloc.h>
#include <errno.h>

#include "o2n/util.h"
#include "o2n/nro.h"
#include "o2n/log.h"
#include "o2n/loader.h"
#include "o2n/ipc.h"
#include "o2n/heapalias.h"
#include "o2n/gfx.h"
#include "o2n/gate.h"
#include "o2n/gamelog.h"
#include "o2n/config.h"

#define SAVE_CHUNK    (1u << 20) /* written at once by op_save */
#define CODE_GUARD    0x10000u
#define RO_TIMEOUT_MS 30000u     /* for the service thread to answer */

static uint32_t g_plain_logged;
static O2nRo g_ro; /* the modules and NRRs, and what each module gets */

static uint32_t op_commit(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    return o2n_gate_commit(addr, size);
}

static void op_hold(void *ctx, uint64_t a, uint64_t a_size, uint64_t b, uint64_t b_size) {
    (void)ctx;
    o2n_gate_hold(a, a_size, b, b_size);
}

static bool op_plain(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    uint64_t end = addr + size;
    for (uint64_t at = addr; at < end; ) {
        MemoryInfo mi;
        u32 pi = 0;
        memset(&mi, 0, sizeof(mi));
        if (R_FAILED(svcQueryMemory(&mi, &pi, at))) return false;
        bool type_ok = (mi.type == 0x05u) ||
                       (mi.type == MemType_ModuleCodeMutable && o2n_heap_inside(at, 1u));
        if (!type_ok || mi.perm != Perm_Rw || mi.attr != 0u) {
            if (g_plain_logged++ < 4u) {
                O2N_ERR("ldr:ro: 0x%lx: memory 0x%lx..0x%lx has state 0x%x, perm %u, attr 0x%x; a module's memory must be plain read-write (0x5, 3, 0)",
                        (unsigned long)at, (unsigned long)mi.addr,
                        (unsigned long)(mi.addr + mi.size), mi.type, mi.perm, mi.attr);
            }
            return false;
        }
        at = mi.addr + mi.size; /* the next memory block */
    }
    return true;
}

static bool op_readable(void *ctx, uint64_t addr, uint64_t size) {
    (void)ctx;
    return o2n_gate_readable(addr, size);
}

static void op_sha256(void *ctx, const void *data, uint64_t size, uint8_t out[32]) {
    (void)ctx;
    sha256CalculateHash(out, data, size);
}

static void *op_alloc(void *ctx, uint64_t size) {
    (void)ctx;
    void *p = memalign(0x1000u, (size_t)size);
    if (p) {
        memset(p, 0, (size_t)size);
        return p;
    }
    struct mallinfo mi = mallinfo();
    O2N_ERR("ldr:ro: no 0x%lx bytes in the runtime heap for a patch area (%lu KiB in use, %lu KiB free in the arena)",
            (unsigned long)size, (unsigned long)(mi.uordblks >> 10),
            (unsigned long)(mi.fordblks >> 10));
    return NULL;
}

static void op_release(void *ctx, void *p) {
    (void)ctx;
    free(p);
}

static void op_lock(void *ctx, bool on) {
    (void)ctx;
    if (on) virtmemLock();
    else virtmemUnlock();
}

static uint64_t op_find(void *ctx, uint64_t size) {
    (void)ctx;
    return (uint64_t)(uintptr_t)virtmemFindCodeMemory((size_t)size, CODE_GUARD);
}

static uint32_t op_map(void *ctx, uint64_t dst, uint64_t src, uint64_t size) {
    (void)ctx;
    uint32_t rc = 0u;
    Handle self = o2n_loader_self(&rc);
    if (!self) return rc;
    uint64_t from = o2n_heap_lend(src, size, &rc);
    if (!from) return rc;
    rc = svcMapProcessCodeMemory(self, dst, from, size);
    if (rc && from != src) o2n_heap_reshow(src, size);
    return rc;
}

static uint32_t op_unmap(void *ctx, uint64_t dst, uint64_t src, uint64_t size) {
    (void)ctx;
    uint32_t rc = 0u;
    Handle self = o2n_loader_self(&rc);
    if (!self) return rc;
    uint64_t from = o2n_heap_b(src);
    rc = svcUnmapProcessCodeMemory(self, dst, from, size);
    if (!rc && from != src) o2n_heap_reshow(src, size);
    return rc;
}

static uint32_t op_protect(void *ctx, uint64_t addr, uint64_t size, uint32_t perm) {
    (void)ctx;
    uint32_t rc = 0u;
    Handle self = o2n_loader_self(&rc);
    return self ? svcSetProcessMemoryPermission(self, addr, size, perm) : rc;
}

/* The parts of op_save's names; false if one does not fit. */
static bool save_paths(const char *bid, char dir[O2N_PATH_MAX], char path[O2N_PATH_MAX],
                       char part[O2N_PATH_MAX]) {
    const char *game = o2n_nvn_game_dir();
    if (game[0] == '\0')
        return false;
    int n = snprintf(dir, O2N_PATH_MAX, "%s/%s", game, O2N_MODULE_DIR);
    if (n < O2N_PATH_MAX)
        n = snprintf(path, O2N_PATH_MAX, "%s/%s.nro", dir, bid);
    if (n < O2N_PATH_MAX)
        n = snprintf(part, O2N_PATH_MAX, "%s.part", path);
    return n < O2N_PATH_MAX;
}

/* Writes the module to part, then gives it its name. Returns the bytes on the
   card, size only if all went well; *e: errno if not. */
static uint64_t save_write(const char *part, const char *path, const uint8_t *img,
                           uint64_t size, int *e) {
    uint64_t done = 0;
    FILE *fp = fopen(part, "wb");
    *e = errno;
    if (fp) {
        for (size_t w = 1u; w != 0u && done < size; done += w) {
            const uint64_t left = size - done;
            w = fwrite(img + done, 1u, left < SAVE_CHUNK ? left : SAVE_CHUNK, fp);
            if (w == 0u)
                *e = errno;
        }
        /* What was buffered may fail only now. */
        if (fclose(fp) != 0 && done == size) {
            *e = errno;
            done = 0;
        }
    }
    if (done == size) {
        remove(path); /* rename does not replace a file on the SD card */
        if (rename(part, path) != 0) {
            *e = errno;
            done = 0;
        }
    }
    if (done != size)
        remove(part);
    return done;
}

static void op_save(void *ctx, const void *img, uint64_t size,
                    const uint8_t build_id[32], const char *name) {
    (void)ctx;
    char bid[33];
    o2n_build_id_hex(build_id, bid);
    char dir[O2N_PATH_MAX], path[O2N_PATH_MAX], part[O2N_PATH_MAX];
    if (!save_paths(bid, dir, path, part)) {
        O2N_ERR("ldr:ro: %s (build %s) is not saved: no game folder, or its path is too long",
                name, bid);
        return;
    }
    struct stat st;
    if (stat(path, &st) == 0 && (uint64_t)st.st_size == size) return; /* it was before */

    const uint64_t t0 = armGetSystemTick();
    if (mkdir(dir, 0777) != 0 && errno != EEXIST) {
        O2N_ERR("ldr:ro: %s (build %s) is not saved: making %s failed (errno %d)",
                name, bid, dir, errno);
        return;
    }
    int e = 0;
    const uint64_t done = save_write(part, path, (const uint8_t *)img, size, &e);
    if (done != size) {
        O2N_ERR("ldr:ro: %s (build %s) is not saved: writing %s stopped after %lu of %lu bytes (errno %d); the PC shader extractor reads it (sdftp.py pull-modules)",
                name, bid, path, (unsigned long)done, (unsigned long)size, e);
        return;
    }
    unsigned long ms = (unsigned long)(armTicksToNs(armGetSystemTick() - t0) / 1000000ull);
    O2N_INFO("module saved: %s build %s, %lu.%lu MiB in %lu ms -> %s (sdftp.py pull-modules copies it to the PC for the shader extractor)",
             name, bid, (unsigned long)(size >> 20),
             (unsigned long)(((size & 0xFFFFFu) * 10u) >> 20), ms, path);
}

static const O2nRoOps k_ops = {
    .ctx = NULL,
    .commit = op_commit,
    .hold = op_hold,
    .plain = op_plain,
    .readable = op_readable,
    .sha256 = op_sha256,
    .alloc = op_alloc,
    .release = op_release,
    .lock = op_lock,
    .find = op_find,
    .map = op_map,
    .unmap = op_unmap,
    .protect = op_protect,
    .save = op_save,
};

static void gate_name(const char *name, uint64_t start, uint64_t end) {
    uint32_t n = __atomic_load_n(&g_o2n_gate.module_count, __ATOMIC_ACQUIRE);
    O2nGateModule *gm = NULL;
    for (uint32_t k = 0; k < n; k++) {
        if (__atomic_load_n(&g_o2n_gate.modules[k].end, __ATOMIC_ACQUIRE) == 0u) {
            gm = &g_o2n_gate.modules[k];
            break;
        }
    }
    if (!gm) {
        if (n >= O2N_GATE_MAX_MODULES) {
            O2N_INFO("ldr:ro: no room to name %s in the log (%u modules)",
                     name, O2N_GATE_MAX_MODULES);
            return;
        }
        gm = &g_o2n_gate.modules[n];
        gm->end = 0u;
        __atomic_store_n(&g_o2n_gate.module_count, n + 1u, __ATOMIC_RELEASE);
    }
    gm->start = start;
    o2n_strlcpy(gm->name, name, sizeof(gm->name));
    __atomic_store_n(&gm->end, end, __ATOMIC_RELEASE); /* it counts from here on */
}

/* All of it that is in [start, end): the module and its patch area. */
static void gate_unname(uint64_t start, uint64_t end) {
    const uint32_t n = __atomic_load_n(&g_o2n_gate.module_count, __ATOMIC_ACQUIRE);
    for (O2nGateModule *gm = g_o2n_gate.modules; gm < g_o2n_gate.modules + n; gm++) {
        if (gm->start >= start && gm->end <= end && gm->end != 0u)
            __atomic_store_n(&gm->end, 0u, __ATOMIC_RELEASE);
    }
}

static uint32_t load(O2nIpcRoReq *q) {
    char err[200] = "";
    O2nRoLoadInfo info;
    memset(&info, 0, sizeof(info));
    uint64_t t0 = armGetSystemTick();
    uint32_t rc = o2n_ro_map(&g_ro, &k_ops, q->arg[0], q->arg[1], q->arg[2], q->arg[3],
                             &q->out, &info, err, sizeof(err));
    unsigned long ms = (unsigned long)(armTicksToNs(armGetSystemTick() - t0) / 1000000ull);
    if (rc) {
        O2N_ERR("ldr:ro: loading the module at 0x%lx (0x%lx bytes, bss 0x%lx bytes at 0x%lx) failed after %lu ms: %s -> 0x%x",
                (unsigned long)q->arg[0], (unsigned long)q->arg[1],
                (unsigned long)q->arg[3], (unsigned long)q->arg[2], ms, err, rc);
        return rc;
    }
    /* Named in the log and in backtraces: the module, and its patch area. */
    const O2nRoModule *m = &g_ro.mod[info.slot];
    const uint64_t module_end = m->base + m->nro_size + m->bss_size;
    char patch_name[12], bid[33];
    gate_name(m->name, m->base, module_end);
    o2n_snprintf(patch_name, sizeof(patch_name), "%s.patch", m->name);
    gate_name(patch_name, m->start, m->base);
    o2n_build_id_hex(m->build_id, bid);
    const O2nRewriteStats *st = &info.st;
    const unsigned long data_size = (unsigned long)(m->nro_size - m->text_size - m->ro_size);
    O2N_INFO_LONG("ldr:ro: %s build %s from 0x%lx (0x%lx bytes; text 0x%lx, ro 0x%lx, data 0x%lx; bss 0x%lx bytes from 0x%lx): its SHA-256 is in a registered NRR; ret_pac %u nop %u rcpc %u lse %u svc %u tick %u; patch area 0x%lx bytes, %lu words used; %d hook(s); %d game_log/probe(s); %d profile patch(es); %u map retr%s; %lu ms",
                  m->name, bid, (unsigned long)m->nro_src, (unsigned long)m->nro_size,
                  (unsigned long)m->text_size, (unsigned long)m->ro_size, data_size,
                  (unsigned long)m->bss_size, (unsigned long)m->bss_src,
                  st->sites[O2N_SITE_RET_PAC], st->sites[O2N_SITE_NOP],
                  st->sites[O2N_SITE_RCPC], st->sites[O2N_SITE_LSE],
                  st->sites[O2N_SITE_SVC], st->sites[O2N_SITE_TICK],
                  (unsigned long)m->patch_size, (unsigned long)info.patch_used,
                  info.hooks, info.entries, info.patches,
                  info.map_retries, info.map_retries == 1u ? "y" : "ies", ms);
    O2N_INFO("mapped %-8s at 0x%lx (patch area at 0x%lx)",
             m->name, (unsigned long)m->base, (unsigned long)m->start);
    return 0u;
}

static uint32_t unload(uint64_t base) {
    /* o2n_ro_unmap forgets where it was. */
    uint64_t start = 0, end = 0;
    for (const O2nRoModule *m = g_ro.mod; m < g_ro.mod + O2N_RO_MAX_NRO && !end; m++) {
        if (m->base == base) {
            start = m->start;
            end = m->base + m->nro_size + m->bss_size;
        }
    }
    char err[160] = "";
    int slot = 0;
    const uint32_t rc = o2n_ro_unmap(&g_ro, &k_ops, base, &slot, err, sizeof(err));
    if (rc) {
        O2N_ERR("ldr:ro: unloading the module at 0x%lx: %s -> 0x%x", (unsigned long)base, err, rc);
        return rc;
    }
    gate_unname(start, end);
    O2N_INFO("ldr:ro: the module at 0x%lx is unloaded; its memory is the game's again",
             (unsigned long)base);
    return 0u;
}

static uint32_t register_nrr(uint64_t at, uint64_t size) {
    char err[160] = ""; /* what it holds, if it is good */
    const uint32_t rc = o2n_ro_register(&g_ro, &k_ops, at, size, err, sizeof(err));
    if (rc == 0u)
        O2N_INFO("ldr:ro: NRR at 0x%lx (0x%lx bytes) registered: %s",
                 (unsigned long)at, (unsigned long)size, err);
    else
        O2N_ERR("ldr:ro: registering the NRR at 0x%lx (0x%lx bytes): %s -> 0x%x",
                (unsigned long)at, (unsigned long)size, err, rc);
    return rc;
}

/* The commands of the game's ldr:ro session, on the service thread: 0 loads a
   module, 1 unloads it, 2 and 10 register an NRR, 3 takes one back. */
static uint32_t serve(void *ctx) {
    O2nIpcRoReq *q = (O2nIpcRoReq *)ctx;
    uint32_t rc = O2N_IPC_RC_UNKNOWN_COMMAND;
    if (q->cmd == 0u) {
        rc = load(q);
    } else if (q->cmd == 1u) {
        rc = unload(q->arg[0]);
    } else if (q->cmd == 2u || q->cmd == 10u) {
        rc = register_nrr(q->arg[0], q->arg[1]);
    } else if (q->cmd == 3u) {
        rc = o2n_ro_unregister(&g_ro, q->arg[0]);
        O2N_INFO("ldr:ro: unregistering the NRR at 0x%lx -> 0x%x",
                 (unsigned long)q->arg[0], rc);
    }
    return rc;
}

void o2n_ro_setup(const O2nRewriteOptions *opt) {
    g_ro = (O2nRo){.opt = *opt, .hooks = g_o2n_gfx_hooks, .hook_count = g_o2n_gfx_hook_count};
    o2n_ipc_set_ro(serve, o2n_gfx_run, RO_TIMEOUT_MS);
}

void o2n_ro_set_entries(const O2nPatch *game_log, uint32_t game_log_count,
                        const O2nPatch *probe, uint32_t probe_count) {
    g_ro.probe_target = (uint64_t)(uintptr_t)o2n_probe_entry;
    g_ro.probe_count = probe_count;
    g_ro.probe = probe;
    g_ro.game_log_target = (uint64_t)(uintptr_t)o2n_game_log_entry;
    g_ro.game_log_count = game_log_count;
    g_ro.game_log = game_log;
}

void o2n_ro_set_patches(const O2nPatch *patches, uint32_t count,
                        O2nPatchTextFn text, void *ctx) {
    /* text finds a patch's place in the module's code. */
    g_ro.text_ctx = ctx;
    g_ro.text = text;
    g_ro.patch_count = count;
    g_ro.patches = patches;
}
