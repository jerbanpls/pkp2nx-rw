/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Copyright (C) 2026 PKP2NX contributors */

/* NVN on deko3d: all that runs on the graphics service thread, which is a
   libnx thread and may use libnx, newlib and IPC. nvn.c has the game's side.

   In the order of the file: memory (blocks over the game's pools, made and
   mapped at their first use by the GPU, which cannot fault pages in), shaders
   from the game's pack, textures, the state each draw needs, the replay of
   recorded commands into deko3d, windows and presents, syncs, the service
   calls, and the reports.

   With lazy memory deko3d's big allocations come from the GPU arena, as the
   runtime's heap is too small for them.

   MIT: gpu_pool_premap came from P4rfa1t/Ounce2NX 7a5d1d2 (Copyright (c) 2026
   Ounce2NX contributors). That section has been written new since. */

#include <switch.h>
#include <malloc.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/queue.h>
#include <unistd.h>

#include <deko3d.h>

/* the build makes these two from src/runtime/pictures */
#include "loading_dark_bin.h"
#include "loading_light_bin.h"

/* this folder */
#include "nvn_premap.h"
#include "nvn_priv.h"

/* memory and the game's kernel calls */
#include "o2n/arena.h"
#include "o2n/commit.h"
#include "o2n/commit_boot.h"
#include "o2n/gate.h"
#include "o2n/giveback.h"
#include "o2n/gpumap.h"
#include "o2n/heapalias.h"
#include "o2n/reclaim.h"
#include "o2n/slab.h"
#include "o2n/zram.h"

/* NVN's data and the shader pack */
#include "o2n/codec.h"
#include "o2n/dksh_edit.h"
#include "o2n/dither.h"
#include "o2n/nvn_fmt.h"
#include "o2n/nvn_pack.h"
#include "o2n/nvn_vmap.h"
#include "o2n/texkeep.h"

/* presents, their pace and what stands on the screen */
#include "o2n/clearskip.h"
#include "o2n/fpsblock.h"
#include "o2n/frametimes.h"
#include "o2n/gfx.h"
#include "o2n/loading.h"
#include "o2n/lsfg.h"
#include "o2n/pgate.h"
#include "o2n/rpace.h"
#include "o2n/textdraw.h"

/* reports */
#include "o2n/bisect.h"
#include "o2n/cpuload.h"
#include "o2n/diagfile.h"
#include "o2n/gamelog.h"
#include "o2n/log.h"
#include "o2n/passtime.h"
#include "o2n/stall.h"

/* the rest of the runtime */
#include "o2n/boot.h"
#include "o2n/config.h"
#include "o2n/ipc.h"
#include "o2n/loader.h"
#include "o2n/romfs_io.h"
#include "o2n/romfs_start.h"
#include "o2n/strip_file.h"
#include "o2n/util.h"

#define KIB(n) ((n) * 1024u)
#define MIB(n) ((n) * 1048576ull)

/* Memory behind the deko3d queues: scratch, commands and code. deko3d asks for
   it bit by bit and we commit GPU_ARENA_STEP at a time, because the game loses
   every byte committed here. */
#define BIG_ALLOC KIB(256) /* from this size on an allocation is the arena's */
#define GPU_ARENA_MAX MIB(512)
#define GPU_ARENA_STEP MIB(8)

/* Scratch per warp (GPU local memory). A queue reserves its value for all 256
   warps of the Switch 1, and a shader that uses more than its queue reserved
   writes into another warp's scratch, so the size is checked first
   (load_shader).
     first queue   what the pack's largest graphics module states
                   (O2N_PACK_SCRATCH_SET in nvn_pack.h), at most
                   QUEUE_SCRATCH_CEIL (32 MiB in total); QUEUE_SCRATCH_DEFAULT
                   (26 MiB) for a pack that states nothing
     other queues  SMALL_SCRATCH_PER_WARP (2 MiB): these copy and signal; a
                   draw that needs more is skipped with a log line
     big_dispatch  BIG_SCRATCH_MID or BIG_SCRATCH_MAX, on an extra queue made
                   when the first compute shader needs it
   tools/host/o2n_shpack.py has the same numbers: change both. */
#define SMALL_SCRATCH_PER_WARP KIB(8)
#define QUEUE_SCRATCH_DEFAULT KIB(104)
#define QUEUE_SCRATCH_CEIL KIB(128)
#define BIG_SCRATCH_MID KIB(64)
#define BIG_SCRATCH_MAX KIB(1024)
#define SCRATCH_ALIGNED(x) ((x) % DK_PER_WARP_SCRATCH_MEM_ALIGNMENT == 0)
_Static_assert(SCRATCH_ALIGNED(QUEUE_SCRATCH_DEFAULT) && SCRATCH_ALIGNED(QUEUE_SCRATCH_CEIL) &&
                   SCRATCH_ALIGNED(SMALL_SCRATCH_PER_WARP) && SCRATCH_ALIGNED(BIG_SCRATCH_MID) &&
                   SCRATCH_ALIGNED(BIG_SCRATCH_MAX),
               "scratch align");

/* Command memory of a deko3d queue: compute jobs (near 1 KiB each), fences and
   waits. It must not run out inside a submit: deko3d 0.5.0 then flushes, and
   reports "out of memory" if the flush gives nothing back. So a queue flushes
   only with its whole ring in flight, and gets room for this many jobs. */
