// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * Frame generation (o2n/lsfg.h), NVN service thread.
 *
 * The session follows lsfg-deko3d's plan (third_party/lsfg-deko3d): the
 * cache (manifest and one compute shader a pass, prepared on the PC) gives
 * the image graph; backend::accept sizes its images for the output;
 * backend::bind gives each dispatch's textures, storage images and uniform
 * buffer for the frame's phase; waves orders the dispatches with as few
 * barriers as graph order allows. This file owns the deko3d side: one
 * memory block each for code, images, descriptors, uniforms and commands,
 * a queue and a command buffer of its own.
 *
 * Per game frame (o2n_lsfg_run): wait for the game queue's fence (the
 * frame is in history image frame % 2), bind the descriptor sets, record
 * the dispatches of the stages wanted (the prepass always, so the flow
 * history stays whole; the generation stage once the history is warm),
 * signal the caller's fence. The GPU time of the passes is read back two
 * frames later from timestamps and logged every 600 frames.
 */
#include <o2n/lsfg.h>
#include <o2n/lsfg_status.h>

#include <lsfg/backend/binding.hpp>
#include <lsfg/backend/cache_load.hpp>
#include <lsfg/backend/layout.hpp>
#include <lsfg/backend/schedule.hpp>
#include <lsfg/backend/waves.hpp>
#include <lsfg/common/cache_store.hpp>
#include <lsfg/common/dksh.hpp>
#include <lsfg/common/image_graph.hpp>

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <vector>

extern "C" {
#include <switch.h>
#include <o2n/boot.h>
#include <o2n/log.h>
/* From nvn_priv.h, which is C only. */
DkMemBlock o2n_nvn_memblock(const DkMemBlockMaker *maker);
uint32_t o2n_nvn_dk_errors(void);
void o2n_nvn_queues_wait(void);
}

namespace backend = lsfg::backend;
namespace graph = lsfg::graph;

