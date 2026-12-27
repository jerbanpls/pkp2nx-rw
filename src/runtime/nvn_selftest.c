/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* NVN self-test, on the launcher's thread before the game starts. It calls
 * NVN as the game does, through the runtime's function table: a device, pools,
 * textures, command buffers, and what the GPU made of them read back by the
 * CPU.
 *
 * Some tests decide: whether virtual pools get page mappings of their own,
 * whether pools give zero memory back, whether the runtime maps images
 * itself, and whether textures may leave levels out. The driver and the
 * hardware leave these open enough that only trying tells. The others only
 * report, and run with the Diagnostics setting.
 *
 * All objects are gone at the end and deko3d is closed, since the game's
 * device may want another window origin and depth mode. */

#include <malloc.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include <switch.h>

#include "nvn_priv.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/gfx.h"
#include "o2n/giveback.h"
#include "o2n/log.h"
#include "o2n/nvn_vmap.h"

/* --- the calls ------------------------------------------------------------- */

#define NVN_CALLS(F)                                                                               \
    F(void, DeviceBuilderSetDefaults, void *)                                                      \
    F(bool, DeviceInitialize, void *, const void *)                                                \
    F(void, DeviceFinalize, void *)                                                                \
    F(void, MemoryPoolBuilderSetDefaults, void *)                                                  \
    F(void, MemoryPoolBuilderSetDevice, void *, void *)                                            \
    F(void, MemoryPoolBuilderSetFlags, void *, int)                                                \
    F(void, MemoryPoolBuilderSetStorage, void *, void *, size_t)                                   \
    F(bool, MemoryPoolInitialize, void *, const void *)                                            \
    F(void, MemoryPoolFinalize, void *)                                                            \
    F(uint64_t, MemoryPoolGetBufferAddress, const void *)                                          \
    F(bool, MemoryPoolMapVirtual, void *, int, const void *)                                       \
    F(void, MemoryPoolFlushMappedRange, void *, int64_t, size_t)                                   \
    F(void, MemoryPoolInvalidateMappedRange, void *, int64_t, size_t)                              \
    F(void, QueueBuilderSetDefaults, void *)                                                       \
    F(void, QueueBuilderSetDevice, void *, void *)                                                 \
    F(bool, QueueInitialize, void *, const void *)                                                 \
    F(void, QueueFinalize, void *)                                                                 \
    F(void, QueueSubmitCommands, void *, int, const uint64_t *)                                    \
    F(void, QueueFenceSync, void *, void *, int, int)                                              \
    F(void, QueueFlush, void *)                                                                    \
    F(void, QueueFinish, void *)                                                                   \
    F(bool, SyncInitialize, void *, void *)                                                        \
    F(void, SyncFinalize, void *)                                                                  \
    F(int, SyncWait, const void *, uint64_t)                                                       \
    F(void, TextureBuilderSetDefaults, void *)                                                     \
    F(void, TextureBuilderSetDevice, void *, void *)                                               \
    F(void, TextureBuilderSetFlags, void *, int)                                                   \
    F(void, TextureBuilderSetTarget, void *, int)                                                  \
    F(void, TextureBuilderSetFormat, void *, int)                                                  \
    F(void, TextureBuilderSetSize2D, void *, int, int)                                             \
    F(void, TextureBuilderSetSize3D, void *, int, int, int)                                        \
    F(void, TextureBuilderSetLevels, void *, int)                                                  \
    F(void, TextureBuilderSetStride, void *, int64_t)                                              \
    F(void, TextureBuilderSetStorage, void *, const void *, int64_t)                               \
    F(size_t, TextureBuilderGetStorageSize, const void *)                                          \
    F(int, TextureBuilderGetStorageClass, const void *)                                            \
    F(bool, TextureInitialize, void *, const void *)                                               \
    F(void, TextureFinalize, void *)                                                               \
    F(void, TextureWriteTexels, const void *, const void *, const NvnCopyRegion *, const void *)   \
    F(void, TextureReadTexels, const void *, const void *, const NvnCopyRegion *, void *)          \
    F(void, TextureViewSetDefaults, void *)                                                        \
    F(void, TextureViewSetLevels, void *, int, int)                                                \
    F(void, TextureViewSetLayers, void *, int, int)                                                \
    F(bool, CommandBufferInitialize, void *, void *)                                               \
    F(void, CommandBufferFinalize, void *)                                                         \
    F(void, CommandBufferAddCommandMemory, void *, const void *, int64_t, size_t)                  \
    F(void, CommandBufferAddControlMemory, void *, void *, size_t)                                 \
    F(void, CommandBufferBeginRecording, void *)                                                   \
    F(uint64_t, CommandBufferEndRecording, void *)                                                 \
    F(void, CommandBufferSetRenderTargets, void *, int, const void *const *, const void *const *,  \
      const void *, const void *)                                                                  \
    F(void, CommandBufferClearColor, void *, int, const float *, int)                              \
    F(void, CommandBufferClearDepthStencil, void *, float, int, int, int)                          \
    F(void, CommandBufferClearTexture, void *, const void *, const void *, const NvnCopyRegion *,  \
      const float *, int)                                                                          \
    F(void, CommandBufferCopyBufferToBuffer, void *, uint64_t, uint64_t, size_t, int)              \
    F(void, CommandBufferCopyTextureToBuffer, void *, const void *, const void *,                  \
      const NvnCopyRegion *, uint64_t, int)                                                        \
    F(void, CommandBufferCopyTextureToTexture, void *, const void *, const void *,                 \
      const NvnCopyRegion *, const void *, const void *, const NvnCopyRegion *, int)               \
    F(void, CommandBufferEvaluateDlss, void *, const void *, const void *)                         \
    F(void, DlssNetworkBuilderSetDefaults, void *)                                                 \
    F(void, DlssNetworkBuilderSetDevice, void *, void *)                                           \
    F(void, DlssNetworkBuilderSetOutputResolution, void *, int, int)                               \
    F(void, DlssNetworkBuilderSetMethod, void *, int)                                              \
    F(bool, DlssNetworkBuilderGetOptimalSettings, const void *, int *, int *, int *, int *, int *, \
      int *, float *)                                                                              \
    F(size_t, DlssNetworkBuilderGetStorageSize, const void *)                                      \
    F(void, DlssNetworkBuilderSetStorage, void *, void *, size_t)                                  \
    F(bool, DlssNetworkInitialize, void *, const void *)                                           \
    F(void, DlssNetworkFinalize, void *)                                                           \
    F(void, DlssParametersSetDefaults, void *)                                                     \
    F(void, DlssParametersSetInputColor, void *, const void *, const void *)                       \
    F(void, DlssParametersSetOutputColor, void *, const void *, const void *)                      \
    F(void, DlssParametersSetInputSubrectangleSize, void *, int, int)

static struct {
#define MEMBER(ret, name, ...) ret (*name)(__VA_ARGS__);
    NVN_CALLS(MEMBER)
#undef MEMBER
} nvn;

