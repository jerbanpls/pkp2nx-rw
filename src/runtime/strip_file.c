/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#include <switch.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "o2n/gate.h"
#include "o2n/log.h"
#include "o2n/strip_file.h"

/* Below the game's threads: a picture is left out before the game waits. */
#define PRIORITY 0x2C
#define NAP_NS 4000000
#define NAPS_MAX 2500u /* 10 s without a picture: the strip has gone */
#define FILE_BUFFER (128u << 10)
#define FADE 10u /* pictures, when the strip did not fade itself */

static struct {
    char path[96], part[96];
    bool wanted;
    uint8_t *file;
    O2nStrip strip;
} g;

static struct {
    bool running, stop, done, over; /* all but the first are atomic */
    struct {
        const uint32_t *px; /* atomic; NULL: free */
        uint32_t ms;
    } slot[O2N_STRIP_SLOTS];
    Thread thread;
    O2nStripPacker *packer;
    O2nStripHead head;
} g_rec;

static bool load(void)
{
    FILE *f = fopen(g.path, "rb");
    if (!f) {
        return false;
    }
    setvbuf(f, NULL, _IONBF, 0);
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    bool ok = size > 0 && size <= (long)O2N_STRIP_FILE_MAX && (g.file = malloc((size_t)size)) &&
              fread(g.file, (size_t)size, 1, f) == 1 &&
              o2n_strip_open(&g.strip, g.file, (size_t)size);
    fclose(f);
    if (!ok) {
        O2N_ERR("loading strip: %s is damaged; it is recorded again", O2N_STRIP_NAME);
        o2n_strip_drop();
    }
    return ok;
}

void o2n_strip_begin(const char *dir)
{
    if (snprintf(g.path, sizeof(g.path), "%s/%s", dir, O2N_STRIP_NAME) >= (int)sizeof(g.path) ||
        snprintf(g.part, sizeof(g.part), "%s/%s.part", dir, O2N_STRIP_NAME) >=
            (int)sizeof(g.part)) {
        return;
    }
    const uint64_t t0 = armGetSystemTick();
    if (load()) {
        O2N_INFO("loading strip: %u pictures, %u ms, %u KiB, read in %lu ms", g.strip.pictures,
                 g.strip.ms, g.strip.bytes >> 10,
                 (unsigned long)(armTicksToNs(armGetSystemTick() - t0) / 1000000u));
        return;
    }
    g.wanted = true;
    O2N_INFO("loading strip: not recorded yet; the next one the game shows is");
}

const O2nStrip *o2n_strip_saved(void)
{
    return g.file ? &g.strip : NULL;
}

void o2n_strip_drop(void)
{
    free(g.file);
    g.file = NULL;
}

bool o2n_strip_wanted(void)
{
    return __atomic_load_n(&g.wanted, __ATOMIC_ACQUIRE);
}

/* --- the recording thread -------------------------------------------------------- */

static bool add(FILE *f, size_t size)
{
    if (fwrite(g_rec.packer->out, size, 1, f) != 1) {
        return false;
    }
    g_rec.head.pictures++;
    g_rec.head.bytes += (uint32_t)size;
    return true;
}

/* The pictures as they come, until the strip has gone. False: the card. */
static bool record(FILE *f, uint32_t *last)
{
    uint32_t naps = 0;
    for (uint32_t s = 0; naps < NAPS_MAX;) {
        const uint32_t *px = __atomic_load_n(&g_rec.slot[s].px, __ATOMIC_ACQUIRE);
        if (!px) {
            if (__atomic_load_n(&g_rec.stop, __ATOMIC_ACQUIRE)) {
                break;
            }
            naps++;
            svcSleepThread(NAP_NS);
            continue;
        }
        naps = 0;
        const uint32_t ms = g_rec.slot[s].ms;
        const bool there = o2n_strip_there(px);
        const bool ok = !there || add(f, o2n_strip_pack(g_rec.packer, px, ms));
        __atomic_store_n(&g_rec.slot[s].px, NULL, __ATOMIC_RELEASE);
        if (!ok) {
            return false;
        }
        if (!there) {
            break;
        }
        *last = ms;
        if (ms >= O2N_STRIP_MS_MAX ||
            g_rec.head.bytes > O2N_STRIP_FILE_MAX - (FADE + 2u) * O2N_STRIP_PICTURE_MAX) {
            break;
        }
        s = (s + 1u) % O2N_STRIP_SLOTS;
    }
    return true;
}