namespace {

constexpr uint32_t kSlices = 3;             /* command lists in flight */
constexpr uint32_t kCmdSize = 0x30000;      /* command memory a list */
constexpr uint32_t kQueueFrames = 4;        /* frames of dispatches the queue's own ring holds */
constexpr uint32_t kJobCmdBytes = 1024;     /* queue ring bytes a compute dispatch takes in deko3d 0.5.0 */
constexpr uint32_t kMaxQueueJobs = 1024;    /* cap on the queue's compute job slots */
constexpr uint32_t kScratch = 0x10000;      /* per-warp scratch deko3d gives */
constexpr uint32_t kLogEvery = 600;
constexpr uint32_t kRecordEvery = 1800;     /* game frames: how old the status record may get */
constexpr float kMidpoint = 0.5f;           /* the generated frame's time */

uint32_t align_up(uint64_t v, uint32_t a)
{
    return (uint32_t)((v + a - 1) / a * a);
}

struct Session {
    bool tried = false, ready = false;
    bool in_run = false; /* o2n_lsfg_run has begun and not returned */
    DkDevice dev = nullptr;
    graph::Config config{};
    lsfg::cache::Loaded cache;
    backend::Schedule schedule{};
    backend::Plan plan;
    backend::DescriptorLayout desc;
    std::vector<std::vector<backend::waves::Step>> waves;
    DkMemBlock code = nullptr, images_mem = nullptr, desc_mem = nullptr, data = nullptr;
    std::vector<DkShader> shaders;
    std::vector<DkImage> images;
    uint32_t generated = UINT32_MAX;
    uint32_t width = 0, height = 0;
    uint32_t frame = 0, warmup = 0;
    DkQueue q = nullptr;
    DkCmdBuf cb = nullptr;
    uint32_t slice = 0;
    std::array<DkFence, kSlices> fence{};
    std::array<bool, kSlices> armed{};
    std::array<bool, kSlices> timed{};
    uint32_t uni_size = 0, o_uni = 0, o_ts = 0, o_cmd = 0, data_size = 0;
    uint64_t total_bytes = 0;
    uint32_t queue_cmd_bytes = 0, queue_jobs = 0; /* the private queue's ring and job slots */
    uint64_t gpu_ns = 0, gpu_max_ns = 0, runs = 0, generated_frames = 0;
    uint64_t diag_gpu_us = 0, diag_slice_wait_us = 0;
    uint32_t timed_n = 0, diag_miss_ts = 0;
    /* The status record (o2n/lsfg_status.h) for the game's log folder: what
       the run reached. Written at setup and off, and by o2n_lsfg_flush_status
       outside the guarded per-frame call; never from inside it. The status
       thread keeps its counts up to date (o2n_nvn_lsfg_status), so all of it
       is under g_st_lock. */
    o2n_lsfg_state_t st_state = O2N_LSFG_STATE_OFF;
    char st_reason[64] = {};
    bool st_partial = false, st_dirty = false;
    uint64_t st_runs = 0; /* the game frames in the record as it was written last */
    char cache_key[40] = {};
};

/* Made at the first setup: a global with constructors and destructors
   would need static initialisation, which the runtime does not run. */
Session *gp = nullptr;
#define g (*gp)
Mutex g_st_lock;
Mutex g_st_file_lock; /* taken before g_st_lock */
bool g_went_background; /* and the record was not written since (o2n_nvn_lsfg_background) */

struct StatusLock {
    StatusLock() { mutexLock(&g_st_lock); }
    ~StatusLock() { mutexUnlock(&g_st_lock); }
};

DkMemBlock make_block(uint32_t size, uint32_t flags)
{
    DkMemBlockMaker mm;
    dkMemBlockMakerDefaults(&mm, g.dev, align_up(size ? size : 1, DK_MEMBLOCK_ALIGNMENT));
    mm.flags = flags;
    DkMemBlock b = o2n_nvn_memblock(&mm);
    if (b) {
        g.total_bytes += align_up(size ? size : 1, DK_MEMBLOCK_ALIGNMENT);
    }
    return b;
}

void drop_block(DkMemBlock &b)
{
    if (b) {
        g.total_bytes -= dkMemBlockGetSize(b);
        dkMemBlockDestroy(b);
        b = nullptr;
    }
}

/* What make_sized made. */
void drop_sized()
{
    if (g.q) {
        dkQueueWaitIdle(g.q);
    }
    if (g.cb) {
        dkCmdBufDestroy(g.cb);
        g.cb = nullptr;
    }
    drop_block(g.images_mem);
    drop_block(g.desc_mem);
    drop_block(g.data);
}

void release()
{
    drop_sized();
    if (g.q) {
        dkQueueDestroy(g.q);
        g.q = nullptr;
    }
    drop_block(g.code);
    g.ready = false;
}

/* Records the status; the file is written by write_status_now. */
void note_status(o2n_lsfg_state_t state, const char *reason, bool partial)
{
    const StatusLock lock;
    g.st_state = state;
    /* The reason without the log line's advice in brackets: what Settings
       shows, cut to the record's size. */
    size_t n = 0;
    if (reason) {
        const char *advice = std::strstr(reason, " (");
        n = advice ? (size_t)(advice - reason) : std::strlen(reason);
    }
    n = std::min(n, sizeof(g.st_reason) - 1);
    std::memcpy(g.st_reason, reason ? reason : "", n);
    g.st_reason[n] = '\0';
    g.st_partial = partial;
    g.st_dirty = true;
}

/* Writes the file when the record changed; with `aged` also when its counts
   are a minute old, and once when the game went to the background: it may go
   on drawing there, so not for each new count. g_st_file_lock is held, so
   that the newest record is written last. Nobody waits for the card with g_st_lock. */
void write_status_locked(bool aged)
{
    o2n_lsfg_status_t st;
    {
        const StatusLock lock;
        const bool went = aged && __atomic_exchange_n(&g_went_background, false, __ATOMIC_ACQ_REL);
        const uint32_t every = went ? 1 : kRecordEvery;
        if (!g.st_dirty && !(aged && g.runs - g.st_runs >= every)) {
            return;
        }
        g.st_dirty = false;
        g.st_runs = g.runs;
        const char *build = "", *attempt = "";
        o2n_summary_ids(&build, &attempt);
        o2n_lsfg_status_fill(&st, g.st_state, g.st_reason, build, attempt, g.cache_key, g.runs,
                             g.generated_frames, g.st_partial);
    }
    char path[512];
    o2n_log_path(path, sizeof(path), "%s", O2N_LSFG_STATUS_FILE);
    if (!o2n_lsfg_status_write(path, &st)) {
        O2N_ERR("NVN: frame gen: cannot write %s", path);
    }
}

/* File I/O: only where setup already reads the cache, or at off, never from
   o2n_lsfg_run (its caller guards it against faults). */
void write_status_now(bool aged = false)
{
    mutexLock(&g_st_file_lock);
    write_status_locked(aged);
    mutexUnlock(&g_st_file_lock);
}

/* The state and a stop's reason stay; the run ended, so the record is
   complete. */
void status_complete()
{
    const StatusLock lock;
    g.st_partial = false;
    g.st_dirty = true;
}

bool fail(const char *what, lsfg::ErrorCode code = lsfg::ErrorCode::ok)
{
    if (code != lsfg::ErrorCode::ok) {
        const std::string_view n = lsfg::error_name(code);
        O2N_ERR("NVN: frame gen: %s (%.*s); off for this run", what, (int)n.size(), n.data());
    } else {
        O2N_ERR("NVN: frame gen: %s; off for this run", what);
    }
    /* What failed; the error's name is in the log line. */
    note_status(O2N_LSFG_STATE_FALLBACK, what, false);
    release();
    write_status_now(); /* fail runs in setup, outside the guard */
    return false;
}

/* An error while the session's images may still be in use on the GPU:
   stop using it; o2n_lsfg_off frees it after the caller's queue is idle. */
bool stop(const char *what)
{
    O2N_ERR("NVN: frame gen: %s; off for this run", what);
    g.ready = false;
    note_status(O2N_LSFG_STATE_FALLBACK, what, true);
    return false;
}

bool load_shaders()
{
    backend::Arena arena;
    std::vector<uint32_t> off;
    off.reserve(g.cache.passes.size());
    for (const auto &p : g.cache.passes) {
        lsfg::dksh::FileHeader h;
        if (p.dksh.size() < sizeof(h)) {
            return false;
        }
        std::memcpy(&h, p.dksh.data(), sizeof(h));
        if (h.magic != lsfg::dksh::magic || (uint64_t)h.control_size + h.code_size > p.dksh.size()) {
            return false;
        }
        off.push_back(arena.place(h.code_size + DK_SHADER_CODE_UNUSABLE_SIZE,
                                  DK_SHADER_CODE_ALIGNMENT));
    }
    if (arena.overflowed()) {
        return false;
    }
    g.code = make_block(arena.block_size(), DkMemBlockFlags_CpuUncached |
                                                DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code);
    if (!g.code) {
        return false;
    }
    auto *cpu = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(g.code));
    g.shaders.resize(g.cache.passes.size());
    const uint32_t e0 = o2n_nvn_dk_errors();
    for (size_t i = 0; i < g.cache.passes.size(); i++) {
        const auto &p = g.cache.passes[i];
        lsfg::dksh::FileHeader h;
        std::memcpy(&h, p.dksh.data(), sizeof(h));
        std::memcpy(cpu + off[i], p.dksh.data() + h.control_size, h.code_size);
        DkShaderMaker sm;
        dkShaderMakerDefaults(&sm, g.code, off[i]);
        sm.control = p.dksh.data();
        dkShaderInitialize(&g.shaders[i], &sm);
        if (o2n_nvn_dk_errors() != e0 || !dkShaderIsValid(&g.shaders[i])) {
            return false;
        }
    }
    return true;
}