#define FIRST_QUEUE_JOBS 2048u
#define OTHER_QUEUE_JOBS 256u
_Static_assert(KIB(FIRST_QUEUE_JOBS) % DK_MEMBLOCK_ALIGNMENT == 0 &&
                   KIB(OTHER_QUEUE_JOBS) % DK_MEMBLOCK_ALIGNMENT == 0,
               "command memory comes in whole pages");

/* What the queues are made with. The first one's scratch is the pack's to say:
   pack_open sets it before any queue exists, and it stays. */
typedef struct {
    uint32_t scratch; /* per warp */
    uint32_t cmdmem;
} QueueSize;
static QueueSize g_first_queue = {QUEUE_SCRATCH_DEFAULT, KIB(FIRST_QUEUE_JOBS)};
static const QueueSize k_other_queue = {SMALL_SCRATCH_PER_WARP, KIB(OTHER_QUEUE_JOBS)};

/* Service thread only: goes up when any program is loaded, fails or is freed.
   While it stands still, a queue need not check its bound programs again
   (draw_ready). */
static uint32_t g_prog_gen;

/* What a call that could not be done returns. Compared with 0, and logged. */
enum { k_fail = MAKERESULT(Module_Libnx, LibnxError_BadInput) };

/* The setter of an option that boot.c hands over once, before the game has a
   device. */
#define BOOT_OPTION(setter, type, var)                                                             \
    void setter(type value)                                                                        \
    {                                                                                              \
        var = value;                                                                               \
    }

/* The same for one that is on unless `off` says so. */
#define BOOT_SWITCH(setter, off)                                                                   \
    void setter(bool on)                                                                           \
    {                                                                                              \
        off = !on;                                                                                 \
    }

/* A line that is logged at its first time only: an error, or information. */
#define ONCE(...) ONCE_WITH(O2N_ERR, __VA_ARGS__)
#define ONCE_INFO(...) ONCE_WITH(O2N_INFO, __VA_ARGS__)
#define ONCE_WITH(LOG, ...)                                                                        \
    do {                                                                                           \
        static bool seen_;                                                                         \
        if (seen_)                                                                                 \
            break;                                                                                 \
        seen_ = true;                                                                              \
        LOG(__VA_ARGS__);                                                                          \
    } while (0)

/* A counter another thread may write, and a value for %lu and %lx. */
#define RLX(v) __atomic_load_n(&(v), __ATOMIC_RELAXED)
#define LU(v) ((unsigned long)(v))

/* What parts use of a part behind them. */
static void warm_read(void);
static NvnShader *sh_kept(uint64_t key);
static bool early_trim(uint32_t frame, uint32_t age);
static bool early_settle(uint32_t slot, bool use);
static const uint8_t *gpu_cpu_any(uint64_t gpu, uint64_t n);
static void space_note_at(uint32_t what, uint32_t slot, uint64_t gpu, uint64_t size, uint64_t ra,
                          bool gone);
static void pool_publish_block(uint32_t slot, NvnPoolHost *h, DkMemBlock mb, uint32_t flags);
static uint64_t tic_addr(const uint32_t *w);
static void tic_log(uint32_t qi, uint32_t id, const uint32_t *w, const char *why);
static void gpu_error_report(void);
static void gpu_error_poll(NvnQueueHost *q, uint64_t rec_lo);
static void gpu_channel_log(const char *who, DkQueue dq);
static void stall_queue_make(void);

#include "nvn_dk/arena.c"
#include "nvn_dk/submit.c"
#include "nvn_dk/shader_pack.c"
#include "nvn_dk/shader_prefetch.c"
#include "nvn_dk/shader_load.c"
#include "nvn_dk/device.c"
#include "nvn_dk/pool_memory.c"
#include "nvn_dk/pool_maps.c"
#include "nvn_dk/fault_lookup.c"
#include "nvn_dk/pool_life.c"
#include "nvn_dk/textures.c"
#include "nvn_dk/present_counts.c"
#include "nvn_dk/queue.c"
#include "nvn_dk/queue_time.c"
#include "nvn_dk/queue_list.c"
#include "nvn_dk/clear_skip.c"
#include "nvn_dk/bind_notes.c"
#include "nvn_dk/bind_stage.c"
#include "nvn_dk/compute_queue.c"
#include "nvn_dk/draw.c"
#include "nvn_dk/capture.c"
#include "nvn_dk/draw_dump.c"
#include "nvn_dk/target_view.c"
#include "nvn_dk/flight.c"
#include "nvn_dk/diag_frame.c"
#include "nvn_dk/targets.c"
#include "nvn_dk/passes.c"
#include "nvn_dk/scene.c"
#include "nvn_dk/ops_state.c"
#include "nvn_dk/ops_work.c"
#include "nvn_dk/replay.c"
#include "nvn_dk/window.c"
#include "nvn_dk/overlay.c"
#include "nvn_dk/loading.c"
#include "nvn_dk/sync.c"
#include "nvn_dk/pacing.c"
#include "nvn_dk/draw_timing.c"
#include "nvn_dk/log_gpu.c"
#include "nvn_dk/log_cpu.c"
#include "nvn_dk/log_frame.c"
#include "nvn_dk/present.c"
#include "nvn_dk/fault.c"
#include "nvn_dk/service.c"
#include "nvn_dk/stall_probe.c"
#include "nvn_dk/memory_status.c"
