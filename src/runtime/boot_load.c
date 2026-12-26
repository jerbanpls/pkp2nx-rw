/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game from the SD card into the heap: its folder and what its program asks
   for, then its modules, unpacked one after the other, with room behind them
   for the patch area, the main thread's stack and the recording buffer. */

#include "boot_priv.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/loader.h"
#include "o2n/nso.h"
#include "o2n/romfs_expect.h"
#include "o2n/player.h"

#define STACK_DEFAULT 0x100000

/* --- files -------------------------------------------------------------------- */

/* Room for size bytes, filled from where fd stands. */
static uint8_t *read_part(int fd, size_t size)
{
    uint8_t *data = malloc(size);
    size_t have = 0;
    while (data && have < size) {
        const ssize_t got = read(fd, data + have, size - have);
        if (got <= 0) {
            free(data);
            data = NULL;
        } else {
            have += (size_t)got;
        }
    }
    return data;
}

/* Not through stdio, whose buffer would cut the read in requests of 1 KiB. */
uint8_t *boot_read_file(const char *path, size_t *len, size_t limit)
{
    struct stat st;
    uint8_t *data = NULL;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return NULL;
    }
    if (fstat(fd, &st) == 0 && st.st_size > 0) {
        *len = (size_t)st.st_size;
        data = read_part(fd, limit && limit < *len ? limit : *len);
    }
    close(fd);
    return data;
}

/* --- the dump ---------------------------------------------------------------- */

/* A file of the game's program, or its first bytes; says so if it cannot. */
static uint8_t *read_exefs(const char *name, size_t *len, size_t limit)
{
    char path[O2N_PATH_MAX + 32];
    const int chars = snprintf(path, sizeof(path), "%s/%s", g_boot.dump.exefs, name);
    uint8_t *data = chars < (int)sizeof(path) ? boot_read_file(path, len, limit) : NULL;
    if (!data) {
        boot_fail("cannot read %s", path);
    }
    return data;
}

/* A copy that stopped part way is told now (o2n/romfs_expect.h), before the
   game ends itself at a missing file. The data belongs beside the program: if a
   copy to there began, another version's data must not stand in for it. */
static bool check_romfs(void)
{
    const O2nDump *dump = &g_boot.dump;
    char beside[O2N_PATH_MAX], why[200];
    if (o2n_dump_mixed(dump)) {
        O2N_ERR("program of version %u, data of version %u", dump->exefs_version,
                dump->romfs_version);
        return boot_fail("The files on the SD card are of two versions of the game.\nCopy the "
                         "game again with Copy to the Console in the PKP2NX app on your PC.");
    }
    snprintf(beside, sizeof(beside), "%.*s/romfs",
             (int)(strrchr(dump->exefs, '/') - dump->exefs), dump->exefs);
    return ((strcmp(beside, dump->romfs) == 0 ||
             o2n_romfs_expect_check(beside, why, sizeof(why))) &&
            o2n_romfs_expect_check(dump->romfs, why, sizeof(why))) ||
           boot_fail("%s", why);
}

/* The add-ons a copy began with have such a list beside their data, too, which
   also shows a folder that never came. Others are as they were found. */
static bool check_add_ons(void)
{
    char path[O2N_PATH_MAX + 320], why[200] = "";
    snprintf(path, sizeof(path), "%s/aoc", g_boot.dir);
    DIR *dir = opendir(path);
    bool whole = true;
    for (struct dirent *de; dir && whole && (de = readdir(dir)) != NULL;) {
        const int chars = snprintf(path, sizeof(path), "%s/aoc/%s/romfs", g_boot.dir, de->d_name);
        whole = de->d_name[0] == '.' || chars >= (int)sizeof(path) ||
                o2n_romfs_expect_check(path, why, sizeof(why));
    }
    if (dir) {
        closedir(dir);
    }
    if (!whole) {
        O2N_ERR("add-on content %s: %s", path, why);
    }
    return whole || boot_fail("The add-on content (DLC) on the SD card is incomplete.\nCopy the "
                              "game again with Copy to the Console in the PKP2NX app on your PC.");
}

static void log_npdm(const O2nNpdm *np)
{
    O2N_INFO("main.npdm: %s, title %016lx, for %s, %s-bit, address space type %u; main thread: priority %u, core %u, stack "
             "0x%x; priorities %u to %u, cores %u to %u; system resource 0x%x",
             np->name, LU(np->program_id), np->switch2 ? "Switch 2" : "Switch 1",
             np->is_64bit ? "64" : "32", np->address_space,
             np->main_priority, np->main_core, np->main_stack_size,
             np->highest_priority, np->lowest_priority, np->min_core,
             np->max_core, np->system_resource);
}