bool make_images()
{
    const backend::Request req{
        .config = g.config,
        .precision = lsfg::cache::Precision::high,
        .output = {g.width, g.height},
        .memory_budget_bytes = O2N_LSFG_BUDGET,
    };
    backend::Rejection why;
    if (!backend::accept(g.cache, req, g.plan, why)) {
        O2N_ERR("NVN: frame gen: the plan for %ux%u was refused: %.*s (%llu of %llu)", g.width,
                g.height, (int)why.reason.size(), why.reason.data(),
                (unsigned long long)why.observed, (unsigned long long)why.allowed);
        return false;
    }
    if (g.plan.max_scratch_bytes_per_warp > kScratch ||
        !lsfg::succeeded(backend::describe(g.cache.graph, g.desc))) {
        return false;
    }
    /* Images 0 and 1 are the history ring (the frame goes into frame % 2). */
    if (g.plan.images.size() < graph::history_image_count ||
        g.plan.images[0].role != graph::ImageRole::history ||
        g.plan.images[1].role != graph::ImageRole::history) {
        O2N_ERR("NVN: frame gen: the plan's first images are not the history ring");
        return false;
    }
    backend::Arena arena;
    std::vector<DkImageLayout> layouts(g.plan.images.size());
    std::vector<uint32_t> off;
    off.reserve(g.plan.images.size());
    for (size_t i = 0; i < g.plan.images.size(); i++) {
        const auto &im = g.plan.images[i];
        const DkImageFormat fmt = im.format == graph::Format::rgba8 ? DkImageFormat_RGBA8_Unorm
                                  : im.format == graph::Format::r8  ? DkImageFormat_R8_Unorm
                                                                    : DkImageFormat_RGBA16_Float;
        uint32_t flags = DkImageFlags_UsageLoadStore;
        if (im.role == graph::ImageRole::history) {
            /* The game frame comes in by the upscaler (a render target) or
               the 2D engine, and goes out to the swapchain by the 2D engine. */
            flags |= DkImageFlags_UsageRender | DkImageFlags_Usage2DEngine;
        } else if (im.role == graph::ImageRole::generated) {
            flags |= DkImageFlags_Usage2DEngine;
        }
        /* deko3d lays out images of up to 8 rows with one-gob tiles but
           describes them with two: ask for one gob. */
        if (im.extent.height <= 8) {
            flags |= DkImageFlags_CustomTileSize;
        }
        DkImageLayoutMaker lm;
        dkImageLayoutMakerDefaults(&lm, g.dev);
        lm.format = fmt;
        lm.flags = flags;
        lm.tileSize = DkTileSize_OneGob;
        lm.dimensions[0] = im.extent.width;
        lm.dimensions[1] = im.extent.height;
        dkImageLayoutInitialize(&layouts[i], &lm);
        off.push_back(arena.place(dkImageLayoutGetSize(&layouts[i]),
                                  dkImageLayoutGetAlignment(&layouts[i])));
        if (im.role == graph::ImageRole::generated && g.generated == UINT32_MAX) {
            g.generated = (uint32_t)i;
        }
    }
    if (arena.overflowed() || arena.block_size() > O2N_LSFG_BUDGET ||
        g.generated == UINT32_MAX) {
        return false;
    }
    g.images_mem = make_block(arena.block_size(), DkMemBlockFlags_GpuCached |
                                                      DkMemBlockFlags_Image |
                                                      DkMemBlockFlags_ZeroFillInit);
    const uint32_t ndesc = g.desc.image_descriptors;
    g.desc_mem = g.images_mem
                     ? make_block((ndesc + backend::sampler_descriptor_count) *
                                      (uint32_t)sizeof(DkImageDescriptor),
                                  DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached)
                     : nullptr;
    if (!g.desc_mem) {
        return false;
    }
    g.images.resize(g.plan.images.size());
    auto *table = static_cast<DkImageDescriptor *>(dkMemBlockGetCpuAddr(g.desc_mem));
    std::memset(table, 0, ndesc * sizeof(DkImageDescriptor));
    for (size_t i = 0; i < g.images.size(); i++) {
        dkImageInitialize(&g.images[i], &layouts[i], g.images_mem, off[i]);
        DkImageView v;
        dkImageViewDefaults(&v, &g.images[i]);
        const auto &d = g.desc.images[i];
        if (d.sampled != backend::no_descriptor) {
            dkImageDescriptorInitialize(&table[d.sampled], &v, false, false);
        }
        if (d.storage != backend::no_descriptor) {
            dkImageDescriptorInitialize(&table[d.storage], &v, true, false);
        }
    }
    auto *samplers = reinterpret_cast<DkSamplerDescriptor *>(table + ndesc);
    for (uint32_t i = 0; i < backend::sampler_descriptor_count; i++) {
        DkSampler s;
        dkSamplerDefaults(&s);
        s.minFilter = s.magFilter = DkFilter_Linear;
        s.mipFilter = DkMipFilter_Linear;
        const bool edge = i == (uint32_t)graph::Sampler::edge || i == backend::introduced_sampler;
        for (auto &wm : s.wrapMode) {
            wm = edge ? DkWrapMode_ClampToEdge : DkWrapMode_ClampToBorder;
        }
        if (i == (uint32_t)graph::Sampler::border_white) {
            for (auto &c : s.borderColor) {
                c.value_f = 1.0f;
            }
        }
        dkSamplerDescriptorInitialize(&samplers[i], &s);
    }
    return true;
}