/* Up to the first that is missing. */
static bool nvn_resolve(void)
{
    const char *missing = NULL;
#define RESOLVE(ret, name, ...)                                                                    \
    if (!missing && !(nvn.name = (ret(*)(__VA_ARGS__))o2n_nvn_lookup("nvn" #name))) {              \
        missing = "nvn" #name;                                                                     \
    }
    NVN_CALLS(RESOLVE)
#undef RESOLVE
    if (missing) {
        O2N_ERR("NVN self-test: %s missing", missing);
    }
    return !missing;
}

/* --- what all tests use ---------------------------------------------------- */

/* Room for any NVN object or builder used here: the largest takes 168 bytes. */
typedef union {
    uint8_t bytes[256];
    max_align_t align;
} Blob;
_Static_assert(_Alignof(Blob) == 16, "NVN objects lie on 16 bytes");

#define PAGE 0x10000u /* a GPU page of image memory */
#define CTL_SIZE 0x1000u
#define FORMAT_DEPTH 0x35 /* DEPTH24_STENCIL8 */
#define FORMAT_BC1 0x42   /* RGBA_DXT1 */

/* What is where in the 1 MiB pool all tests share. */
enum {
    AT_TARGET = 0x0,       /* the first test's render target */
    AT_LATE = 0x10000,     /* the target finalized before its submit */
    AT_DLSS_IN = 0x20000,
    AT_DLSS_OUT = 0x30000,
    AT_REF = 0x40000,      /* two pages: a colour and a depth texture other tests compare with */
    AT_TEXEL = AT_REF,     /* the texel test, done before the first of them */
    AT_CMD = 0x80000,      /* the first test's command memory */
    AT_LATE_CMD = 0x90000,
    AT_BACK = 0xC0000,     /* what the GPU copies out, for the CPU */
    AT_TEST_CMD = 0xD0000, /* command memory of the test that runs */
    SHARED_SIZE = 0x100000
};
#define CMD_SIZE 0x10000u
#define LATE_CMD_SIZE 0x4000u
#define TEST_CMD_SIZE 0x4000u /* for each recording */
#define BACK_SIZE 0x2000u
_Static_assert(AT_REF + 2 * PAGE <= AT_CMD, "shared pool");

static struct {
    Blob dev, pool, queue, sync;
    uint8_t *mem; /* the pool's memory */
} shared;

/* The test that runs: what it made, undone at its end whichever way it
   leaves, and how far it came. */
enum { TEXTURE, CMD, POOL, KINDS };
#define OBJECTS 8 /* more than any test makes */
static struct {
    Blob obj[OBJECTS];
    uint8_t kind[OBJECTS];
    bool live[OBJECTS];
    uint8_t *mem; /* test_memory */
    void *ctl;    /* of cmd */
    Blob *cmd;
    uint64_t back; /* the GPU's address of the readback area */
    /* Where in the shared pool the next recording goes. Never where the one
       before is: the GPU may still read that. */
    uint32_t cmd_at;
    uint32_t texture_size; /* the setting, put back at the end */
    const char *step;
    uint32_t got; /* the wrong word */
    struct {      /* depth_copies: what came out, for the log */
        bool same;
        uint32_t word; /* the first that is not */
    } depth;
} test;

#define STEP(text) (test.step = (text))

static Blob *obj_slot(uint8_t kind, uint32_t *at)
{
    uint32_t i = 0;
    while (test.live[i]) {
        i++;
    }
    test.kind[i] = kind;
    *at = i;
    return &test.obj[i];
}

static void obj_finalize(Blob *o)
{
    uint32_t i = (uint32_t)(o - test.obj);
    if (test.kind[i] == TEXTURE) {
        nvn.TextureFinalize(o);
    } else if (test.kind[i] == CMD) {
        nvn.CommandBufferFinalize(o);
    } else {
        nvn.MemoryPoolFinalize(o);
    }
    test.live[i] = false;
}

/* Textures before pools, and virtual pools before what they map. */
static void test_finalize(void)
{
    for (uint32_t kind = TEXTURE; kind < KINDS; kind++) {
        for (uint32_t i = OBJECTS; i-- > 0;) {
            if (test.live[i] && test.kind[i] == kind) {
                obj_finalize(&test.obj[i]);
            }
        }
    }
}

/* Runs one test. test.step and test.got stay for the caller's log line. */
static bool test_run(bool (*body)(void *), void *arg)
{
    memset(&test, 0, sizeof(test));
    test.step = "start";
    test.cmd_at = AT_TEST_CMD;
    test.texture_size = o2n_nvn_texture_size();
    test.ctl = malloc(CTL_SIZE);
    bool ok = body(arg);
    o2n_nvn_set_texture_size(test.texture_size);
    test_finalize();
    free(test.ctl);
    free(test.mem);
    return ok;
}

static bool test_memory(size_t align, size_t size)
{
    STEP("memory");
    test.mem = memalign(align, size);
    return test.mem && test.ctl;
}

/* These four return NULL if NVN says no. */
static Blob *pool_new(int flags, void *mem, size_t size)
{
    Blob b;
    uint32_t i;
    Blob *o = obj_slot(POOL, &i);
    nvn.MemoryPoolBuilderSetDefaults(&b);
    nvn.MemoryPoolBuilderSetDevice(&b, &shared.dev);
    nvn.MemoryPoolBuilderSetFlags(&b, flags);
    nvn.MemoryPoolBuilderSetStorage(&b, mem, size);
    test.live[i] = nvn.MemoryPoolInitialize(o, &b);
    return test.live[i] ? o : NULL;
}

static void texture_describe(Blob *b, int format, int side, int levels)
{
    nvn.TextureBuilderSetDefaults(b);
    nvn.TextureBuilderSetDevice(b, &shared.dev);
    nvn.TextureBuilderSetFormat(b, format);
    nvn.TextureBuilderSetSize2D(b, side, side);
    nvn.TextureBuilderSetLevels(b, levels);
}

static Blob *texture_new(Blob *builder, const Blob *pool, int64_t off)
{
    uint32_t i;
    Blob *o = obj_slot(TEXTURE, &i);
    nvn.TextureBuilderSetStorage(builder, pool, off);
    test.live[i] = nvn.TextureInitialize(o, builder);
    return test.live[i] ? o : NULL;
}

/* For recordings, and the address they copy to. */
static bool cmd_new(void)
{
    uint32_t i;
    Blob *o = obj_slot(CMD, &i);
    STEP("command buffer");
    test.back = nvn.MemoryPoolGetBufferAddress(&shared.pool);
    if (!test.back || !nvn.CommandBufferInitialize(o, &shared.dev)) {
        return false;
    }
    test.back += AT_BACK;
    test.live[i] = true;
    test.cmd = o;
    nvn.CommandBufferAddControlMemory(o, test.ctl, CTL_SIZE);
    return true;
}

static NvnPoolHost *pool_state(const Blob *pool)
{
    return &g_nvn.pools[((const NvnPool *)pool)->slot - 1];
}

static bool sync_passed(int result)
{
    return result == NVN_SYNC_ALREADY_SIGNALED || result == NVN_SYNC_CONDITION_SATISFIED;
}

/* Submits a recording and waits until the GPU is through it. */
static int submit_wait(uint64_t handle)
{
    nvn.QueueSubmitCommands(&shared.queue, 1, &handle);
    nvn.QueueFenceSync(&shared.queue, &shared.sync, 0, 1);
    nvn.QueueFlush(&shared.queue);
    return nvn.SyncWait(&shared.sync, 2000000000ull);
}

static void record(void)
{
    memset(shared.mem + AT_BACK, 0, BACK_SIZE);
    armDCacheFlush(shared.mem + AT_BACK, BACK_SIZE);
    nvn.CommandBufferAddCommandMemory(test.cmd, &shared.pool, test.cmd_at, TEST_CMD_SIZE);
    test.cmd_at += TEST_CMD_SIZE;
    nvn.CommandBufferBeginRecording(test.cmd);
}

static const uint32_t *back_words(uint32_t off)
{
    return (const uint32_t *)(shared.mem + AT_BACK + off);
}

/* Runs the recording. Then word i of the n bytes copied out to off has to be
   first + i * step, in the bits of mask. */
static bool record_run(uint32_t off, uint32_t n, uint32_t first, uint32_t step, uint32_t mask)
{
    uint64_t handle = nvn.CommandBufferEndRecording(test.cmd);
    if (!handle) {
        return false;
    }
    int waited = submit_wait(handle);
    nvn.MemoryPoolInvalidateMappedRange(&shared.pool, AT_BACK, BACK_SIZE);
    const uint32_t *w = back_words(off);
    test.got = w[0];
    if (!sync_passed(waited)) {
        return false;
    }
    for (uint32_t i = 0; i < n / 4; i++) {
        if ((w[i] & mask) != first + i * step) {
            test.got = w[i];
            return false;
        }
    }
    return true;
}

/* Runs a recording whose results the caller looks at. */
static bool record_done(void)
{
    return record_run(0, 0, 0, 0, 0);
}

/* Whether the n bytes copied out to a and to b are the same. */
static bool back_same(uint32_t a, uint32_t b, uint32_t n)
{
    const uint32_t *wa = back_words(a), *wb = back_words(b);
    for (uint32_t i = 0; i < n / 4; i++) {
        if (wa[i] != wb[i]) {
            test.got = wa[i];
            return false;
        }
    }
    return true;
}

static void copy_out(const Blob *tex, const Blob *view, int side, uint32_t off)
{
    const NvnCopyRegion all = {0, 0, 0, side, side, 1};
    nvn.CommandBufferCopyTextureToBuffer(test.cmd, tex, view, &all, test.back + off, 0);
}

/* The small textures several tests compare: 16x16, 4 bytes a texel. */
#define SMALL 16
#define SMALL_BYTES (SMALL * SMALL * 4)

/* Words of the page they lie on: a tag and the word's index, so that a page
   kind that moves data shows. Tiled, a texture's words come out of order;
   then only the tag is checked, and a texture in a plain pool over the same
   words is the reference. */
#define TAG_REF 0x11000000u
#define TAG_OTHER 0x22000000u
#define TAG_FIRST 0x33000000u
#define TAG_BITS 0xFF000000u

static void tag_page(void *page, uint32_t tag)
{
    for (uint32_t i = 0; i < PAGE / 4; i++) {
        ((uint32_t *)page)[i] = tag | i;
    }
    armDCacheFlush(page, PAGE);
}

/* Copies a texture over tagged words and its reference out, and compares. */
static bool colour_same(const Blob *tex, const Blob *ref, const char *copy, const char *compare)
{
    STEP(copy);
    record();
    copy_out(tex, NULL, SMALL, 0x1000);
    copy_out(ref, NULL, SMALL, 0x1800);
    if (!record_run(0x1000, SMALL_BYTES, TAG_REF, 0, TAG_BITS)) {
        return false;
    }
    STEP(compare);
    return back_same(0x1000, 0x1800, SMALL_BYTES);
}

/* Depth textures likewise, but there the copy only has to run: depth on a
   page of generic kind makes the GPU fault. The copy engine reads depth
   pages through their kind, so what the words should be is not known;
   whether they are the reference's is reported. */
static bool depth_copies(const Blob *tex, const Blob *ref)
{
    STEP("GPU copy from the depth texture");
    record();
    copy_out(tex, NULL, SMALL, 0x1000);
    copy_out(ref, NULL, SMALL, 0x1800);
    if (!record_run(0x1000, SMALL_BYTES, 0, 0, 0)) {
        return false;
    }
    test.depth.same = back_same(0x1000, 0x1800, SMALL_BYTES);
    test.depth.word = test.got;
    return true;
}

/* --- virtual pools --------------------------------------------------------- */

typedef struct {
    bool ok, colour_ok;
    const char *step;
    uint32_t got;
} VpoolDepth;

/* Then a depth texture on the page the colour texture is on: it gets the
   pool's second address range, with depth kind. The colour texture has to
   read as before. */
static bool vpool_depth(const Blob *vpool, const Blob *tex, const Blob *ref, VpoolDepth *d)
{
    Blob b;
    test.got = 0;
    STEP("depth texture");
    texture_describe(&b, FORMAT_DEPTH, SMALL, 1);
    nvn.TextureBuilderSetStorage(&b, vpool, PAGE);
    Blob *depth, *depth_ref;
    if (nvn.TextureBuilderGetStorageSize(&b) > PAGE ||
        nvn.TextureBuilderGetStorageClass(&b) != 0x105 || !(depth = texture_new(&b, vpool, PAGE))) {
        return false;
    }
    STEP("depth texture to compare with, in the test's pool");
    if (!(depth_ref = texture_new(&b, &shared.pool, AT_REF + PAGE)) ||
        !depth_copies(depth, depth_ref)) {
        return false;
    }
    d->colour_ok = colour_same(tex, ref, "", "");
    return true;
}

/* Virtual pools as a game uses them (nvn_vpool.c), with its flags: a page of
   a physical pool mapped, read by the GPU, unmapped, the other page mapped
   elsewhere, and a tiled texture made on that. */
static bool vpool_test(void *arg)
{
    VpoolDepth *d = arg;
    if (!test_memory(PAGE, 2 * PAGE)) {
        return false;
    }
    tag_page(test.mem, TAG_REF);
    tag_page(test.mem + PAGE, TAG_OTHER);
    tag_page(shared.mem + AT_REF, TAG_REF); /* for this test and the next ones */
    tag_page(shared.mem + AT_REF + PAGE, TAG_REF);

    STEP("physical pool");
    Blob *physical = pool_new(NVN_POOL_PHYSICAL | NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_NO_ACCESS |
                                  NVN_POOL_COMPRESSIBLE,
                              test.mem, 2 * PAGE);
    if (!physical) {
        return false;
    }
    STEP("virtual pool");
    Blob *vpool = pool_new(NVN_POOL_VIRTUAL | NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED |
                               NVN_POOL_COMPRESSIBLE,
                           NULL, 2 * PAGE);
    if (!vpool) {
        return false;
    }
    STEP("GPU range");
    uint64_t va = nvn.MemoryPoolGetBufferAddress(vpool);
    if (!va || !nvn.MemoryPoolGetBufferAddress(&shared.pool) || !cmd_new()) {
        return false;
    }

    /* The storage class of buffers and colour textures, as the Switch 2's
       driver gives it. */
    const int32_t cls = O2N_NVN_CLASS_DEFAULT;
    STEP("map");
    const NvnMapRequest second = {(const NvnPool *)physical, PAGE, 0, PAGE, cls, 0};
    if (!nvn.MemoryPoolMapVirtual(vpool, 1, &second)) {
        return false;
    }
    STEP("GPU copy from the mapped page");
    record();
    nvn.CommandBufferCopyBufferToBuffer(test.cmd, va, test.back, 256, 0);
    if (!record_run(0, 256, TAG_OTHER, 1, ~0u)) {
        return false;
    }
    STEP("remap");
    const NvnMapRequest moved[2] = {{NULL, 0, 0, PAGE, 0, 0},
                                    {(const NvnPool *)physical, 0, PAGE, PAGE, cls, 0}};
    if (!nvn.MemoryPoolMapVirtual(vpool, 2, moved)) {
        return false;
    }
    STEP("GPU copy from the remapped page");
    record();
    nvn.CommandBufferCopyBufferToBuffer(test.cmd, va + PAGE, test.back, 256, 0);
    if (!record_run(0, 256, TAG_REF, 1, ~0u)) {
        return false;
    }

    STEP("texture in the virtual pool");
    Blob b, *tex, *ref;
    texture_describe(&b, NVN_FORMAT_RGBA8, SMALL, 1);
    nvn.TextureBuilderSetStorage(&b, vpool, PAGE);
    if (nvn.TextureBuilderGetStorageSize(&b) > PAGE ||
        nvn.TextureBuilderGetStorageClass(&b) != cls || !(tex = texture_new(&b, vpool, PAGE))) {
        return false;
    }
    STEP("reference texture in the self-test's pool");
    if (!(ref = texture_new(&b, &shared.pool, AT_REF)) ||
        !colour_same(tex, ref, "GPU copy from the texture",
                     "the same picture out of this texture and one in a normal pool")) {
        return false;
    }
    /* Virtual pools work, whatever comes of depth. */
    d->ok = vpool_depth(vpool, tex, ref, d);
    d->step = test.step;
    d->got = test.got;
    return true;
}

/* --- memory given back ----------------------------------------------------- */

#define GB_SIZE 0x400000u
#define GB_WINDOW 0x200000u /* mapped as one */
#define GB_TEX 0x300000u

static uint32_t waiting_maps(const Blob *vpool)
{
    return test.got = __atomic_load_n(&pool_state(vpool)->virt.pending, __ATOMIC_ACQUIRE);
}

static bool gb_steps(uint64_t at)
{
    tag_page((void *)(uintptr_t)at, TAG_FIRST);
    tag_page((void *)(uintptr_t)(at + GB_TEX), TAG_REF);

    STEP("physical pool");
    Blob *physical = pool_new(NVN_POOL_PHYSICAL | NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_NO_ACCESS |
                                  NVN_POOL_COMPRESSIBLE,
                              (void *)(uintptr_t)at, GB_SIZE);
    if (!physical) {
        return false;
    }
    STEP("zero pages given back");
    const uint64_t zero = GB_SIZE - 2 * PAGE;
    uint64_t given = __atomic_load_n(&pool_state(physical)->back.at_start, __ATOMIC_ACQUIRE);
    test.got = (uint32_t)(given >> 10);
    if (given != zero || o2n_gb_is_out(&g_o2n_gb, at) || !o2n_gb_is_out(&g_o2n_gb, at + PAGE) ||
        o2n_gb_is_out(&g_o2n_gb, at + GB_TEX)) {
        return false;
    }
    STEP("virtual pool");
    Blob *vpool = pool_new(NVN_POOL_VIRTUAL | NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED |
                               NVN_POOL_COMPRESSIBLE,
                           NULL, GB_SIZE);
    if (!vpool) {
        return false;
    }
    STEP("a map before first use waits");
    const NvnMapRequest all = {(const NvnPool *)physical, 0, 0, GB_SIZE,
                               O2N_NVN_CLASS_DEFAULT, 0};
    if (!nvn.MemoryPoolMapVirtual(vpool, 1, &all) || waiting_maps(vpool) != 1 ||
        o2n_gb_out(&g_o2n_gb, at, GB_SIZE) != zero) {
        return false;
    }
    STEP("a texture maps its window");
    Blob b, *tex, *ref;
    texture_describe(&b, NVN_FORMAT_RGBA8, SMALL, 1);
    if (!(tex = texture_new(&b, vpool, GB_TEX)) || waiting_maps(vpool) != 1 ||
        o2n_gb_out(&g_o2n_gb, at + GB_WINDOW, GB_WINDOW) != 0 ||
        o2n_gb_out(&g_o2n_gb, at, GB_WINDOW) != GB_WINDOW - PAGE) {
        return false;
    }
    STEP("reference texture in the self-test's pool");
    if (!(ref = texture_new(&b, &shared.pool, AT_REF)) || !cmd_new() ||
        !colour_same(tex, ref, "GPU copy from the texture",
                     "the same picture out of the texture and one in a normal pool")) {
        return false;
    }
    /* The exception entry maps the page again, and counts that. */
    STEP("the CPU reads a page that went back");
    const uint64_t faults = __atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED);
    test.got = *(volatile uint32_t *)(uintptr_t)(at + PAGE + 0x40);
    if (test.got || __atomic_load_n(&g_o2n_gb.faults, __ATOMIC_RELAXED) != faults + 1 ||
        o2n_gb_is_out(&g_o2n_gb, at + PAGE)) {
        return false;
    }
    /* Who has the address may read anywhere. */
    STEP("the pool's address maps the rest");
    uint64_t va = nvn.MemoryPoolGetBufferAddress(vpool);
    if (waiting_maps(vpool) != 0 || !va || o2n_gb_out(&g_o2n_gb, at, GB_SIZE) != 0) {
        return false;
    }
    STEP("GPU copy from the first page");
    record();
    nvn.CommandBufferCopyBufferToBuffer(test.cmd, va, test.back, 256, 0);
    return record_run(0, 256, TAG_FIRST, 1, ~0u);
}

/* Pools the CPU may not touch give their zero pages back (o2n/giveback.h), and
   runs of a virtual pool are mapped at their first use: on 4 MiB the runtime
   maps in its side range, zero but for two pages. */
static bool gb_test(void *arg)
{
    (void)arg;
    STEP("the runtime's side range (there is none without lazy memory, so this stays untested and "
         "off)");
    uint64_t side = g_o2n_gate.lazy_side, at = side + O2N_SIDE_SIZE - GB_SIZE;
    if (!side || !test.ctl || o2n_commit_svc_map(at, GB_SIZE) != 0) {
        return false;
    }
    bool ok = gb_steps(at);
    test_finalize(); /* maps what the pool still has out */
    if (o2n_commit_svc_unmap(at, GB_SIZE) != 0) {
        O2N_ERR("NVN self-test: could not give back the 4 MiB of the side range");
    }
    (void)o2n_gb_forget(&g_o2n_gb, at, GB_SIZE);
    return ok;
}

/* --- image mappings of the runtime's own ----------------------------------- */

/* The GPU driver's memory over the steps of ximg_test, for the log: what a
   plain block, a generic and a depth mapping take of it. */
static struct {
    uint32_t n;
    char text[200]; /* all steps, for one log line */
} g_nv_steps;

static void nv_step(const char *name)
{
    O2nNvStatus is;
    size_t len = strlen(g_nv_steps.text), room = sizeof(g_nv_steps.text) - len;
    char *end = g_nv_steps.text + len;
    if (room <= 1) {
        return;
    }
    const char *comma = g_nv_steps.n++ ? ", " : "";
    if (o2n_nv_status(&is) != 0) {
        snprintf(end, room, "%s%s ?", comma, name);
    } else {
        snprintf(end, room, "%s%s %u/%u/%u/%u", comma, name, is.size[0] >> 10, is.size[1] >> 10,
                 is.size[2] >> 10, is.size[3] >> 10);
    }
}

/* Makes a texture as if its block had been made without deko3d's image
   mappings. */
static Blob *texture_new_unmapped(Blob *builder, const Blob *pool, int64_t off)
{
    __atomic_store_n(&g_nvn_tested.force_noimage, 1, __ATOMIC_RELEASE);
    Blob *tex = texture_new(builder, pool, off);
    __atomic_store_n(&g_nvn_tested.force_noimage, 0, __ATOMIC_RELEASE);
    return tex;
}

/* A pool of two pages whose block will be made like that. */
static Blob *pool_new_unmapped(void)
{
    __atomic_store_n(&g_nvn_tested.force_noimage, 1, __ATOMIC_RELEASE);
    Blob *pool = pool_new(NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED, test.mem, 2 * PAGE);
    __atomic_store_n(&g_nvn_tested.force_noimage, 0, __ATOMIC_RELEASE);
    return pool;
}

static bool has_own_mapping(const NvnPoolHost *h)
{
    return h->ximg || (h->part.list && h->part.list->ximg);
}

/* A colour and a depth texture on a block without deko3d's image mappings,
   where the runtime makes them (nvn_vpool.c). */
static bool ximg_test(void *arg)
{
    (void)arg;
    if (!test_memory(PAGE, 2 * PAGE)) {
        return false;
    }
    memcpy(test.mem, shared.mem + AT_REF, 2 * PAGE);
    armDCacheFlush(test.mem, 2 * PAGE);
    STEP("pool");
    Blob *pool = pool_new_unmapped();
    if (!pool) {
        return false;
    }
    const NvnPoolHost *h = pool_state(pool);
    DkMemBlock early = h->premap;
    STEP("colour texture initialization");
    Blob b, *tex, *ref, *depth, *depth_ref;
    texture_describe(&b, NVN_FORMAT_RGBA8, SMALL, 1);
    tex = texture_new_unmapped(&b, pool, 0);
    bool own = has_own_mapping(h);
    O2N_INFO("NVN self-test: ximg pool %u early=%u taken=%u noimage=%u init=%u custom=%u",
             ((const NvnPool *)pool)->slot, !!early, early && early == h->mb, !!h->noimage, !!tex,
             own);
    if (!tex) {
        return false;
    }
    STEP("colour texture initialized without the required custom mapping");
    if (!own) {
        return false;
    }
    nv_step("plain block + generic mapping");
    STEP("reference texture in the self-test's pool");
    if (!(ref = texture_new(&b, &shared.pool, AT_REF)) || !cmd_new() ||
        !colour_same(tex, ref, "GPU copy from the colour texture",
                     "the same picture out of the colour texture and one in a normal pool")) {
        return false;
    }
    if (g_nvn_tested.rekind != 1) {
        STEP("passed (no depth texture was used: depth kinds had failed the virtual pool test)");
        return true;
    }
    STEP("depth texture");
    texture_describe(&b, FORMAT_DEPTH, SMALL, 1);
    if (!(depth = texture_new(&b, pool, PAGE))) {
        return false;
    }
    nv_step("+ depth mapping");
    STEP("depth texture to compare with, in the test's pool");
    if (!(depth_ref = texture_new(&b, &shared.pool, AT_REF + PAGE)) ||
        !depth_copies(depth, depth_ref)) {
        return false;
    }
    STEP("done");
    return true;
}

#define OFFPAGE_DEPTH 0x8000u
#define OFFPAGE_LAST 0x1C000u

/* There, a depth texture that starts in the middle of a page (nvn_dk.c
   tex_init): both pages it touches get depth kind. Colour textures at the
   start of the first and in the second page must keep their words, and the
   depth texture must take a clear as one at the start of a page does. */
static bool ximg_offpage_test(void *arg)
{
    (void)arg;
    if (!test_memory(PAGE, 2 * PAGE)) {
        return false;
    }
    memset(test.mem, 0, 2 * PAGE);
    memcpy(test.mem, shared.mem + AT_REF, SMALL_BYTES);
    memcpy(test.mem + OFFPAGE_LAST, shared.mem + AT_REF, SMALL_BYTES);
    armDCacheFlush(test.mem, 2 * PAGE);
    STEP("pool");
    Blob *pool = pool_new_unmapped();
    if (!pool) {
        return false;
    }
    const NvnPoolHost *h = pool_state(pool);
    DkMemBlock early = h->premap;
    STEP("colour textures");
    Blob b, *first, *last, *ref, *depth, *depth_ref;
    texture_describe(&b, NVN_FORMAT_RGBA8, SMALL, 1);
    first = texture_new_unmapped(&b, pool, 0);
    last = first ? texture_new_unmapped(&b, pool, OFFPAGE_LAST) : NULL;
    O2N_INFO("NVN self-test: off-page pool %u early=%u taken=%u init=%u/%u custom=%u",
             ((const NvnPool *)pool)->slot, !!early, early && early == h->mb, !!first, !!last,
             has_own_mapping(h));
    if (!last || !(ref = texture_new(&b, &shared.pool, AT_REF))) {
        return false;
    }
    STEP("depth textures");
    texture_describe(&b, FORMAT_DEPTH, SMALL, 1);
    if (!(depth = texture_new(&b, pool, OFFPAGE_DEPTH)) ||
        !(depth_ref = texture_new(&b, pool, PAGE)) || !cmd_new()) {
        return false;
    }
    /* A submit of their own: the clears are through before the copies. */
    STEP("GPU clear of the depth textures");
    record();
    nvn.CommandBufferSetRenderTargets(test.cmd, 0, NULL, NULL, depth, NULL);
    nvn.CommandBufferClearDepthStencil(test.cmd, 1.0f, 1, 0x5A, 0xFF);
    nvn.CommandBufferSetRenderTargets(test.cmd, 0, NULL, NULL, depth_ref, NULL);
    nvn.CommandBufferClearDepthStencil(test.cmd, 1.0f, 1, 0x5A, 0xFF);
    if (!record_done()) {
        return false;
    }
    enum { REF = 0, DEPTH = 0x1000, DEPTH_REF = 0x1400, FIRST = 0x1800, LAST = 0x1C00 };
    STEP("GPU copies");
    record();
    copy_out(ref, NULL, SMALL, REF);
    copy_out(depth, NULL, SMALL, DEPTH);
    copy_out(depth_ref, NULL, SMALL, DEPTH_REF);
    copy_out(first, NULL, SMALL, FIRST);
    copy_out(last, NULL, SMALL, LAST);
    if (!record_done()) {
        return false;
    }
    STEP("the depth texture inside a page gives the same as the one at a page's start");
    if (!back_same(DEPTH, DEPTH_REF, SMALL_BYTES)) {
        return false;
    }
    STEP("the cleared depth texture reads not zero");
    if (!(test.got = *back_words(DEPTH))) {
        return false;
    }
    STEP("the depth texture's first page has a colour texture too, still unharmed");
    if (!back_same(FIRST, REF, SMALL_BYTES)) {
        return false;
    }
    STEP("the depth texture's last page has a colour texture too, still unharmed");
    return back_same(LAST, REF, SMALL_BYTES);
}

/* --- data the runtime converts, and levels left out ------------------------ */

#define DATA_POOL 0x10000u /* these tests' pools: the two halves of test.mem */

/* Made-up texture data without a byte that is 0: a zero page counts as "no
   data yet". *state is the seed at first (Marsaglia's xorshift). */
static uint32_t noise(uint32_t *state)
{
    const uint32_t bit_in_each_byte = 0x01010101u;
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x | bit_in_each_byte;
}

/* The state after n bytes. */
static uint32_t noise_fill(uint8_t *to, uint32_t n, uint32_t seed)
{
    for (uint32_t i = 0; i < n; i += 4) {
        uint32_t w = noise(&seed);
        memcpy(to + i, &w, 4);
    }
    return seed;
}

/* Whether it is still there; *word: the first that is not. */
static bool noise_kept(const uint8_t *at, uint32_t n, uint32_t seed, uint32_t *word)
{
    for (uint32_t i = 0; i < n; i += 4) {
        memcpy(word, at + i, 4);
        if (*word != noise(&seed)) {
            return false;
        }
    }
    return true;
}

/* The memory of these tests' two pools: noise from the same seed at the start
   of each, that many bytes, and zeros after it. */
static bool data_memory(uint32_t seed, uint32_t first, uint32_t second)
{
    if (!test_memory(DATA_POOL, 2 * DATA_POOL)) {
        return false;
    }
    memset(test.mem, 0, 2 * DATA_POOL);
    noise_fill(test.mem, first, seed);
    noise_fill(test.mem + DATA_POOL, second, seed);
    armDCacheFlush(test.mem, 2 * DATA_POOL);
    return true;
}

/* The same for a test that compares all of a texture's data: until it ends no
   texture is made without its first level. */
static bool data_memory_uncut(uint32_t seed, uint32_t first, uint32_t second)
{
    if (!data_memory(seed, first, second)) {
        return false;
    }
    o2n_nvn_set_texture_size(0);
    return true;
}

/* A BC1 level: 8 bytes for 4x4 texels. */
#define BC1_BYTES(side) ((side) / 4u * ((side) / 4u) * 8u)

/* Copies bytes of level view (side x side texels) of both textures out: they
   have to be the same, and not all 0. */
static bool level_same(const Blob *a, const Blob *b, const Blob *view, int side, uint32_t bytes,
                       const char *copy, const char *compare)
{
    STEP(copy);
    record();
    copy_out(a, view, side, 0);
    copy_out(b, view, side, 0x1000);
    if (!record_run(0, bytes, 0, 0, 0)) {
        return false;
    }
    STEP(compare);
    const uint32_t *w = back_words(0);
    uint32_t i = 0;
    while (i < bytes / 4 && !w[i]) {
        i++;
    }
    return i < bytes / 4 && back_same(0, 0x1000, bytes);
}

/* A pool whose address is made up (NVN_SHADER_POOL_GPU): copies from it have
   to reach the data. What finds it serves descriptors and events too. */
static bool shader_pool_test(void *arg)
{
    const uint32_t size = 0x10000, off = 0x2000, bytes = 0x400, first = 0x5C000000u;
    (void)arg;
    if (!test_memory(0x1000, size)) {
        return false;
    }
    memset(test.mem, 0, size);
    for (uint32_t i = 0; i < bytes / 4; i++) {
        ((uint32_t *)(test.mem + off))[i] = first + i;
    }
    armDCacheFlush(test.mem, size);
    STEP("pool");
    Blob *pool = pool_new(NVN_POOL_SHADER_CODE | NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED,
                          test.mem, size);
    if (!pool) {
        return false;
    }
    STEP("the pool's address is made up");
    uint64_t at = nvn.MemoryPoolGetBufferAddress(pool);
    test.got = (uint32_t)(at >> 32);
    if (at < NVN_SHADER_POOL_LO || at >= NVN_SHADER_POOL_HI || !cmd_new()) {
        return false;
    }
    STEP("GPU copy from the pool's data");
    record();
    nvn.CommandBufferCopyBufferToBuffer(test.cmd, at + off, test.back + 0x1000, bytes, 0);
    return record_run(0x1000, bytes, first, 1, ~0u);
}

/* Textures without their first levels (nvn.c tex_cut): one with two levels,
   whole in one pool, cut to its second in the other. That level has to read
   the same: its place and tile height come from the whole chain. *cpu: in
   pools the CPU may touch, with a title's flags. The runtime converts the
   data at init there, all of it in one and only the kept part in the
   other. */
static bool cut_test(void *cpu)
{
    const int side = 128;
    if (!data_memory(0x9E3779B9u, DATA_POOL, DATA_POOL)) {
        return false;
    }
    STEP("pools");
    const int flags = *(const bool *)cpu
                          ? NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED | NVN_POOL_SHADER_CODE
                          : NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED;
    Blob *whole_pool, *cut_pool, *whole, *cut, b, view;
    if (!(whole_pool = pool_new(flags, test.mem, DATA_POOL)) ||
        !(cut_pool = pool_new(flags, test.mem + DATA_POOL, DATA_POOL))) {
        return false;
    }
    STEP("whole texture");
    texture_describe(&b, FORMAT_BC1, side, 2);
    o2n_nvn_set_texture_size(0); /* whatever the player's setting is */
    if (!(whole = texture_new(&b, whole_pool, 0))) {
        return false;
    }
    /* 3: cut this one although no verdict is there, and do not ask whether
       the pool gives memory back. */
    STEP("texture with its first level left out");
    o2n_nvn_set_texture_size((uint32_t)side / 2);
    __atomic_store_n(&g_nvn_tested.cut, 3, __ATOMIC_RELEASE);
    cut = texture_new(&b, cut_pool, 0);
    __atomic_store_n(&g_nvn_tested.cut, 0, __ATOMIC_RELEASE);
    o2n_nvn_set_texture_size(test.texture_size);
    if (!cut || ((const NvnTex *)cut)->cut != 1 || !cmd_new()) {
        return false;
    }
    nvn.TextureViewSetDefaults(&view);
    nvn.TextureViewSetLevels(&view, 1, 1);
    return level_same(whole, cut, &view, side / 2, BC1_BYTES((uint32_t)side / 2),
                      "GPU copies of level 1", "level 1 reads the same in both");
}

#define DATA_SIDE 64
#define DATA_BYTES BC1_BYTES(DATA_SIDE)

/* A game may finalize a pool the CPU may not touch and make it again over
   what is in its memory: converted data has to go back at the finalize
   (nvn.c o2n_nvn_nocpu_pool_gone), or it is converted twice. */
static bool remake_test(void *arg)
{
    const uint32_t seed = 0x7F4A7C15u;
    const int flags = NVN_POOL_CPU_NO_ACCESS | NVN_POOL_GPU_CACHED;
    (void)arg;
    if (!data_memory_uncut(seed, DATA_POOL, DATA_POOL)) {
        return false;
    }
    uint8_t *const fresh = test.mem + DATA_POOL;
    Blob b, *pool, *tex, *fresh_pool, *fresh_tex;
    texture_describe(&b, FORMAT_BC1, DATA_SIDE, 1);
    STEP("first pool and texture");
    if (!(pool = pool_new(flags, test.mem, DATA_POOL)) || !(tex = texture_new(&b, pool, 0))) {
        return false;
    }
    uint32_t word;
    STEP("converted at nvnTextureInitialize");
    if (noise_kept(test.mem, DATA_BYTES, seed, &word)) {
        return false; /* then the rest says nothing */
    }
    STEP("bytes after the pool is finalized");
    obj_finalize(tex);
    obj_finalize(pool);
    if (!noise_kept(test.mem, DATA_POOL, seed, &word)) {
        test.got = word;
        return false;
    }
    STEP("new pools, over the old data and over a fresh copy");
    if (!(pool = pool_new(flags, test.mem, DATA_POOL)) ||
        !(fresh_pool = pool_new(flags, fresh, DATA_POOL)) || !(tex = texture_new(&b, pool, 0)) ||
        !(fresh_tex = texture_new(&b, fresh_pool, 0)) || !cmd_new()) {
        return false;
    }
    return level_same(tex, fresh_tex, NULL, DATA_SIDE, DATA_BYTES, "GPU copies",
                      "the texture reads the same in both");
}

/* A large texture of one colour, where the conversion changes nothing, but
   for one 128-byte unit that the runtime's samples of the data miss. */
#define FLAT_SIDE 256
#define FLAT_UNIT 1024u
#define FLAT_FILL 0x6DB6DB6Du
#define FLAT_SECOND 0x11111111u /* the unit's second 32 bytes, as the game writes them */
#define FLAT_THIRD 0x22222222u  /* and its third; converted, the two are exchanged */

/* One colour all over, but for two groups of 32 bytes in the unit. */
static void flat_write(uint8_t *to, uint32_t n)
{
    static const struct {
        uint32_t from, word;
    } k_groups[] = {{FLAT_UNIT + 32, FLAT_SECOND}, {FLAT_UNIT + 64, FLAT_THIRD}};
    uint32_t *const words = (uint32_t *)to;
    for (uint32_t i = 0; i < n / 4; i++) {
        words[i] = FLAT_FILL;
    }
    for (int g = 0; g < 2; g++) {
        for (uint32_t i = 0; i < 32 / 4; i++) {
            words[k_groups[g].from / 4 + i] = k_groups[g].word;
        }
    }
    armDCacheFlush(to, n);
}

static bool flat_converted(const uint8_t *at)
{
    uint32_t w;
    memcpy(&w, at + FLAT_UNIT + 32, 4);
    if (w != FLAT_THIRD) {
        test.got = w;
    }
    return w == FLAT_THIRD;
}

/* Data written again has to be converted again, data only looked at again
   not: a texture made four times over the same place. */
static bool flat_steps(Blob *pool, uint8_t *mem)
{
    static const struct {
        const char *step;
        bool write;
    } k_times[4] = {
        {"a large flat texture converted at nvnTextureInitialize", true},
        {"texture made anew after its data was written once more", true},
        {"the texture made again without a write", false},
        {"texture made anew before its data was written once more", false},
    };
    const uint32_t off = DATA_POOL / 2;
    Blob b, *tex;
    texture_describe(&b, FORMAT_BC1, FLAT_SIDE, 1);
    size_t size = nvn.TextureBuilderGetStorageSize(&b);
    STEP(k_times[0].step);
    if (size < 0x4000 || size > DATA_POOL - off || (size & 127)) {
        test.got = (uint32_t)size;
        return false;
    }
    for (uint32_t i = 0;; i++) {
        STEP(k_times[i].step);
        if (k_times[i].write) {
            flat_write(mem + off, (uint32_t)size);
        }
        if (!(tex = texture_new(&b, pool, off)) || !flat_converted(mem + off)) {
            return false;
        }
        if (i == 3) {
            break;
        }
        obj_finalize(tex);
    }
    /* How a game may load again: the texture first, then its file. */
    STEP("data written once more after the init, then flushed");
    flat_write(mem + off, (uint32_t)size);
    nvn.MemoryPoolFlushMappedRange(pool, off, size);
    if (!flat_converted(mem + off)) {
        return false;
    }
    obj_finalize(tex);
    return true;
}

/* Tiled data in pools the CPU may touch (nvn.c, "Switch 2 tiled data"): it is
   there when the texture is made, or comes later with a flush. Each has to be
   converted once, whichever textures are made over it then. */
static bool rawinit_test(void *arg)
{
    const uint32_t seed = 0x2545F491u;
    const int flags = NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED;
    (void)arg;
    if (!data_memory_uncut(seed, DATA_BYTES, 0)) {
        return false;
    }
    uint8_t *early = test.mem, *late = test.mem + DATA_POOL;
    Blob b, *early_pool, *late_pool, *early_tex, *late_tex;
    texture_describe(&b, FORMAT_BC1, DATA_SIDE, 1);
    STEP("pools");
    if (!(early_pool = pool_new(flags, early, DATA_POOL)) ||
        !(late_pool = pool_new(flags, late, DATA_POOL))) {
        return false;
    }
    uint32_t word;
    STEP("converted at nvnTextureInitialize");
    if (!(early_tex = texture_new(&b, early_pool, 0)) ||
        noise_kept(early, DATA_BYTES, seed, &word)) {
        return false;
    }
    /* From here on both have to hold the same, converted. */
    STEP("converted at the flush after init");
    if (!(late_tex = texture_new(&b, late_pool, 0))) {
        return false;
    }
    uint32_t more = noise_fill(late, DATA_BYTES, seed);
    nvn.MemoryPoolFlushMappedRange(late_pool, 0, DATA_BYTES);
    if (memcmp(early, late, DATA_BYTES)) {
        memcpy(&test.got, late + 32, 4);
        return false;
    }
    STEP("second texture over data that a flush had converted");
    obj_finalize(late_tex);
    if (!(late_tex = texture_new(&b, late_pool, 0))) {
        return false;
    }
    if (memcmp(early, late, DATA_BYTES)) {
        memcpy(&test.got, late + 32, 4);
        return false;
    }
    STEP("a texture made again over converted data");
    obj_finalize(early_tex);
    if (!(early_tex = texture_new(&b, early_pool, 0))) {
        return false;
    }
    if (memcmp(early, late, DATA_BYTES)) {
        memcpy(&test.got, early + 32, 4);
        return false;
    }

    /* Another texture over the first level and a second one: only that is new
       data. */
    STEP("second texture, with more levels, over that data");
    Blob two, *levels;
    texture_describe(&two, FORMAT_BC1, DATA_SIDE, 2);
    size_t size = nvn.TextureBuilderGetStorageSize(&two);
    if (size <= DATA_BYTES || size > DATA_POOL / 2 || (size & 127)) {
        test.got = (uint32_t)size;
        return false;
    }
    noise_fill(early + DATA_BYTES, (uint32_t)size - DATA_BYTES, more);
    uint8_t *want = late + DATA_POOL / 2;
    memcpy(want, early, size);
    for (uint8_t *unit = want + DATA_BYTES; unit < want + size; unit += 128) {
        uint8_t second[32];
        memcpy(second, unit + 32, 32);
        memcpy(unit + 32, unit + 64, 32);
        memcpy(unit + 64, second, 32);
    }
    armDCacheFlush(early, size);
    if (!(levels = texture_new(&two, early_pool, 0))) {
        return false;
    }
    for (uint32_t i = 0; i < size; i++) {
        if (early[i] != want[i]) {
            test.got = i;
            return false;
        }
    }
    obj_finalize(levels);

    if (!flat_steps(early_pool, early) || !cmd_new()) {
        return false;
    }
    return level_same(early_tex, late_tex, NULL, DATA_SIDE, DATA_BYTES, "GPU copies",
                      "the texture reads the same in both");
}

/* --- slices of a 3D texture ------------------------------------------------ */

/* A pool of its own: a 2D texture at its start, a volume in its middle, and
   VOL_MARK in every other byte, to see writes that land beside the slice
   meant. */
#define VOL_POOL 0x100000u
#define VOL_AT 0x80000u
#define VOL_MARK 0xA5
#define VOL_SIDE 8
#define VOL_SLICES 4
#define VOL_SLICE (VOL_SIDE * VOL_SIDE) /* texels */
#define VOL_TEXELS (VOL_SLICE * VOL_SLICES)

#define RED 0xFF0000FFu /* RGBA8, red in the low byte */
#define GREEN 0xFF00FF00u
#define BLUE 0xFFFF0000u

static struct {
    Blob *pool, *tex, *flat;
    uint32_t size, flat_end; /* bytes: of the volume, and what the 2D texture may use */
    uint32_t px[VOL_TEXELS]; /* the texture read last */
    uint32_t at;             /* the texel that was wrong last */
    const char *fail;        /* the first thing that went wrong, and what was there */
    uint32_t fail_got;
} vol;

static const NvnCopyRegion k_side = {0, 0, 0, VOL_SIDE, VOL_SIDE, 1};
static const NvnCopyRegion k_volume = {0, 0, 0, VOL_SIDE, VOL_SIDE, VOL_SLICES};

/* The test goes on: the later steps say more about what is wrong. */
static void vol_fail(const char *what, uint32_t got)
{
    O2N_INFO("NVN self-test: 3D slices: FAILED at \"%s\" (texel %u is 0x%08x)", what, vol.at, got);
    if (!vol.fail) {
        vol.fail = what;
        vol.fail_got = got;
    }
}

static void vol_read(const Blob *tex, const NvnCopyRegion *all)
{
    memset(vol.px, 0, sizeof(vol.px));
    nvn.TextureReadTexels(tex, NULL, all, vol.px);
}

/* Whether the slices read have the texels want[slice], and in[slice] within
   the region box, if there is one. */
static bool vol_is(uint32_t slices, const uint32_t *want, const NvnCopyRegion *box,
                   const uint32_t *in)
{
    for (uint32_t i = 0; i < slices * VOL_SLICE; i++) {
        int x = (int)(i % VOL_SIDE), y = (int)(i / VOL_SIDE % VOL_SIDE), z = (int)(i / VOL_SLICE);
        bool inside = box && z == box->z && x >= box->x && x < box->x + box->width && y >= box->y &&
                      y < box->y + box->height;
        if (vol.px[i] != (inside ? in[z] : want[z])) {
            vol.at = i;
            return false;
        }
    }
    return true;
}

/* Reads the volume, which should have slices of the colours want. If not, it
   is read again after a while: *late says that it was right then. */
static bool vol_check(const char *when, const uint32_t *want, bool *late)
{
    const uint32_t *px = vol.px;
    *late = false;
    vol_read(vol.tex, &k_volume);
    bool ok = vol_is(VOL_SLICES, want, NULL, NULL);
    O2N_INFO("NVN self-test: 3D slices %s: 0x%08x 0x%08x 0x%08x 0x%08x%s", when, px[0],
             px[VOL_SLICE], px[2 * VOL_SLICE], px[3 * VOL_SLICE], ok ? " (right)" : "");
    if (ok) {
        return true;
    }
    O2N_INFO("NVN self-test:   expected 0x%08x 0x%08x 0x%08x 0x%08x; the wrong one is texel %u "
             "(slice %u)",
             want[0], want[1], want[2], want[3], vol.at, vol.at / VOL_SLICE);
    nvn.QueueFinish(&shared.queue);
    svcSleepThread(100000000ll);
    vol_read(vol.tex, &k_volume);
    *late = vol_is(VOL_SLICES, want, NULL, NULL);
    O2N_INFO("NVN self-test:   the same with the queue done and 100 ms later: 0x%08x 0x%08x 0x%08x "
             "0x%08x (%s)",
             px[0], px[VOL_SLICE], px[2 * VOL_SLICE], px[3 * VOL_SLICE],
             *late ? "right now, so it came late" : "still wrong");
    return false;
}

/* Logs how many words of the pool have a colour, and where: between which
   places, counted from the volume. */
static void vol_log_colour(uint32_t colour)
{
    uint32_t words = 0, lo = 0, hi = 0;
    for (uint32_t i = 0; i < VOL_POOL; i += 4) {
        if (!memcmp(test.mem + i, &colour, 4)) {
            lo = words++ ? lo : i;
            hi = i;
        }
    }
    if (words) {
        O2N_INFO("NVN self-test:   value 0x%08x in %u word(s), from %+d to %+d counted from "
                 "the volume (%u bytes)",
                 colour, words, (int)lo - (int)VOL_AT, (int)hi - (int)VOL_AT, vol.size);
    } else {
        O2N_INFO("NVN self-test:   0x%08x: nowhere in the pool", colour);
    }
}

/* Logs which bytes beside the textures changed, and where in the pool the n
   colours are. False if any changed; *first: the first, from the volume's
   start. */
static bool vol_beside_kept(const char *when, const uint32_t *colours, uint32_t n, int *first)
{
    const uint8_t *mem = test.mem;
    uint32_t count = 0, lo = 0, hi = 0;
    for (uint32_t i = vol.flat_end; i < VOL_POOL; i++) {
        if (mem[i] != VOL_MARK && (i < VOL_AT || i >= VOL_AT + vol.size)) {
            lo = count++ ? lo : i;
            hi = i;
        }
    }
    *first = (int)lo - (int)VOL_AT;
    if (count) {
        O2N_INFO("NVN self-test: after %s the 3D texture's memory differs in %u byte(s) that are "
                 "no texture's, lying from %+d to %+d counted from the volume",
                 when, count, *first, (int)hi - (int)VOL_AT);
    } else {
        O2N_INFO("NVN self-test: after %s the 3D texture's memory differs nowhere but in the "
                 "textures",
                 when);
    }
    while (n--) {
        vol_log_colour(*colours++);
    }
    return count == 0;
}

static bool vol_make(const uint32_t *start)
{
    if (!test_memory(0x10000, VOL_POOL)) {
        return false;
    }
    STEP("texture sizes");
    Blob vb, fb;
    texture_describe(&vb, NVN_FORMAT_RGBA8, VOL_SIDE, 1);
    nvn.TextureBuilderSetTarget(&vb, NVN_TARGET_3D);
    nvn.TextureBuilderSetSize3D(&vb, VOL_SIDE, VOL_SIDE, VOL_SLICES);
    texture_describe(&fb, NVN_FORMAT_RGBA8, VOL_SIDE, 1);
    size_t size = nvn.TextureBuilderGetStorageSize(&vb);
    size_t flat_size = nvn.TextureBuilderGetStorageSize(&fb);
    vol.size = (uint32_t)size;
    vol.flat_end = ((uint32_t)flat_size + PAGE - 1) & ~(PAGE - 1);
    if (!size || !flat_size || vol.flat_end > VOL_AT || size > VOL_POOL - VOL_AT) {
        return false;
    }
    memset(test.mem, VOL_MARK, VOL_POOL);
    memset(test.mem, 0, vol.flat_end);
    memset(test.mem + VOL_AT, 0, size);
    armDCacheFlush(test.mem, VOL_POOL);
    STEP("pool");
    vol.pool = pool_new(NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED, test.mem, VOL_POOL);
    if (!vol.pool) {
        return false;
    }
    STEP("textures");
    if (!(vol.tex = texture_new(&vb, vol.pool, VOL_AT)) ||
        !(vol.flat = texture_new(&fb, vol.pool, 0))) {
        return false;
    }
    for (uint32_t i = 0; i < VOL_TEXELS; i++) {
        vol.px[i] = start[i / VOL_SLICE];
    }
    nvn.TextureWriteTexels(vol.tex, NULL, &k_volume, vol.px);
    nvn.MemoryPoolInvalidateMappedRange(vol.pool, 0, VOL_POOL);
    int first;
    vol_beside_kept("the texel write", start, VOL_SLICES, &first);
    return cmd_new();
}

/* Clears of slices, one by the region's z, one by a view's first layer as
   games do it. */
static bool vol_clears(const uint32_t *start)
{
    const float red[4] = {1, 0, 0, 1}, blue[4] = {0, 0, 1, 1};
    bool late;

    /* Does a second clear in a list work at all? On the 2D texture. */
    STEP("two clears of a 2D texture");
    const NvnCopyRegion left = {0, 0, 0, VOL_SIDE / 2, VOL_SIDE, 1};
    const NvnCopyRegion right = {VOL_SIDE / 2, 0, 0, VOL_SIDE / 2, VOL_SIDE, 1};
    record();
    nvn.CommandBufferClearTexture(test.cmd, vol.flat, NULL, &left, red, 0xF);
    nvn.CommandBufferClearTexture(test.cmd, vol.flat, NULL, &right, blue, 0xF);
    if (!record_done()) {
        return false;
    }
    vol_read(vol.flat, &k_side);
    bool both = vol_is(1, (const uint32_t[]){RED}, &right, (const uint32_t[]){BLUE});
    O2N_INFO("NVN self-test: one list clears a 2D texture twice, and its halves are then 0x%08x "
             "and 0x%08x (%s)",
             vol.px[0], vol.px[VOL_SIDE - 1],
             both ? "both landed" : "want 0xff0000ff, 0xffff0000");
    if (!both) {
        vol_fail("two clears of one 2D texture in a list, the second", vol.px[vol.at]);
    }

    STEP("clear of slice 3");
    const NvnCopyRegion slice1 = {0, 0, 1, VOL_SIDE, VOL_SIDE, 1};
    const NvnCopyRegion slice3 = {0, 0, 3, VOL_SIDE, VOL_SIDE, 1};
    record();
    nvn.CommandBufferClearTexture(test.cmd, vol.tex, NULL, &slice3, red, 0xF);
    if (!record_done()) {
        return false;
    }
    const uint32_t want3[VOL_SLICES] = {start[0], start[1], start[2], RED};
    if (!vol_check("slice 3 cleared, chosen by the region's z", want3, &late)) {
        vol_fail(late ? "slice 3 cleared, chosen by the region's z (right only once waited for)"
                      : "only slice 3 cleared, by the region's z",
                 vol.px[vol.at]);
    }

    STEP("clears of slices 1 and 2");
    Blob view;
    nvn.TextureViewSetDefaults(&view);
    nvn.TextureViewSetLayers(&view, 2, 1);
    record();
    nvn.CommandBufferClearTexture(test.cmd, vol.tex, NULL, &slice1, red, 0x1);
    nvn.CommandBufferClearTexture(test.cmd, vol.tex, &view, &k_side, red, 0xF);
    if (!record_done()) {
        return false;
    }
    const uint32_t want[VOL_SLICES] = {start[0], start[1] | 0xFF, RED, RED};
    if (!vol_check("in one list: red of slice 1, then slice 2 through the view", want, &late)) {
        static const char *const k_what[VOL_SLICES][2] = {
            {"slice 0 left as it was", "slice 0 still unharmed (once waited for)"},
            {"red of slice 1 cleared, the list's first clear",
             "red of slice 1 cleared (right only once waited for)"},
            {"slice 2 cleared through the view, the list's second clear",
             "slice 2 cleared through the view (right only once waited for)"},
            {"slice 3 kept its clear", "slice 3 still cleared (once waited for)"},
        };
        vol_fail(k_what[vol.at / VOL_SLICE][late], vol.px[vol.at]);
    }
    return true;
}

/* A slice out, a slice out scaled to a quarter, and a quarter of the 2D
   texture into a corner of a slice. now: what the slices hold, which need
   not be what the clears should have left. */
static bool vol_copies(const uint32_t *now)
{
    const int half = VOL_SIDE / 2, quarter = VOL_SIDE / 4;
    STEP("copy of slice 1 into a 2D texture");
    const NvnCopyRegion slice1 = {0, 0, 1, VOL_SIDE, VOL_SIDE, 1};
    record();
    nvn.CommandBufferCopyTextureToTexture(test.cmd, vol.tex, NULL, &slice1, vol.flat, NULL, &k_side,
                                          0);
    if (!record_done()) {
        return false;
    }
    vol_read(vol.flat, &k_side);
    if (!vol_is(1, &now[1], NULL, NULL)) {
        vol_fail("copy of slice 1 into a 2D texture", vol.px[vol.at]);
    }

    STEP("blit of slice 3 into a 2D texture");
    const uint32_t before = vol.px[0];
    const NvnCopyRegion slice3 = {0, 0, 3, VOL_SIDE, VOL_SIDE, 1};
    const NvnCopyRegion lower_right = {half, half, 0, half, half, 1};
    record();
    nvn.CommandBufferCopyTextureToTexture(test.cmd, vol.tex, NULL, &slice3, vol.flat, NULL,
                                          &lower_right, 0);
    if (!record_done()) {
        return false;
    }
    vol_read(vol.flat, &k_side);
    if (!vol_is(1, &before, &lower_right, &now[3])) {
        vol_fail("blit of slice 3 into a 2D texture", vol.px[vol.at]);
    }

    STEP("blit into slice 2");
    const uint32_t in[VOL_SLICES] = {[2] = vol.px[0]};
    const NvnCopyRegion upper_left = {0, 0, 0, half, half, 1};
    const NvnCopyRegion corner2 = {0, 0, 2, quarter, quarter, 1};
    record();
    nvn.CommandBufferCopyTextureToTexture(test.cmd, vol.flat, NULL, &upper_left, vol.tex, NULL,
                                          &corner2, 0);
    if (!record_done()) {
        return false;
    }
    vol_read(vol.tex, &k_volume);
    if (!vol_is(VOL_SLICES, now, &corner2, in)) {
        vol_fail("blit into slice 2", vol.px[vol.at]);
    }
    return true;
}

/* Slice 1 as a render target, by a view (nvn_dk.c rt_bind). */
static bool vol_target(void)
{
    static uint32_t before[VOL_TEXELS];
    const float green[4] = {0, 1, 0, 1};
    STEP("slice 1 cleared as render target");
    memcpy(before, vol.px, sizeof(before));
    Blob view;
    nvn.TextureViewSetDefaults(&view);
    nvn.TextureViewSetLayers(&view, 1, 1);
    const void *const textures[1] = {vol.tex}, *const views[1] = {&view};
    record();
    nvn.CommandBufferSetRenderTargets(test.cmd, 1, textures, views, NULL, NULL);
    nvn.CommandBufferClearColor(test.cmd, 0, green, 0xF);
    if (!record_done()) {
        return false;
    }
    vol_read(vol.tex, &k_volume);
    for (uint32_t i = 0; i < VOL_TEXELS; i++) {
        bool slice1 = i / VOL_SLICE == 1;
        if (vol.px[i] != (slice1 ? GREEN : before[i])) {
            vol.at = i;
            vol_fail(slice1 ? "slice 1 cleared as a render target"
                            : "slice 1 cleared as render target, the others unharmed",
                     vol.px[i]);
            break;
        }
    }
    return true;
}

/* Titles build their volume effects (fog, clouds) slice by slice; deko3d has
   no such calls for volumes (nvn_dk.c clear_slices, copy_image,
   blit_image). */
static bool slice_test(void *arg)
{
    (void)arg;
    uint32_t start[VOL_SLICES], now[VOL_SLICES];
    for (uint32_t z = 0; z < VOL_SLICES; z++) {
        start[z] = GREEN | z * 0x40 << 16;
    }
    memset(&vol, 0, sizeof(vol));
    if (!vol_make(start) || !vol_clears(start)) {
        return false;
    }
    for (uint32_t z = 0; z < VOL_SLICES; z++) {
        now[z] = vol.px[z * VOL_SLICE];
    }
    int first;
    nvn.MemoryPoolInvalidateMappedRange(vol.pool, 0, VOL_POOL);
    const uint32_t cleared[] = {start[0], start[1] | 0xFF, RED, start[2], start[3]};
    if (!vol_beside_kept("the clears", cleared, 5, &first)) {
        vol.at = 0;
        vol_fail("nothing written outside the texture by the clears", (uint32_t)first);
    }
    if (!vol_copies(now)) {
        return false;
    }
    nvn.MemoryPoolInvalidateMappedRange(vol.pool, 0, VOL_POOL);
    const uint32_t copied[] = {now[1], now[3]};
    if (!vol_beside_kept("the copies and blits", copied, 2, &first)) {
        vol.at = 0;
        vol_fail("nothing written outside the texture by copies and blits",
                 (uint32_t)first);
    }
    if (!vol_target()) {
        return false;
    }
    if (vol.fail) {
        STEP(vol.fail);
        test.got = vol.fail_got;
    }
    return !vol.fail;
}

/* --- the DLSS stand-in ----------------------------------------------------- */

#define DLSS_IN 8
#define DLSS_OUT 16

/* The formats the test runs in. */
enum { DLSS_RGBA8, DLSS_RG11B10F, DLSS_FORMATS };

/* One colour's place in a texel, and the texel that is full of it alone. */
enum { R, G, B };
typedef struct {
    uint8_t shift, bits;
    uint32_t full;
} DlssChannel;

typedef struct {
    uint32_t nvn;
    bool small_float; /* unsigned, 5 bits of exponent; else unorm */
    DlssChannel channel[3];
} DlssFormat;

static const DlssFormat k_dlss_formats[DLSS_FORMATS] = {
    [DLSS_RGBA8] = {NVN_FORMAT_RGBA8, false, {{0, 8, RED}, {8, 8, GREEN}, {16, 8, BLUE}}},
    /* 1.0 is exponent 15: 0x3C0 with 6 bits of mantissa, 0x1E0 with 5. */
    [DLSS_RG11B10F] = {0x3F, true,
                       {{0, 11, 0x3C0u}, {11, 11, 0x3C0u << 11}, {22, 10, 0x1E0u << 22}}},
};

static uint32_t dlss_bits(const DlssFormat *f, uint32_t texel, int channel)
{
    const DlssChannel c = f->channel[channel];
    return texel >> c.shift & ((1u << c.bits) - 1);
}

static float dlss_value(const DlssFormat *f, uint32_t texel, int channel)
{
    uint32_t v = dlss_bits(f, texel, channel);
    if (!f->small_float) {
        return (float)v / (float)((1u << f->channel[channel].bits) - 1);
    }
    uint32_t mantissa_bits = f->channel[channel].bits - 5u;
    uint32_t exponent = v >> mantissa_bits, one = 1u << mantissa_bits;
    float mantissa = (float)(v & (one - 1)) / (float)one;
    return exponent ? ldexpf(1.0f + mantissa, (int)exponent - 15) : ldexpf(mantissa, -14);
}

/* Full in one channel and nothing of the other, within 1/16: the filter and
   FXAA leave a little of it some texels from the seam. By value: near 0 a
   float's bits would allow next to nothing. */
static bool dlss_pure(const DlssFormat *f, uint32_t texel, int full, int none)
{
    if (dlss_value(f, texel, full) >= 15.0f / 16.0f && dlss_value(f, texel, none) <= 1.0f / 16.0f) {
        return true;
    }
    test.got = texel;
    return false;
}

static bool dlss_picture_ok(const DlssFormat *f, const uint32_t *out)
{
    const int half = DLSS_OUT / 2;
    STEP("every output texel written");
    for (int i = 0; i < DLSS_OUT * DLSS_OUT; i++) {
        if (dlss_bits(f, out[i], G) || !(dlss_bits(f, out[i], R) | dlss_bits(f, out[i], B))) {
            test.got = out[i];
            return false;
        }
    }
    STEP("edges blue and red swapped, and upside down");
    for (int y = 0; y < DLSS_OUT; y++) {
        if (y >= half - 2 && y < half + 2) {
            continue; /* the filter mixes the halves here */
        }
        const uint32_t left = out[y * DLSS_OUT], right = out[y * DLSS_OUT + DLSS_OUT - 1];
        if (!dlss_pure(f, y < half ? left : right, R, B) ||
            !dlss_pure(f, y < half ? right : left, B, R)) {
            return false;
        }
    }
    /* A plain copy of texels would have no mixed column. */
    STEP("the seam a filtered mix of red and blue");
    const uint32_t *row = &out[DLSS_OUT / 4 * DLSS_OUT];
    const uint32_t full_red = dlss_bits(f, f->channel[R].full, R);
    const uint32_t full_blue = dlss_bits(f, f->channel[B].full, B);
    for (int x = half - 2; x < half + 2; x++) {
        uint32_t r = dlss_bits(f, row[x], R), b = dlss_bits(f, row[x], B);
        if (r && r < full_red && b && b < full_blue) {
            return true;
        }
    }
    test.got = row[half - 1];
    return false;
}

static bool dlss_evaluate(const DlssFormat *f, void *network, void **storage)
{
    /* As large as the game's own: builder 0x108 bytes, parameters 128. */
    static _Alignas(16) uint8_t builder[0x108], params[128];
    static uint32_t in_px[DLSS_IN * DLSS_IN], out_px[DLSS_OUT * DLSS_OUT];
    STEP("textures");
    Blob b, *in, *out;
    texture_describe(&b, (int)f->nvn, DLSS_IN, 1);
    if (!(in = texture_new(&b, &shared.pool, AT_DLSS_IN))) {
        return false;
    }
    texture_describe(&b, (int)f->nvn, DLSS_OUT, 1);
    if (!(out = texture_new(&b, &shared.pool, AT_DLSS_OUT))) {
        return false;
    }
    /* Four fields, red and blue crosswise; the output is green before. */
    for (int i = 0; i < DLSS_IN * DLSS_IN; i++) {
        bool left = i % DLSS_IN < DLSS_IN / 2, top = i / DLSS_IN < DLSS_IN / 2;
        in_px[i] = f->channel[left == top ? R : B].full;
    }
    for (int i = 0; i < DLSS_OUT * DLSS_OUT; i++) {
        out_px[i] = f->channel[G].full;
    }
    const NvnCopyRegion in_all = {0, 0, 0, DLSS_IN, DLSS_IN, 1};
    const NvnCopyRegion out_all = {0, 0, 0, DLSS_OUT, DLSS_OUT, 1};
    nvn.TextureWriteTexels(in, NULL, &in_all, in_px);
    nvn.TextureWriteTexels(out, NULL, &out_all, out_px);

    STEP("network");
    nvn.DlssNetworkBuilderSetDefaults(builder);
    nvn.DlssNetworkBuilderSetDevice(builder, &shared.dev);
    nvn.DlssNetworkBuilderSetOutputResolution(builder, DLSS_OUT, DLSS_OUT);
    nvn.DlssNetworkBuilderSetMethod(builder, 0); /* twice the size */
    int w = 0, h = 0, min_w = 0, min_h = 0, max_w = 0, max_h = 0;
    float sharpness = -1.0f;
    if (!nvn.DlssNetworkBuilderGetOptimalSettings(builder, &w, &h, &min_w, &min_h, &max_w, &max_h,
                                                  &sharpness) ||
        w != DLSS_IN || h != DLSS_IN || min_w > w || max_w < w || min_h > h || max_h < h) {
        test.got = (uint32_t)w << 16 | (uint32_t)h;
        return false;
    }
    size_t size = nvn.DlssNetworkBuilderGetStorageSize(builder);
    *storage = size ? memalign(0x1000, size) : NULL;
    nvn.DlssNetworkBuilderSetStorage(builder, *storage, size);
    if (!nvn.DlssNetworkInitialize(network, builder)) {
        return false;
    }
    nvn.DlssParametersSetDefaults(params);
    nvn.DlssParametersSetInputColor(params, in, NULL);
    nvn.DlssParametersSetOutputColor(params, out, NULL);
    nvn.DlssParametersSetInputSubrectangleSize(params, DLSS_IN, DLSS_IN);

    bool ok = cmd_new();
    if (ok) {
        STEP("evaluation");
        record();
        nvn.CommandBufferEvaluateDlss(test.cmd, network, params);
        ok = record_done();
    }
    if (ok) {
        memset(out_px, 0, sizeof(out_px));
        nvn.TextureReadTexels(out, NULL, &out_all, out_px);
        ok = dlss_picture_ok(f, out_px);
    }
    nvn.DlssNetworkFinalize(network);
    return ok;
}

/* DLSS as a title asks for it (nvn.c nvnCommandBufferEvaluateDlss): done by a
   filtered copy, or by the runtime's upscaler when the scene has one set. */
static bool dlss_test(void *which)
{
    static _Alignas(16) uint8_t network[0x800]; /* as large as the game's */
    void *storage = NULL;
    STEP("memory");
    bool ok = test.ctl && dlss_evaluate(&k_dlss_formats[*(const int *)which], network, &storage);
    test_finalize();
    free(storage);
    return ok;
}

/* --- the first test: one frame --------------------------------------------- */

#define TARGET_SIDE 64
#define TEXEL_SIDE 16

/* About half, which may round either way. */
static bool near_level(uint32_t v, uint32_t level)
{
    return v == level || v == level + 1;
}

/* A linear 64x64 render target at off in the shared pool: its builder and the
   bytes it needs. */
static size_t target_describe(Blob *b, int64_t off)
{
    texture_describe(b, NVN_FORMAT_RGBA8, TARGET_SIDE, 1);
    nvn.TextureBuilderSetFlags(b, NVN_TEX_LINEAR_RENDER_TARGET);
    nvn.TextureBuilderSetStride(b, TARGET_SIDE * 4);
    nvn.TextureBuilderSetStorage(b, &shared.pool, off);
    return nvn.TextureBuilderGetStorageSize(b);
}

/* Records a clear of a target on command memory of its own; the handle. */
static uint64_t record_clear(Blob *cmd, void *ctl, int64_t cmd_off, size_t cmd_size,
                             const Blob *target, const float *colour)
{
    const void *const targets[1] = {target};
    nvn.CommandBufferAddCommandMemory(cmd, &shared.pool, cmd_off, cmd_size);
    nvn.CommandBufferAddControlMemory(cmd, ctl, CTL_SIZE);
    nvn.CommandBufferBeginRecording(cmd);
    nvn.CommandBufferSetRenderTargets(cmd, 1, targets, NULL, NULL, NULL);
    nvn.CommandBufferClearColor(cmd, 0, colour, 0xF);
    return nvn.CommandBufferEndRecording(cmd);
}

/* The target's first texel, once the GPU has cleared it. */
static uint32_t target_texel(int64_t off)
{
    uint32_t texel;
    nvn.MemoryPoolInvalidateMappedRange(&shared.pool, off, TARGET_SIDE * 4);
    memcpy(&texel, shared.mem + off, 4);
    return texel;
}

/* How the pattern lies in the storage of the texture it was written to, for
   people who read the log. */
static const char *texel_storage(const uint32_t *pattern, size_t size)
{
    const uint8_t *mem = shared.mem + AT_TEXEL;
    nvn.MemoryPoolInvalidateMappedRange(&shared.pool, AT_TEXEL, size);
    if (!memcmp(mem, pattern, size)) {
        return "in linear order";
    }
    for (size_t i = 0; i < size; i++) {
        if (mem[i]) {
            return "tiled";
        }
    }
    return "not in memory yet (GPU cache)";
}

/* Texels written to a tiled texture and read back (nvn_dk.c texels). */
static bool texel_test(void)
{
    static uint32_t pattern[TEXEL_SIDE * TEXEL_SIDE], back[TEXEL_SIDE * TEXEL_SIDE];
    for (uint32_t i = 0; i < TEXEL_SIDE * TEXEL_SIDE; i++) {
        pattern[i] = 0xFF000000u | i * 0x00010203u;
    }
    Blob b;
    static Blob tex;
    bool ok = false;
    const char *storage = "not checked";
    texture_describe(&b, NVN_FORMAT_RGBA8, TEXEL_SIDE, 1);
    nvn.TextureBuilderSetStorage(&b, &shared.pool, AT_TEXEL);
    if (nvn.TextureBuilderGetStorageSize(&b) <= AT_CMD - AT_TEXEL &&
        nvn.TextureInitialize(&tex, &b)) {
        const NvnCopyRegion all = {0, 0, 0, TEXEL_SIDE, TEXEL_SIDE, 1};
        nvn.TextureWriteTexels(&tex, NULL, &all, pattern);
        nvn.TextureReadTexels(&tex, NULL, &all, back);
        ok = !memcmp(pattern, back, sizeof(pattern));
        storage = texel_storage(pattern, sizeof(pattern));
        nvn.TextureFinalize(&tex);
    }
    O2N_INFO("NVN self-test: texels of a block-linear texture, written and read: %s (number 17 is "
             "0x%08x and should be 0x%08x; the storage is %s)",
             ok ? "ok" : "WRONG", back[17], pattern[17], storage);
    return ok;
}

/* What is known of the late submit when it ends. */
typedef struct {
    int waited;
    uint32_t pixel;
} LateResult;

/* What went wrong, or NULL. */
static const char *late_submit(void *ctl, LateResult *r)
{
    static Blob tex, cmd;
    static const float colour[4] = {0.25f, 1.0f, 0.5f, 1.0f};
    Blob b;
    if (!ctl) {
        return "no memory";
    }
    if (target_describe(&b, AT_LATE) > AT_TEXEL - AT_LATE || !nvn.TextureInitialize(&tex, &b)) {
        return "no texture";
    }
    if (!nvn.CommandBufferInitialize(&cmd, &shared.dev)) {
        nvn.TextureFinalize(&tex);
        return "no command buffer";
    }
    const uint64_t handle = record_clear(&cmd, ctl, AT_LATE_CMD, LATE_CMD_SIZE, &tex, colour);
    nvn.TextureFinalize(&tex);
    if (handle) {
        r->waited = submit_wait(handle);
        r->pixel = target_texel(AT_LATE);
    }
    nvn.CommandBufferFinalize(&cmd);
    if (!handle) {
        return "the recording has no handle";
    }
    if (!sync_passed(r->waited)) {
        return "the sync did not pass";
    }
    const uint32_t px = r->pixel;
    const bool cleared = near_level(px & 0xFF, 0x3F) && (px >> 8 & 0xFF) == 0xFF &&
                         near_level(px >> 16 & 0xFF, 0x7F) && px >> 24 == 0xFF;
    return cleared ? NULL : "the clear did not land";
}

/* On the console a command buffer holds a target's address, so a game may
   finalize the texture before it submits: the clear still has to land
   (nvn_dk.c tex_fini). */
static void late_submit_test(void)
{
    LateResult r = {.waited = -1};
    void *const ctl = malloc(CTL_SIZE);
    const char *const wrong = late_submit(ctl, &r);
    free(ctl);
    if (wrong) {
        O2N_ERR("NVN self-test: a render target that is finalized after recording, but before the "
                "submit, FAILED: %s (sync wait %d; the pixel is 0x%08x, where about 0xff80ff40 is "
                "right)",
                wrong, r.waited, r.pixel);
    } else {
        O2N_INFO("NVN self-test: a render target that is finalized after recording, but before the "
                 "submit, gets its drawing (pixel 0x%08x)",
                 r.pixel);
    }
}

/* A request without arguments to the service thread. The error of the way
   there, or 0 and the request's own in *result. */
static uint32_t service_op(uint32_t op, uint32_t *result)
{
    NvnCall call = {.op = op};
    const uint32_t rc = o2n_gfx_run(o2n_nvn_service, &call, NVN_RPC_MS);
    *result = call.result;
    return rc;
}

/* An error that deko3d reports must reach the caller, not stop the runtime.
   The line before says so far so good, in case it does stop. */
static bool guard_test(bool frame_ok)
{
    O2N_INFO("NVN self-test: readback %s; the error that deko3d reports next is made on purpose, "
             "to see that it is caught",
             frame_ok ? "ok" : "wrong");
    uint32_t result;
    const uint32_t rc = service_op(NC_GUARD_TEST, &result);
    const bool caught = !(rc | result);
    O2N_INFO("NVN self-test: deko3d error guard %s (0x%x / 0x%x)", caught ? "works" : "FAILED",
             rc, result);
    return caught;
}

/* --- verdicts -------------------------------------------------------------- */

/* What the runtime reads: 1 works, 2 does not, 3 while the test runs. None of
   these fails the self-test; games are served another way then. */
static uint8_t verdict(bool ok)
{
    return ok ? 1 : 2;
}

static void decide_virtual_pools(void)
{
    VpoolDepth depth = {.step = "not reached"};
    g_nvn_tested.rekind = 3;
    bool ok = test_run(vpool_test, &depth);
    g_nvn_tested.vpool = verdict(ok);
    g_nvn_tested.rekind = verdict(ok && depth.ok);
    g_nvn_tested.giveback = 2; /* not without virtual pools */
    if (!ok) {
        O2N_ERR("NVN self-test: virtual memory pools FAILED at \"%s\" (word 0x%08x); a game's "
                "virtual pool is then only another name for one physical pool",
                test.step, test.got);
        return;
    }
    O2N_INFO("NVN self-test: virtual memory pools work: range, page map, a second map and a "
             "texture, as the GPU read them back");
    if (depth.ok) {
        O2N_INFO_LONG("NVN self-test: depth textures in a virtual memory pool work: the pages "
                      "get the depth kind, and the GPU reads %s what it reads from one in a "
                      "normal pool (first differing word 0x%08x); a colour texture put on the "
                      "same page afterwards reads %s",
                      test.depth.same ? "exactly as" : "NOT as",
                      test.depth.same ? 0u : test.depth.word,
                      depth.colour_ok ? "the same" : "WRONG");
    } else {
        O2N_ERR("NVN self-test: depth textures in virtual memory pools FAILED at \"%s\" (word "
                "0x%08x); the kind of their pages is not changed from what MapVirtual gave",
                depth.step, depth.got);
    }

    g_nvn_tested.giveback = 3;
    ok = test_run(gb_test, NULL);
    g_nvn_tested.giveback = verdict(ok);
    if (ok) {
        O2N_INFO("NVN self-test: memory given back from GPU-only pools works: the GPU reads "
                 "right after zero pages went back, a virtual pool's map waited for its use, a "
                 "texture's window was mapped and a CPU touch mapped a page again");
    } else {
        O2N_ERR("NVN self-test: giving memory back from GPU-only pools FAILED at \"%s\" (0x%x); "
                "pools of the game keep theirs",
                test.step, test.got);
    }
}

static void decide_image_mappings(void)
{
    memset(&g_nv_steps, 0, sizeof(g_nv_steps));
    g_nvn_tested.ximg = 3;
    nv_step("before");
    bool ok = test_run(ximg_test, NULL);
    nv_step("after");
    O2N_INFO_LONG("NVN self-test: what 128 KiB of image mappings cost the GPU driver (GetStatus, "
                  "KiB): %s",
                  g_nv_steps.text);
    g_nvn_tested.ximg = verdict(ok);
    if (ok) {
        O2N_INFO("NVN self-test: image mappings of the runtime's own work (\"%s\"): colour "
                 "textures read as in a normal pool, depth textures %s (first differing word "
                 "0x%08x)",
                 test.step, test.depth.same ? "too" : "differently",
                 test.depth.same ? 0u : test.depth.word);
    } else {
        O2N_ERR("NVN self-test: the runtime's mappings for images FAILED at \"%s\" (0x%08x); where "
                "a block has none from deko3d, its textures are left out of the picture",
                test.step, test.got);
    }

    g_nvn_tested.ximg_offpage = 0; /* not tested: off */
    if (!ok || g_nvn_tested.rekind != 1) {
        return;
    }
    g_nvn_tested.ximg_offpage = 3;
    ok = test_run(ximg_offpage_test, NULL);
    g_nvn_tested.ximg_offpage = verdict(ok);
    if (ok) {
        O2N_INFO("NVN self-test: a depth texture that does not start on a 64 KiB page works in "
                 "image mappings of the runtime's own: the GPU clears and reads it like one "
                 "that does, and the colour textures beside it on its first and last page are "
                 "intact");
    } else {
        O2N_ERR("NVN self-test: depth textures that begin inside a 64 KiB page FAILED at \"%s\" "
                "(0x%08x); draws of games go without such textures",
                test.step, test.got);
    }
}

static void decide_cut_textures(void)
{
    bool cpu = false, cpu_ok = false;
    bool ok = test_run(cut_test, &cpu);
    if (ok) {
        O2N_INFO("NVN self-test: texture_size works: a level read from a texture without its "
                 "largest ones is the same as from the full texture");
        cpu = true;
        cpu_ok = test_run(cut_test, &cpu);
        if (cpu_ok) {
            O2N_INFO("NVN self-test: textures with levels left out work in a pool the CPU may "
                     "touch, too (what is there at init is converted from the cut on)");
        } else {
            O2N_ERR("NVN self-test: cutting levels off textures in pools the CPU can reach FAILED "
                    "at \"%s\" (0x%08x); those textures stay whole",
                    test.step, test.got);
        }
    } else {
        O2N_ERR("NVN self-test: texture_size FAILED at \"%s\" (0x%08x), so it is not used: all "
                "textures keep all levels",
                test.step, test.got);
    }
    /* Last: the test itself leaves g_nvn_tested.cut at 0. */
    __atomic_store_n(&g_nvn_tested.cut_cpu, verdict(cpu_ok), __ATOMIC_RELEASE);
    __atomic_store_n(&g_nvn_tested.cut, verdict(ok), __ATOMIC_RELEASE);
}

/* The rest decides nothing: Diagnostics only. */
static void report_shader_pool(void)
{
    if (test_run(shader_pool_test, NULL)) {
        O2N_INFO("NVN self-test: data in a shader code pool works: what the CPU wrote is what "
                 "the GPU copies from the address made up for the pool");
    } else {
        O2N_ERR("NVN self-test: data in a shader code pool FAILED at \"%s\" (0x%08x); a game "
                "that keeps buffers, descriptors or textures in one gets wrong data",
                test.step, test.got);
    }
}

static void report_converted_data(void)
{
    if (test_run(remake_test, NULL)) {
        O2N_INFO("NVN self-test: texture data outlives its pool: finalize puts converted "
                 "textures back in the Switch 2's order, and a new pool over them reads the "
                 "same");
    } else {
        O2N_ERR("NVN self-test: texture data does not outlive its pool: FAILED at \"%s\" "
                "(0x%08x); where a game makes a pool over an old one's textures, their 32-byte "
                "chunks may be swapped",
                test.step, test.got);
    }
    if (test_run(rawinit_test, NULL)) {
        O2N_INFO("NVN self-test: Switch 2 tiled data already in a CPU-visible texture at init "
                 "is converted there, and reads like data flushed later; a second texture "
                 "over it converts nothing again but levels that the first did not have; "
                 "mostly flat data is converted again when it is written again");
    } else {
        O2N_ERR("NVN self-test: converting Switch 2 tiling that the CPU wrote before the init "
                "FAILED at \"%s\" (0x%08x); such textures may show pairs of 32-byte pieces swapped",
                test.step, test.got);
    }
}

static void report_effects(void)
{
    for (int i = 0; i < DLSS_FORMATS; i++) {
        if (test_run(dlss_test, &i)) {
            O2N_INFO("NVN self-test: DLSS stand-in: with format 0x%x an 8x8 picture comes out as "
                     "16x16, smooth and not upside down",
                     k_dlss_formats[i].nvn);
        } else {
            O2N_ERR("NVN self-test: the DLSS stand-in FAILED in format 0x%x at \"%s\" (0x%08x); "
                    "where a game uses DLSS, old frames or nothing may show",
                    k_dlss_formats[i].nvn, test.step, test.got);
        }
    }
    if (test_run(slice_test, NULL)) {
        O2N_INFO("NVN self-test: clears, copies and blits of single slices of a 3D texture work "
                 "(of 4 slices, 1 to 3 cleared by region, by view and with a channel mask, 1 "
                 "copied out, 3 blitted out, 2 blitted into, 1 cleared as a render target; 0 "
                 "and the memory around stay)");
    } else {
        O2N_ERR("NVN self-test: single slices of 3D textures (clear, copy, blit) FAILED at \"%s\" "
                "(0x%08x); fog and other volumes in games can come out wrong",
                test.step, test.got);
    }
}

/* --- all of it ------------------------------------------------------------- */

/* With the first test's command buffer, target and queue still there: a game
   has other objects alive too. */
static bool run_frame(Blob *cmd, void *ctl, const Blob *target)
{
    static const float colour[4] = {1.0f, 0.5f, 0.25f, 1.0f};
    uint64_t handle = record_clear(cmd, ctl, AT_CMD, CMD_SIZE, target, colour);
    if (!handle) {
        O2N_ERR("NVN self-test: recording gave no handle");
        return false;
    }
    int waited = submit_wait(handle);
    uint32_t px = target_texel(AT_TARGET);
    O2N_INFO("NVN self-test: sync wait %d, pixel 0x%08x (0xff4080ff or close to it is right)",
             waited, px);
    bool ok = sync_passed(waited) && (px & 0xFF) == 0xFF && near_level(px >> 8 & 0xFF, 0x7F) &&
              near_level(px >> 16 & 0xFF, 0x3F) && px >> 24 == 0xFF;
    ok &= texel_test();

    const bool diagnostics = g_o2n_gfx.diagnostics;
    if (diagnostics) {
        late_submit_test();
        ok &= guard_test(ok);
    } else {
        O2N_INFO("NVN self-test: Diagnostics is off, so checks that nothing depends on are left "
                 "out");
    }
    decide_virtual_pools();
    decide_image_mappings();
    if (diagnostics) {
        report_shader_pool();
    }
    decide_cut_textures();
    if (diagnostics) {
        report_converted_data();
        report_effects();
    }
    return ok;
}

static bool run_target(void *ctl)
{
    static Blob target, cmd;
    Blob b;
    size_t size = target_describe(&b, AT_TARGET);
    O2N_INFO("NVN self-test: a linear RGBA8 render target of 64x64 takes 0x%lx bytes",
             (unsigned long)size);
    if (size > AT_CMD || !nvn.TextureInitialize(&target, &b)) {
        return false;
    }
    bool ok = false;
    if (nvn.CommandBufferInitialize(&cmd, &shared.dev)) {
        ok = run_frame(&cmd, ctl, &target);
        nvn.CommandBufferFinalize(&cmd);
    }
    nvn.TextureFinalize(&target);
    return ok;
}

static bool run_device(void *ctl)
{
    Blob b;
    bool ok = false;
    nvn.DeviceBuilderSetDefaults(&b);
    if (!nvn.DeviceInitialize(&shared.dev, &b)) {
        return false;
    }
    nvn.MemoryPoolBuilderSetDefaults(&b);
    nvn.MemoryPoolBuilderSetDevice(&b, &shared.dev);
    nvn.MemoryPoolBuilderSetFlags(&b, NVN_POOL_CPU_CACHED | NVN_POOL_GPU_CACHED);
    nvn.MemoryPoolBuilderSetStorage(&b, shared.mem, SHARED_SIZE);
    if (nvn.MemoryPoolInitialize(&shared.pool, &b)) {
        nvn.QueueBuilderSetDefaults(&b);
        nvn.QueueBuilderSetDevice(&b, &shared.dev);
        if (nvn.QueueInitialize(&shared.queue, &b)) {
            if (nvn.SyncInitialize(&shared.sync, &shared.dev)) {
                ok = run_target(ctl);
                nvn.SyncFinalize(&shared.sync);
            }
            nvn.QueueFinalize(&shared.queue);
        }
        nvn.MemoryPoolFinalize(&shared.pool);
    }
    nvn.DeviceFinalize(&shared.dev);
    return ok;
}

static bool run(void)
{
    if (!nvn_resolve()) {
        return false;
    }
    void *ctl = malloc(CTL_SIZE);
    shared.mem = memalign(0x1000, SHARED_SIZE);
    bool ok = false;
    if (shared.mem && ctl) {
        memset(shared.mem, 0, SHARED_SIZE);
        armDCacheFlush(shared.mem, SHARED_SIZE);
        ok = run_device(ctl);
    } else {
        O2N_ERR("NVN self-test: not run, as there is no memory for its 1 MiB pool");
    }
    /* This closes deko3d only when no object of it is left. */
    uint32_t result;
    const uint32_t rc = service_op(NC_DEVICE_RESET, &result);
    if (rc || result) {
        O2N_ERR("NVN self-test: closing the deko3d device: 0x%x / 0x%x", rc, result);
    }
    free(shared.mem);
    free(ctl);
    return ok;
}

void o2n_nvn_selftest(void)
{
    const u64 begin = armGetSystemTick();
    const char *result = run() ? "PASSED (the GPU ran recorded commands, and the CPU read back "
                                 "what they made)"
                               : "FAILED (see above)";
    O2N_INFO("NVN self-test: %s, in %lu ms", result,
             (unsigned long)(armTicksToNs(armGetSystemTick() - begin) / 1000000ULL));
}