/* What the game's program asks for: its main thread, its address space. */
static bool read_npdm(void)
{
    char why[128];
    size_t len;
    uint8_t *data = read_exefs("main.npdm", &len, 0);
    if (!data) {
        return false;
    }
    const int bad = o2n_npdm_parse(data, len, &g_boot.npdm, why, sizeof(why));
    free(data);
    if (bad) {
        return boot_fail("main.npdm: %s", why);
    }
    log_npdm(&g_boot.npdm);
    return g_boot.npdm.is_64bit || boot_fail("32-bit programs are not supported");
}

bool boot_main_id(const char *game_dir, uint8_t id[32])
{
    O2nDump dump;
    O2nNsoHeader header;
    char why[128], path[O2N_PATH_MAX + 32];
    size_t len = 0;
    if (o2n_dump_discover(game_dir, &dump, why, sizeof(why)) != 0) {
        return false;
    }
    snprintf(path, sizeof(path), "%s/main", dump.exefs);
    uint8_t *head = boot_read_file(path, &len, O2N_NSO_HEADER_SIZE);
    const size_t have = len < O2N_NSO_HEADER_SIZE ? len : O2N_NSO_HEADER_SIZE;
    const bool good = head && o2n_nso_parse(head, have, len, &header, why, sizeof(why)) == 0;
    free(head);
    if (good) {
        memcpy(id, header.module_id, sizeof(header.module_id));
    }
    return good;
}

bool boot_find_game(void)
{
    const O2nDump *dump = &g_boot.dump;
    snprintf(g_boot.dir, sizeof(g_boot.dir), "%s/%s", O2N_GAMES_DIR, g_boot.game);
    g_o2n_gfx.game_dir = g_boot.dir; /* where the shader pack is */
    if (o2n_dump_discover(g_boot.dir, &g_boot.dump, g_boot.err, g_boot.errsz) != 0) {
        O2N_ERR("boot failed: %s", g_boot.err);
        return false;
    }
    O2N_INFO("exefs %s (version %u)", dump->exefs, dump->exefs_version);
    O2N_INFO("romfs %s (version %u)%s", dump->romfs[0] ? dump->romfs : "(none)",
             dump->romfs_version,
             dump->romfs[0] && dump->romfs_version != dump->exefs_version
                 ? ": the base game's, because the update has no data of its own"
                 : "");
    return check_romfs() && check_add_ons() && read_npdm();
}

/* --- the modules, in the heap ------------------------------------------------- */

static bool lay_out_modules(void)
{
    for (uint32_t k = 0; k < g_boot.dump.module_count; k++) {
        const char *name = g_boot.dump.modules[k];
        O2nNsoHeader header;
        char why[128];
        size_t len;
        uint8_t *head = read_exefs(name, &len, O2N_NSO_HEADER_SIZE);
        if (!head) {
            return false;
        }
        const size_t have = len < O2N_NSO_HEADER_SIZE ? len : O2N_NSO_HEADER_SIZE;
        const bool good = o2n_nso_parse(head, have, len, &header, why, sizeof(why)) == 0;
        free(head);
        if (!good) {
            return boot_fail("%s: %s", name, why);
        }
        if (!o2n_layout_add(&g_boot.lay, name, &header)) {
            return boot_fail("%s: too many modules", name);
        }
    }
    return true;
}

/* From the card to its place in the heap. */
static bool unpack_module(const O2nModuleLayout *ml)
{
    char why[128];
    size_t len;
    uint8_t *file = read_exefs(ml->name, &len, 0);
    if (!file) {
        return false;
    }
    const int bad = o2n_nso_load(&ml->hdr, file, len, boot_image(ml), ml->size, why, sizeof(why));
    free(file);
    return !bad || boot_fail("%s: %s", ml->name, why);
}

/* Unpacks a module and adds the words that the rewriter will need for it. */
static bool load_module(const O2nModuleLayout *ml, uint64_t *patch_words)
{
    O2nRewriteStats found;
    char id[33];
    const u64 begun = armGetSystemTick();
    if (!unpack_module(ml)) {
        return false;
    }
    o2n_rewrite_scan((const uint32_t *)(const void *)boot_image(ml),
                     ml->hdr.seg[0].size / sizeof(uint32_t), &g_boot.opt, &found);
    o2n_build_id_hex(ml->hdr.module_id, id);
    const uint32_t *sites = found.sites;
    O2N_INFO("%-8s %s at +0x%lx, 0x%lx bytes; to rewrite: %u pac, %u nop, %u rcpc, %u lse, "
             "%u svc, %u tick (%lu ms)",
             ml->name, id, LU(ml->offset), LU(ml->size), sites[O2N_SITE_RET_PAC],
             sites[O2N_SITE_NOP], sites[O2N_SITE_RCPC], sites[O2N_SITE_LSE], sites[O2N_SITE_SVC],
             sites[O2N_SITE_TICK], LU(armTicksToNs(armGetSystemTick() - begun) / 1000000));
    if (found.unsupported) {
        return boot_fail("%s: %u instruction(s) the rewriter cannot translate; first %08x at "
                         "text+0x%x",
                         ml->name, found.unsupported, found.first_unsupported_insn,
                         found.first_unsupported_off);
    }
    o2n_logfile_pump();
    *patch_words += found.patch_words;
    return true;
}