/* Uniform buffers (one set a slice), timestamps and command lists: one block. */
bool make_data()
{
    g.uni_size = g.plan.uniform_buffers * backend::uniform_buffer_stride;
    g.o_uni = 0;
    g.o_ts = align_up((uint64_t)g.uni_size * kSlices, 0x100);
    g.o_cmd = align_up(g.o_ts + 32u * kSlices, DK_CMDMEM_ALIGNMENT);
    g.data_size = g.o_cmd + kCmdSize * kSlices;
    g.data = make_block(g.data_size, DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached);
    if (!g.data) {
        return false;
    }
    auto *bytes = static_cast<uint8_t *>(dkMemBlockGetCpuAddr(g.data));
    std::memset(bytes, 0, g.o_cmd);
    for (uint32_t s = 0; s < kSlices; s++) {
        for (uint32_t i = 0; i < g.plan.uniform_buffers; i++) {
            auto c = graph::constant_buffer(i, g.config);
            if (i >= 1) {
                c.timestamp = kMidpoint;
            }
            std::memcpy(bytes + g.o_uni + s * g.uni_size + i * backend::uniform_buffer_stride, &c,
                        sizeof(c));
        }
    }
    return true;
}

/* All that depends on the output's size (width and height), with the history
   empty; the reason is logged if that fails. */