/* A strip that was cut off goes dark as the game's own does. */
static bool fade(FILE *f, uint32_t *last)
{
    for (uint32_t k = FADE; k && !o2n_strip_dark(g_rec.packer); k--) {
        *last += O2N_STRIP_STEP_MS;
        if (!add(f, o2n_strip_pack_dim(g_rec.packer, k - 1u, k, *last))) {
            return false;
        }
    }
    return true;
}

static void rec_main(void *arg)
{
    (void)arg;
    O2nStripHead *h = &g_rec.head;
    *h = (O2nStripHead){.magic = {'P', 'K', 'D', '1'}, .w = O2N_LOADING_W, .y = O2N_STRIP_Y,
                        .h = O2N_STRIP_H, .bands = O2N_STRIP_BANDS};
    uint32_t last = 0;
    FILE *f = fopen(g.part, "wb");
    bool ok = f != NULL;
    if (ok) {
        setvbuf(f, NULL, _IOFBF, FILE_BUFFER);
        ok = fwrite(h, sizeof(*h), 1, f) == 1 && record(f, &last);
    }
    /* No more pictures are taken from here on. */
    __atomic_store_n(&g_rec.done, true, __ATOMIC_RELEASE);
    const bool enough = last >= O2N_STRIP_MS_MIN && h->pictures >= last / 200u;
    if (ok && enough) {
        ok = fade(f, &last);
        h->ms = last + O2N_STRIP_STEP_MS;
        ok = ok && fseek(f, 0, SEEK_SET) == 0 && fwrite(h, sizeof(*h), 1, f) == 1;
    }
    if (f) {
        ok = fclose(f) == 0 && ok;
    }
    if (ok && enough) {
        remove(g.path); /* a damaged one */
        ok = rename(g.part, g.path) == 0;
        if (ok) {
            __atomic_store_n(&g.wanted, false, __ATOMIC_RELEASE);
        }
    } else {
        remove(g.part);
    }
    if (!ok) {
        O2N_ERR("loading strip: %s could not be written", O2N_STRIP_NAME);
        __atomic_store_n(&g.wanted, false, __ATOMIC_RELEASE); /* not again in this run */
    } else {
        O2N_INFO("loading strip: %u pictures, %u ms, %u KiB: %s", h->pictures, last,
                 h->bytes >> 10, enough ? "saved for the next start" : "too short; the next one");
    }
    __atomic_store_n(&g_rec.over, true, __ATOMIC_RELEASE);
}

bool o2n_striprec_start(void)
{
    memset(&g_rec, 0, sizeof(g_rec));
    g_rec.packer = calloc(1, sizeof(*g_rec.packer));
    Result rc = g_rec.packer ? 0 : MAKERESULT(Module_Libnx, LibnxError_OutOfMemory);
    if (R_SUCCEEDED(rc)) {
        rc = threadCreate(&g_rec.thread, rec_main, NULL, NULL, 0x4000, PRIORITY, -2);
    }
    if (R_SUCCEEDED(rc)) {
        svcSetThreadCoreMask(g_rec.thread.handle, -3, 0x7);
        rc = threadStart(&g_rec.thread);
        if (R_FAILED(rc)) {
            threadClose(&g_rec.thread);
        }
    }
    if (R_FAILED(rc)) {
        O2N_ERR("loading strip: the recording could not start: 0x%x", rc);
        free(g_rec.packer);
        g_rec.packer = NULL;
        return false;
    }
    static bool noted; /* there is room for a few names only */
    if (!noted) {
        o2n_gate_note_own_thread("loading strip", g_rec.thread.handle);
        noted = true;
    }
    g_rec.running = true;
    return true;
}

bool o2n_striprec_free(uint32_t slot)
{
    return !__atomic_load_n(&g_rec.slot[slot].px, __ATOMIC_ACQUIRE);
}

void o2n_striprec_give(uint32_t slot, const uint32_t *px, uint32_t ms)
{
    g_rec.slot[slot].ms = ms;
    __atomic_store_n(&g_rec.slot[slot].px, px, __ATOMIC_RELEASE);
}

bool o2n_striprec_done(void)
{
    return __atomic_load_n(&g_rec.done, __ATOMIC_ACQUIRE);
}

bool o2n_striprec_over(void)
{
    return __atomic_load_n(&g_rec.over, __ATOMIC_ACQUIRE);
}

void o2n_striprec_stop(void)
{
    if (!g_rec.running) {
        return;
    }
    __atomic_store_n(&g_rec.stop, true, __ATOMIC_RELEASE);
    threadWaitForExit(&g_rec.thread);
    threadClose(&g_rec.thread);
    free(g_rec.packer);
    g_rec.packer = NULL;
    g_rec.running = false;
}