/* The recording buffer ends the runtime's part of the heap, so the game's
   starts after it. The graphics service gives it to am once the game runs
   (gfx_service.c), when no cleanup can shrink the heap any more. */
static void reserve_recording(void)
{
    const uint64_t with = g_boot.extra + O2N_VIDEO_CAPTURE_BYTES;
    const Result rc = o2n_heap_set_extra(with);
    if (R_FAILED(rc)) {
        O2N_ERR("video_capture: no 0x%lx bytes of heap for the recording buffer (0x%x); it is "
                "off",
                LU(O2N_VIDEO_CAPTURE_BYTES), rc);
        return;
    }
    g_boot.record = g_boot.src + g_boot.extra;
    g_boot.extra = with;
    O2N_INFO("video_capture: 0x%lx bytes of heap are kept for recordings",
             LU(O2N_VIDEO_CAPTURE_BYTES));
}

/* Unpacks all of them into heap of their own, and says how many words the patch
   area needs. */
static bool fill_modules(uint64_t bytes, uint64_t *patch_words)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    g_boot.extra = O2N_ALIGN_UP(bytes, O2N_HEAP_ALIGN);
    const Result rc = o2n_heap_set_extra(g_boot.extra);
    if (R_FAILED(rc)) {
        return boot_fail("heap for 0x%lx bytes of modules: 0x%x", LU(g_boot.extra), rc);
    }
    g_boot.heap = true;
    g_boot.src = o2n_heap_at(O2N_LAUNCHER_HEAP);
    memset((void *)g_boot.src, 0, bytes);
    g_boot.opt.gate_entry = (uint64_t)(uintptr_t)&o2n_svc_trampoline;
    g_boot.opt.scale_ticks = g_boot.npdm.switch2;
    *patch_words = 0;
    for (const O2nModuleLayout *ml = lay->mod; ml < lay->mod + lay->count; ml++) {
        if (!load_module(ml, patch_words)) {
            return false;
        }
    }
    return boot_patch_words(patch_words);
}

/* The patch area follows the modules, and the main thread's stack follows it. */
static bool add_patch_area_and_stack(uint64_t used)
{
    const O2nArenaLayout *lay = &g_boot.lay;
    const uint32_t asked = g_boot.npdm.main_stack_size;
    g_boot.stack_src = g_boot.src + lay->total_size;
    g_boot.stack_size = O2N_ALIGN_UP(asked ? asked : STACK_DEFAULT, 0x1000);
    const uint64_t bytes = O2N_ALIGN_UP(lay->total_size + g_boot.stack_size, O2N_HEAP_ALIGN);
    if (bytes > g_boot.extra) {
        const Result rc = o2n_heap_set_extra(bytes);
        if (R_FAILED(rc)) {
            return boot_fail("heap for patch area and stack (0x%lx bytes): 0x%x", LU(bytes), rc);
        }
        g_boot.extra = bytes;
    }
    memset((void *)(g_boot.src + used), 0, bytes - used);
    return true;
}

/* In two steps: how much the patch area takes shows only in the code. */
bool boot_load_modules(void)
{
    O2nArenaLayout *lay = &g_boot.lay;
    uint64_t patch_words;
    if (!lay_out_modules()) {
        return false;
    }
    boot_log_memory("before load");
    o2n_logfile_pump();

    const uint64_t modules = lay->total_size; /* so far */
    if (!fill_modules(modules, &patch_words)) {
        return false;
    }
    o2n_layout_finish(lay, patch_words);
    if (!add_patch_area_and_stack(modules)) {
        return false;
    }
    if (g_boot.cfg->video_capture) {
        reserve_recording();
    }
    O2N_INFO("arena 0x%lx bytes (patch area 0x%lx at +0x%lx), stack 0x%lx", LU(lay->total_size),
             LU(lay->patch_size), LU(lay->patch_offset), LU(g_boot.stack_size));
    return true;
}