bool make_sized()
{
    g.generated = UINT32_MAX;
    g.frame = g.warmup = g.slice = 0;
    g.armed.fill(false);
    g.timed.fill(false);
    if (!make_images()) {
        return fail("images or descriptors (no memory, or over the budget)");
    }
    if (!make_data()) {
        return fail("uniform and command memory");
    }
    const uint32_t e0 = o2n_nvn_dk_errors();
    DkCmdBufMaker cbm;
    dkCmdBufMakerDefaults(&cbm, g.dev);
    g.cb = dkCmdBufCreate(&cbm);
    if (!g.cb || o2n_nvn_dk_errors() != e0) {
        return fail("command buffer");
    }
    if (g.total_bytes > O2N_LSFG_BUDGET) {
        return fail("over the memory budget");
    }
    return true;
}

bool make_waves()
{
    g.waves.assign(g.schedule.cycle, {});
    for (uint32_t p = 0; p < g.schedule.cycle; p++) {
        std::vector<backend::waves::Step> plain;
        if (!backend::waves::build(g.cache.graph, p, g.waves[p]) ||
            !backend::waves::same_result(g.cache.graph, p, g.waves[p]) ||
            !backend::waves::graph_order(g.cache.graph, p, plain) ||
            backend::waves::waits(g.waves[p]) > backend::waves::waits(plain)) {
            g.waves.clear();
            return false;
        }
    }
    return true;
}

void read_time(uint32_t s)
{
    if (!g.timed[s]) {
        return;
    }
    g.timed[s] = false;
    auto *ts = reinterpret_cast<volatile uint64_t *>(
        static_cast<uint8_t *>(dkMemBlockGetCpuAddr(g.data)) + g.o_ts + s * 32u);
    /* A timestamp report is two words, a value then the GPU tick; ticks to
       ns as the upscaler's timing does (nvn_upscale.c up_timing). */
    const uint64_t a = ts[1], b = ts[3];
    if (!a || b < a) {
        g.diag_miss_ts++;
        return;
    }
    const uint64_t ns = (b - a) * 625u / 384u;
    g.gpu_ns += ns;
    g.diag_gpu_us += ns / 1000u;
    g.gpu_max_ns = std::max(g.gpu_max_ns, ns);
    if (++g.timed_n >= kLogEvery) {
        const uint64_t avg_us = (g.gpu_ns / g.timed_n) / 1000u;
        const uint64_t max_us = g.gpu_max_ns / 1000u;
        O2N_INFO("NVN: frame gen: %llu.%02llu ms of GPU time a game frame on average, %llu.%02llu ms at most "
                 "(%u frames; %llu generated frames so far)",
                 (unsigned long long)(avg_us / 1000u), (unsigned long long)((avg_us % 1000u) / 10u),
                 (unsigned long long)(max_us / 1000u), (unsigned long long)((max_us % 1000u) / 10u),
                 g.timed_n, (unsigned long long)g.generated_frames);
        g.gpu_ns = g.gpu_max_ns = 0;
        g.timed_n = 0;
    }
}

extern "C" void o2n_lsfg_diag_pull(uint64_t *fg_gpu_us, uint64_t *slice_wait_us, uint32_t *miss_ts)
{
    if (!gp) {
        *fg_gpu_us = *slice_wait_us = 0;
        *miss_ts = 0;
        return;
    }
    *fg_gpu_us = g.diag_gpu_us;
    *slice_wait_us = g.diag_slice_wait_us;
    *miss_ts = g.diag_miss_ts;
    g.diag_gpu_us = g.diag_slice_wait_us = 0;
    g.diag_miss_ts = 0;
}

uint32_t take()
{
    const uint32_t s = g.slice;
    if (g.armed[s]) {
        const uint64_t wt0 = armGetSystemTick();
        dkFenceWait(&g.fence[s], -1);
        g.diag_slice_wait_us += armTicksToNs(armGetSystemTick() - wt0) / 1000u;
        g.armed[s] = false;
        read_time(s);
    }
    g.slice = (s + 1) % kSlices;
    dkCmdBufClear(g.cb);
    dkCmdBufAddMemory(g.cb, g.data, g.o_cmd + s * kCmdSize, kCmdSize);
    return s;
}

void emit(const backend::DispatchBinding &b, uint32_t s)
{
    std::array<DkResHandle, backend::max_texture_slots> tex{};
    std::array<DkResHandle, backend::max_storage_slots> img{};
    uint32_t nt = 0, ni = 0;
    for (uint32_t i = 0; i < b.texture_count; i++) {
        const auto &t = b.textures[i];
        tex[t.slot] = dkMakeTextureHandle(t.descriptor, t.sampler);
        nt = std::max(nt, t.slot + 1);
    }
    for (uint32_t i = 0; i < b.storage_count; i++) {
        const auto &st = b.storages[i];
        img[st.slot] = dkMakeImageHandle(st.descriptor);
        ni = std::max(ni, st.slot + 1);
    }
    const DkShader *sh = &g.shaders[b.pass];
    dkCmdBufBindShaders(g.cb, DkStageFlag_Compute, &sh, 1);
    if (nt) {
        dkCmdBufBindTextures(g.cb, DkStage_Compute, 0, tex.data(), nt);
    }
    if (ni) {
        dkCmdBufBindImages(g.cb, DkStage_Compute, 0, img.data(), ni);
    }
    if (b.uniform_slot != backend::no_slot) {
        dkCmdBufBindUniformBuffer(g.cb, DkStage_Compute, b.uniform_slot,
                                  dkMemBlockGetGpuAddr(g.data) + g.o_uni + s * g.uni_size +
                                      b.uniform_buffer * backend::uniform_buffer_stride,
                                  backend::uniform_buffer_stride);
    }
    dkCmdBufDispatchCompute(g.cb, b.groups_x, b.groups_y, 1);
}

/* The picture has another size (docked or handheld, with docked_output =
   1080): the shaders and the queue stay, the rest is made anew. */
bool resize(uint32_t w, uint32_t h)
{
    const uint64_t t0 = armGetSystemTick();
    /* Earlier presents copy from the history images on the game's queue. */
    o2n_nvn_queues_wait();
    drop_sized();
    g.ready = false;
    g.width = w;
    g.height = h;
    if (!make_sized()) {
        return false;
    }
    g.ready = true;
    O2N_INFO("NVN: frame gen: the picture is %ux%u now (flow %ux%u): images made anew, %llu KiB of "
             "GPU memory in all, in %llu ms",
             w, h, g.plan.flow.width, g.plan.flow.height,
             (unsigned long long)(g.total_bytes / 1024),
             (unsigned long long)(armTicksToNs(armGetSystemTick() - t0) / 1000000u));
    return true;
}

} // namespace

extern "C" bool o2n_lsfg_setup(DkDevice dev, uint32_t w, uint32_t h)
{
    if (!gp) {
        gp = new Session();
    }
    if (g.tried) {
        const bool same = w == g.width && h == g.height;
        return g.ready && (same || resize(w, h));
    }
    g.tried = true;
    g.dev = dev;
    g.width = w;
    g.height = h;
    /* What o2n-lsfg-prep prepares: 2x, flow at a quarter, performance. */
    g.config.performance = true;
    g.config.hdr = false;
    g.config.generated_frames = 1;
    g.config.flow_numerator = 1;
    g.config.flow_denominator = 4;
    const uint64_t t0 = armGetSystemTick();
    o2n_lsfg_cache_key(O2N_LSFG_DIR, g.cache_key, sizeof(g.cache_key));
    lsfg::ErrorCode e = lsfg::cache::read(O2N_LSFG_DIR, g.cache);
    if (!lsfg::succeeded(e)) {
        char what[384];
        snprintf(what, sizeof(what),
                 "cannot load shaders at %s (copy manifest.bin and the .dksh files directly into "
                 "cache, without a subfolder)",
                 O2N_LSFG_DIR);
        return fail(what, e);
    }
    e = graph::build(g.config, g.cache.graph);
    if (!lsfg::succeeded(e)) {
        return fail("the image graph", e);
    }
    lsfg::cache::describe(g.cache.header, g.cache.graph);
    {
        std::vector<lsfg::cache::PassEntry> passes;
        std::vector<lsfg::cache::SlotEntry> slots;
        for (const auto &p : g.cache.passes) {
            auto entry = p.entry;
            entry.slot_first = (uint32_t)slots.size();
            passes.push_back(entry);
            slots.insert(slots.end(), p.slots.begin(), p.slots.end());
        }
        e = lsfg::cache::validate(g.cache.header, passes, slots, g.cache.graph);
        if (!lsfg::succeeded(e)) {
            return fail("the prepared shaders do not match this build's settings (prepare them "
                        "again with this build's o2n-lsfg-prep)",
                        e);
        }
    }
    e = backend::schedule(g.cache.graph, g.schedule);
    if (!lsfg::succeeded(e)) {
        return fail("the schedule", e);
    }
    if (!load_shaders()) {
        return fail("deko3d refused a prepared shader, or no memory for them");
    }
    if (!make_sized()) {
        return false;
    }
    const bool waved = make_waves();
    DkQueueMaker qm;
    dkQueueMakerDefaults(&qm, dev);
    qm.flags = DkQueueFlags_Graphics | DkQueueFlags_Compute | DkQueueFlags_MediumPrio |
               DkQueueFlags_DisableZcull;
    /* deko3d 0.5.0 copies every compute dispatch's job (QMD and driver
       constants, 832 bytes, plus its launch commands: about 1 KiB) into the
       queue's own command ring. The defaults (64 KiB ring, flush every
       8 KiB, 128 job slots) hold under one frame of ~100 dispatches, so the
       submit waited in deko3d (Queue::addCmdMemory, waitFenceRing) for the
       GPU to run this frame's first dispatches, which wait for the game's
       frame (fg_before): the service thread sat out the GPU frame (present
       op ~27 ms, base 25.7 fps). Room for kQueueFrames frames instead, so
       the submit returns at once and CPU and GPU overlap again. */
    {
        const uint32_t nd = std::max<uint32_t>(1u, (uint32_t)g.cache.graph.dispatches.size());
        const uint32_t cmd = (nd * kJobCmdBytes * kQueueFrames + 0xFFFFu) & ~0xFFFFu;
        qm.commandMemorySize = std::max<uint32_t>(cmd, DK_QUEUE_MIN_CMDMEM_SIZE);
        qm.flushThreshold = std::max<uint32_t>(qm.commandMemorySize / kQueueFrames,
                                               DK_QUEUE_MIN_CMDMEM_SIZE / 8);
        qm.maxConcurrentComputeJobs =
            std::min<uint32_t>(std::max<uint32_t>(nd * kQueueFrames, DK_DEFAULT_MAX_COMPUTE_CONCURRENT_JOBS),
                               kMaxQueueJobs);
        g.queue_cmd_bytes = qm.commandMemorySize;
        g.queue_jobs = qm.maxConcurrentComputeJobs;
    }
    const uint32_t e0 = o2n_nvn_dk_errors();
    g.q = dkQueueCreate(&qm);
    if (!g.q || o2n_nvn_dk_errors() != e0) {
        return fail("queue");
    }
    g.ready = true;
    note_status(O2N_LSFG_STATE_WAITING, nullptr, true);
    write_status_now();
    O2N_INFO("NVN: frame gen: ready for %ux%u (flow %ux%u): %zu passes, %zu images, %u dispatches "
             "a frame, %llu KiB of GPU memory in all, %s; queue ring %u KiB, %u job slots; set up in %llu ms",
             w, h, g.plan.flow.width, g.plan.flow.height, g.cache.passes.size(),
             g.images.size(), (unsigned)g.cache.graph.dispatches.size(),
             (unsigned long long)(g.total_bytes / 1024),
             waved ? "barriers by waves" : "barriers in graph order",
             g.queue_cmd_bytes / 1024u, g.queue_jobs,
             (unsigned long long)(armTicksToNs(armGetSystemTick() - t0) / 1000000u));
    return true;
}

extern "C" const DkImage *o2n_lsfg_history(void)
{
    return gp && g.ready ? &g.images[g.frame % graph::history_image_count] : nullptr;
}

extern "C" void o2n_lsfg_off(void)
{
    if (!gp) {
        return;
    }
    if (g.in_run) {
        /* The caller's guard caught a deko3d error in there and jumped out. */
        g.in_run = false;
        (void)stop("the graphics driver reported an error");
    }
    if (g.q || g.ready) {
        O2N_INFO("NVN: frame gen: off (%llu generated frames)",
                 (unsigned long long)g.generated_frames);
        status_complete();
    }
    release();
    g.tried = true;
    write_status_now();
}

/* From the game's thread that learns it, so no file is written here. Most
   players close the game on the HOME Menu, and nothing sees that end. */
extern "C" void o2n_nvn_lsfg_background(void)
{
    __atomic_store_n(&g_went_background, true, __ATOMIC_RELEASE);
}

/* The status thread (boot_run.c) each round, so that the file is not written
   on the thread that presents: counts that are old are written again, for a
   run whose end nothing sees. ended: the game has ended by itself. */
extern "C" void o2n_nvn_lsfg_status(bool ended)
{
    if (!gp || !g.ready) {
        return; /* never used, or its last record is written */
    }
    if (ended) {
        status_complete();
    }
    write_status_now(true);
}

extern "C" void o2n_lsfg_flush_status(void)
{
    /* Every frame on the presenting thread: while the status thread writes,
       a change waits for the next frame. */
    if (gp && mutexTryLock(&g_st_file_lock)) {
        write_status_locked(false);
        mutexUnlock(&g_st_file_lock);
    }
}

static bool run_frame(const DkFence *before, DkFence *done, const DkImage **gen)
{
    const bool warm = g.warmup + 1u > g.schedule.warmup_frames && g.warmup >= 1u;
    const uint32_t stages = warm ? 1u : 0u;
    const uint32_t s = take();
    DkCmdBuf cb = g.cb;
    dkCmdBufWaitFence(cb, const_cast<DkFence *>(before));
    /* The game's queue drew the history image. */
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
    auto *ts = reinterpret_cast<volatile uint64_t *>(
        static_cast<uint8_t *>(dkMemBlockGetCpuAddr(g.data)) + g.o_ts + s * 32u);
    ts[0] = ts[1] = ts[2] = ts[3] = 0;
    const DkGpuAddr ts_gpu = dkMemBlockGetGpuAddr(g.data) + g.o_ts + s * 32u;
    dkCmdBufReportCounter(cb, DkCounter_Timestamp, ts_gpu);
    dkCmdBufBindImageDescriptorSet(cb, dkMemBlockGetGpuAddr(g.desc_mem), g.desc.image_descriptors);
    dkCmdBufBindSamplerDescriptorSet(cb,
                                     dkMemBlockGetGpuAddr(g.desc_mem) +
                                         g.desc.image_descriptors * sizeof(DkImageDescriptor),
                                     backend::sampler_descriptor_count);
    /* The descriptors are new after a resize. */
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image | DkInvalidateFlags_Descriptors);
    const auto &dispatches = g.cache.graph.dispatches;
    if (g.frame < g.waves.size() && g.waves[g.frame].size() == dispatches.size()) {
        bool wait = false;
        uint32_t inval = 0;
        for (const auto &st : g.waves[g.frame]) {
            if (st.wait) {
                wait = true;
                if (st.invalidate) {
                    inval |= DkInvalidateFlags_Image;
                }
            }
            if (dispatches[st.dispatch].stage > stages) {
                continue;
            }
            if (wait) {
                dkCmdBufBarrier(cb, DkBarrier_Primitives, inval);
                wait = false;
                inval = 0;
            }
            backend::DispatchBinding b;
            if (!lsfg::succeeded(backend::bind(g.cache, g.plan, g.desc, st.dispatch, g.frame, b))) {
                return stop("a dispatch's bindings");
            }
            emit(b, s);
        }
    } else {
        /* Graph order, a barrier before any dispatch that touches what an
           earlier one wrote (or writes what one read). */
        std::vector<uint8_t> hz(g.images.size(), 0);
        for (uint32_t d = 0; d < dispatches.size(); d++) {
            if (dispatches[d].stage > stages) {
                continue;
            }
            backend::DispatchBinding b;
            if (!lsfg::succeeded(backend::bind(g.cache, g.plan, g.desc, d, g.frame, b))) {
                return stop("a dispatch's bindings");
            }
            bool bar = false;
            uint32_t inval = 0;
            for (uint32_t i = 0; i < b.texture_count; i++) {
                if (hz[b.textures[i].image] & 2) {
                    bar = true;
                    inval |= DkInvalidateFlags_Image;
                }
            }
            for (uint32_t i = 0; i < b.storage_count; i++) {
                if (hz[b.storages[i].image]) {
                    bar = true;
                }
            }
            if (bar) {
                dkCmdBufBarrier(cb, DkBarrier_Primitives, inval);
                std::fill(hz.begin(), hz.end(), 0);
            }
            for (uint32_t i = 0; i < b.texture_count; i++) {
                hz[b.textures[i].image] |= 1;
            }
            for (uint32_t i = 0; i < b.storage_count; i++) {
                hz[b.storages[i].image] |= 2;
            }
            emit(b, s);
        }
    }
    /* The last dispatches are over before the time is taken and done is signaled,
       and whoever samples the new picture sees all of it. */
    dkCmdBufBarrier(cb, DkBarrier_Full, DkInvalidateFlags_Image);
    dkCmdBufReportCounter(cb, DkCounter_Timestamp, ts_gpu + 16);
    dkCmdBufSignalFence(cb, done, true);
    dkCmdBufSignalFence(cb, &g.fence[s], false);
    g.armed[s] = true;
    g.timed[s] = true;
    const uint32_t e0 = o2n_nvn_dk_errors();
    dkQueueSubmitCommands(g.q, dkCmdBufFinishList(cb));
    dkQueueFlush(g.q);
    if (o2n_nvn_dk_errors() != e0) {
        return stop("deko3d refused the frame's commands");
    }
    if (++g.runs == 1) {
        O2N_INFO("NVN: frame gen: first frame sent (history warms up for %u frames)",
                 g.schedule.warmup_frames);
    }
    if (stages) {
        *gen = &g.images[g.generated];
        if (++g.generated_frames == 1) {
            O2N_INFO("NVN: frame gen: first generated frame");
            note_status(O2N_LSFG_STATE_GENERATING, nullptr, true);
        }
    }
    g.frame = (g.frame + 1u) % g.schedule.cycle;
    g.warmup++;
    return true;
}

extern "C" bool o2n_lsfg_run(const DkFence *before, DkFence *done, const DkImage **gen)
{
    *gen = nullptr;
    if (!gp || !g.ready) {
        return false;
    }
    g.in_run = true;
    const bool ok = run_frame(before, done, gen);
    g.in_run = false;
    return ok;
}
