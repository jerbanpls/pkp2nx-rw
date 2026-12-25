// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/log.h>
#include <o2n/nvn_abi.h>
#include <o2n/nvn_fmt.h>
#include <o2n/nvn_state.h>
#include <o2n/nvn_vmap.h>
#include <o2n/util.h>
#include <stddef.h>
#include <stdbool.h>

/* NVN passes a boolean in one byte. The rest of the register is not defined. */
static inline uint32_t truth(uint32_t value) { return (value & 0xffu) != 0; }

static inline void give(int *out, int value) {
  if (out)
    *out = value;
}

static inline void give_bool(uint8_t *out, uint32_t value) {
  if (out)
    *out = value != 0;
}

static inline void give_float(float *out, float value) {
  if (out)
    *out = value;
}

static inline void give_four(int *a, int *b, int *c, int *d,
                             const uint8_t *from) {
  give(a, from[0]);
  give(b, from[1]);
  give(c, from[2]);
  give(d, from[3]);
}

/* Red, green, blue, alpha in their own places. */
static const uint8_t straight[4] = {2, 3, 4, 5};

static uint32_t limit32(size_t size) {
  return size > UINT32_MAX ? UINT32_MAX : (uint32_t)size;
}

#define SAY_ONCE(level, ...)                                                   \
  do {                                                                         \
    static bool said;                                                          \
    if (!__atomic_exchange_n(&said, true, __ATOMIC_RELAXED))                   \
      level(__VA_ARGS__);                                                      \
  } while (0)

static void nvnBlendStateSetDefaults(NvnBlendState *s) {
  const uint32_t words[] = {0xc0000u, 0x1088c29u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnColorStateSetDefaults(NvnColorState *s) {
  const uint32_t words[] = {0x80300u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnChannelMaskStateSetDefaults(NvnChannelMaskState *s) {
  const uint32_t words[] = {0xffffffffu};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnDepthStencilStateSetDefaults(NvnDepthStencilState *s) {
  const uint32_t words[] = {0x22u, 0x81318131u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnPolygonStateSetDefaults(NvnPolygonState *s) {
  const uint32_t words[] = {0x14u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnMultisampleStateSetDefaults(NvnMultisampleState *s) {
  const uint32_t words[] = {0x1000001u, 0x0u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnVertexAttribStateSetDefaults(NvnVertexAttribState *s) {
  const uint32_t words[] = {0x3a400040u};
  o2n_memcpy(s, words, sizeof words);
}

static void nvnVertexStreamStateSetDefaults(NvnVertexStreamState *s) {
  const uint32_t words[] = {0x0u, 0x0u};
  o2n_memcpy(s, words, sizeof words);
}

static int nvnBlendStateGetBlendTarget(const NvnBlendState *s) {
  return (s->target >> 0) & 7u;
}

static void nvnBlendStateSetBlendTarget(NvnBlendState *s, int value) {
  s->target = (s->target & ~(7u << 0)) | (((uint32_t)value & 7u) << 0);
}

static int nvnBlendStateGetAdvancedMode(const NvnBlendState *s) {
  return (s->target >> 8) & 255u;
}

static void nvnBlendStateSetAdvancedMode(NvnBlendState *s, int value) {
  if (value)
    SAY_ONCE(O2N_ERR,
             "NVN: advanced blend mode %d: the Switch 1 backend has no "
             "advanced blending; the state's regular blend function is used",
             value);
  s->target = (s->target & ~(255u << 8)) | (((uint32_t)value & 255u) << 8);
}

static int nvnBlendStateGetAdvancedOverlap(const NvnBlendState *s) {
  return (s->target >> 16) & 3u;
}

static void nvnBlendStateSetAdvancedOverlap(NvnBlendState *s, int value) {
  s->target = (s->target & ~(3u << 16)) | (((uint32_t)value & 3u) << 16);
}

static int nvnBlendStateGetAdvancedPremultipliedSrc(const NvnBlendState *s) {
  return (s->target >> 18) & 1u;
}

static void nvnBlendStateSetAdvancedPremultipliedSrc(NvnBlendState *s,
                                                     int value) {
  s->target = (s->target & ~(1u << 18)) | (truth(value) << 18);
}

static int nvnBlendStateGetAdvancedNormalizedDst(const NvnBlendState *s) {
  return (s->target >> 19) & 1u;
}

static void nvnBlendStateSetAdvancedNormalizedDst(NvnBlendState *s, int value) {
  s->target = (s->target & ~(1u << 19)) | (truth(value) << 19);
}

static int nvnColorStateGetAlphaTest(const NvnColorState *s) {
  return (s->words[0] >> 16) & 15u;
}

static void nvnColorStateSetAlphaTest(NvnColorState *s, int value) {
  s->words[0] = (s->words[0] & ~(15u << 16)) | (((uint32_t)value & 15u) << 16);
}

static int nvnColorStateGetLogicOp(const NvnColorState *s) {
  return (s->words[0] >> 8) & 255u;
}

static void nvnColorStateSetLogicOp(NvnColorState *s, int value) {
  s->words[0] = (s->words[0] & ~(255u << 8)) | (((uint32_t)value & 255u) << 8);
}

static int nvnDepthStencilStateGetDepthFunc(const NvnDepthStencilState *s) {
  return (s->words[0] >> 4) & 15u;
}

static void nvnDepthStencilStateSetDepthFunc(NvnDepthStencilState *s,
                                             int value) {
  s->words[0] = (s->words[0] & ~(15u << 4)) | (((uint32_t)value & 15u) << 4);
}

static int
nvnDepthStencilStateGetDepthTestEnable(const NvnDepthStencilState *s) {
  return (s->words[0] >> 0) & 1u;
}

static void nvnDepthStencilStateSetDepthTestEnable(NvnDepthStencilState *s,
                                                   int value) {
  s->words[0] = (s->words[0] & ~(1u << 0)) | (truth(value) << 0);
}

static int
nvnDepthStencilStateGetDepthWriteEnable(const NvnDepthStencilState *s) {
  return (s->words[0] >> 1) & 1u;
}

static void nvnDepthStencilStateSetDepthWriteEnable(NvnDepthStencilState *s,
                                                    int value) {
  s->words[0] = (s->words[0] & ~(1u << 1)) | (truth(value) << 1);
}

static int
nvnDepthStencilStateGetStencilTestEnable(const NvnDepthStencilState *s) {
  return (s->words[0] >> 2) & 1u;
}

static void nvnDepthStencilStateSetStencilTestEnable(NvnDepthStencilState *s,
                                                     int value) {
  s->words[0] = (s->words[0] & ~(1u << 2)) | (truth(value) << 2);
}

static int nvnPolygonStateGetCullFace(const NvnPolygonState *s) {
  return (s->words[0] >> 0) & 3u;
}

static void nvnPolygonStateSetCullFace(NvnPolygonState *s, int value) {
  s->words[0] = (s->words[0] & ~(3u << 0)) | (((uint32_t)value & 3u) << 0);
}

static int nvnPolygonStateGetFrontFace(const NvnPolygonState *s) {
  return (s->words[0] >> 2) & 1u;
}

static void nvnPolygonStateSetFrontFace(NvnPolygonState *s, int value) {
  s->words[0] = (s->words[0] & ~(1u << 2)) | (((uint32_t)value & 1u) << 2);
}

static int nvnPolygonStateGetPolygonMode(const NvnPolygonState *s) {
  return (s->words[0] >> 3) & 3u;
}

static void nvnPolygonStateSetPolygonMode(NvnPolygonState *s, int value) {
  s->words[0] = (s->words[0] & ~(3u << 3)) | (((uint32_t)value & 3u) << 3);
}

static int nvnPolygonStateGetPolygonOffsetEnables(const NvnPolygonState *s) {
  return (s->words[0] >> 15) & 15u;
}

static void nvnPolygonStateSetPolygonOffsetEnables(NvnPolygonState *s,
                                                   int value) {
  s->words[0] = (s->words[0] & ~(15u << 15)) | (((uint32_t)value & 15u) << 15);
}

static int nvnVertexAttribStateGetStreamIndex(const NvnVertexAttribState *s) {
  return (s->words[0] >> 0) & 31u;
}

static void nvnVertexAttribStateSetStreamIndex(NvnVertexAttribState *s,
                                               int value) {
  s->words[0] = (s->words[0] & ~(31u << 0)) | (((uint32_t)value & 31u) << 0);
}

static ptrdiff_t nvnVertexStreamStateGetStride(const NvnVertexStreamState *s) {
  return s->stride;
}

static void nvnVertexStreamStateSetStride(NvnVertexStreamState *s,
                                          int64_t value) {
  s->stride = (uint32_t)value;
}

static int nvnVertexStreamStateGetDivisor(const NvnVertexStreamState *s) {
  return s->divisor;
}

static void nvnVertexStreamStateSetDivisor(NvnVertexStreamState *s, int value) {
  s->divisor = value;
}

static int
nvnMultisampleStateGetAlphaToCoverageDither(const NvnMultisampleState *s) {
  return s->a2c_dither;
}

static void nvnMultisampleStateSetAlphaToCoverageDither(NvnMultisampleState *s,
                                                        int value) {
  s->a2c_dither = truth(value);
}

static int
nvnMultisampleStateGetAlphaToCoverageEnable(const NvnMultisampleState *s) {
  return s->alpha_to_coverage;
}

static void nvnMultisampleStateSetAlphaToCoverageEnable(NvnMultisampleState *s,
                                                        int value) {
  s->alpha_to_coverage = truth(value);
}

static int
nvnMultisampleStateGetCoverageModulationMode(const NvnMultisampleState *s) {
  return s->coverage_modulation;
}

static void nvnMultisampleStateSetCoverageModulationMode(NvnMultisampleState *s,
                                                         int value) {
  s->coverage_modulation = (value & 3);
}

static int
nvnMultisampleStateGetMultisampleEnable(const NvnMultisampleState *s) {
  return s->enable;
}

static void nvnMultisampleStateSetMultisampleEnable(NvnMultisampleState *s,
                                                    int value) {
  s->enable = truth(value);
}

static int nvnMultisampleStateGetRasterSamples(const NvnMultisampleState *s) {
  return s->raster_samples;
}

static void nvnMultisampleStateSetRasterSamples(NvnMultisampleState *s,
                                                int value) {
  s->raster_samples = value;
}

static int nvnMultisampleStateGetSamples(const NvnMultisampleState *s) {
  return s->samples;
}

static void nvnMultisampleStateSetSamples(NvnMultisampleState *s, int value) {
  s->samples = value;
}

static int
nvnMultisampleStateGetCoverageToColorEnable(const NvnMultisampleState *s) {
  return (s->coverage_to_color >> 7) & 1u;
}

static void nvnMultisampleStateSetCoverageToColorEnable(NvnMultisampleState *s,
                                                        int value) {
  s->coverage_to_color =
      (s->coverage_to_color & ~(1u << 7)) | (truth(value) << 7);
}

static int
nvnMultisampleStateGetCoverageToColorOutput(const NvnMultisampleState *s) {
  return (s->coverage_to_color >> 0) & 7u;
}

static void nvnMultisampleStateSetCoverageToColorOutput(NvnMultisampleState *s,
                                                        int value) {
  s->coverage_to_color =
      (s->coverage_to_color & 0x80u) | (((uint32_t)value & 7u) << 0);
}

static int
nvnMultisampleStateGetCoverageTruncationEnable(const NvnMultisampleState *s) {
  return (s->flags >> 2) & 1u;
}

static void
nvnMultisampleStateSetCoverageTruncationEnable(NvnMultisampleState *s,
                                               int value) {
  s->flags = (s->flags & ~(1u << 2)) | (truth(value) << 2);
}

static int
nvnMultisampleStateGetSampleLocationsEnable(const NvnMultisampleState *s) {
  return (s->flags >> 0) & 1u;
}

static void nvnMultisampleStateSetSampleLocationsEnable(NvnMultisampleState *s,
                                                        int value) {
  s->flags = (s->flags & ~(1u << 0)) | (truth(value) << 0);
}

static int
nvnMultisampleStateGetSampleLocationsGridEnable(const NvnMultisampleState *s) {
  return (s->flags >> 1) & 1u;
}

static void
nvnMultisampleStateSetSampleLocationsGridEnable(NvnMultisampleState *s,
                                                int value) {
  s->flags = (s->flags & ~(1u << 1)) | (truth(value) << 1);
}

static void nvnMultisampleStateSetSampleLocations(NvnMultisampleState *s,
                                                  int start, int count,
                                                  const float *loc) {
  (void)s;
  (void)loc;
  SAY_ONCE(O2N_ERR,
           "NVN: programmable sample locations (%d from %d) are not kept; the "
           "standard locations are used",
           count, start);
}

/* The GPU has 16 programmable locations. With the grid on they cover
 * 16 / samples pixels, at most four across. */
static void
nvnMultisampleStateGetSampleLocationsGrid(const NvnMultisampleState *s, int *w,
                                          int *h) {
  int pixels = 1;
  if (s->flags & 2u) {
    int samples = s->samples ? s->samples : 1;
    pixels = samples < 16 ? 16 / samples : 1;
  }
  int across = pixels < 4 ? pixels : 4;
  give(w, across);
  give(h, pixels / across);
}

static void nvnBlendStateSetBlendEquation(NvnBlendState *s, int color,
                                          int alpha) {
  s->state = (s->state & ~((7u << 15) | 7u)) | ((uint32_t)color & 7) |
             (((uint32_t)alpha & 7) << 15);
}

static void nvnBlendStateGetBlendEquation(const NvnBlendState *s, int *color,
                                          int *alpha) {
  give(color, s->state & 7);
  give(alpha, (s->state >> 15) & 7);
}

static void nvnBlendStateSetBlendFunc(NvnBlendState *s, int sc, int dc, int sa,
                                      int da) {
  s->state = (s->state & 0xc0038007u) | (((uint32_t)sc & 63) << 3) |
             (((uint32_t)dc & 63) << 9) | (((uint32_t)sa & 63) << 18) |
             (((uint32_t)da & 63) << 24);
}

/* The four constant factors are 0x61 to 0x64 in NVN. The state word has six
 * bits a factor, where they are 0x21 to 0x24. */
static int blend_factor(uint32_t word, unsigned shift) {
  int factor = (word >> shift) & 63;
  return factor >= 0x21 && factor <= 0x24 ? factor + 0x40 : factor;
}

static void nvnBlendStateGetBlendFunc(const NvnBlendState *s, int *sc, int *dc,
                                      int *sa, int *da) {
  uint32_t word = s->state;
  give(sc, blend_factor(word, 3));
  give(dc, blend_factor(word, 9));
  give(sa, blend_factor(word, 18));
  give(da, blend_factor(word, 24));
}

static void nvnColorStateSetBlendEnable(NvnColorState *s, int target,
                                        uint32_t enable) {
  if ((unsigned)target < 8)
    s->words[0] =
        (s->words[0] & ~(1u << target)) | (truth(enable) << target);
}

static bool nvnColorStateGetBlendEnable(const NvnColorState *s, int target) {
  return (unsigned)target < 8 && ((s->words[0] >> target) & 1);
}

static void nvnChannelMaskStateSetChannelMask(NvnChannelMaskState *s, int t,
                                              uint32_t r, uint32_t g,
                                              uint32_t b, uint32_t a) {
  if ((unsigned)t < 8) {
    unsigned sh = 4 * t;
    uint32_t mask =
        truth(r) | truth(g) << 1 | truth(b) << 2 | truth(a) << 3;
    s->masks = (s->masks & ~(15u << sh)) | (mask << sh);
  }
}

static void nvnChannelMaskStateGetChannelMask(const NvnChannelMaskState *s,
                                              int t, uint8_t *r, uint8_t *g,
                                              uint8_t *b, uint8_t *a) {
  unsigned m = (unsigned)t < 8 ? s->masks >> (4 * t) : 0;
  give_bool(r, m & 1);
  give_bool(g, m & 2);
  give_bool(b, m & 4);
  give_bool(a, m & 8);
}

static void nvnDepthStencilStateSetStencilFunc(NvnDepthStencilState *s,
                                               int face, int func) {
  for (unsigned i = 0; i < 2; ++i)
    if (face & (1u << i)) {
      unsigned sh = 12 + 16 * i;
      s->words[1] =
          (s->words[1] & ~(15u << sh)) | (((uint32_t)func & 15) << sh);
    }
}

static int nvnDepthStencilStateGetStencilFunc(const NvnDepthStencilState *s,
                                              int face) {
  return (s->words[1] >> (face == 2 ? 28 : 12)) & 15;
}

static void nvnDepthStencilStateSetStencilOp(NvnDepthStencilState *s, int face,
                                             int fail, int depth_fail,
                                             int pass) {
  unsigned op = ((uint32_t)fail & 15) | (((uint32_t)pass & 15) << 4) |
                (((uint32_t)depth_fail & 15) << 8);
  for (unsigned i = 0; i < 2; ++i)
    if (face & (1u << i)) {
      unsigned sh = 16 * i;
      s->words[1] = (s->words[1] & ~(0xfffu << sh)) | (op << sh);
    }
}

static void nvnDepthStencilStateGetStencilOp(const NvnDepthStencilState *s,
                                             int face, int *fail,
                                             int *depth_fail, int *pass) {
  uint32_t w = s->words[1] >> (face == 2 ? 16 : 0);
  give(fail, w & 15);
  give(pass, (w >> 4) & 15);
  give(depth_fail, (w >> 8) & 15);
}

static void nvnVertexAttribStateSetFormat(NvnVertexAttribState *s, int format,
                                          int64_t offset) {
  const O2nNvnFormat *f = o2n_nvn_format((uint32_t)format);
  uint32_t packed =
      (s->words[0] & 0x4000003fu) | (((uint32_t)offset & 0x3fff) << 7);
  if (offset < 0 || offset > 0x3fff)
    SAY_ONCE(O2N_ERR,
             "NVN: vertex attribute offset 0x%lx is past deko3d's 14 bits",
             (unsigned long)offset);
  if (f && f->vsize) {
    packed |= (uint32_t)f->vsize << 21 | (uint32_t)f->vtype << 27 |
              ((f->flags & O2N_FMT_BGRA) ? 0x80000000u : 0);
  } else {
    if (format)
      SAY_ONCE(O2N_ERR,
               "NVN: vertex format 0x%x has no Switch 1 counterpart; the "
               "attribute reads 0",
               format);
    packed |= 0x3a400040u;
  }
  s->words[0] = packed;
}

static void nvnVertexAttribStateGetFormat(const NvnVertexAttribState *s,
                                          int *fmt, ptrdiff_t *offset) {
  uint32_t w = s->words[0];
  if (offset)
    *offset = (w >> 7) & 0x3fff;
  give(fmt, NVN_FORMAT_NONE);
  if ((w & 64) || !fmt)
    return;
  for (unsigned i = 1; i < NVN_FORMAT_COUNT; ++i) {
    const O2nNvnFormat *f = o2n_nvn_format(i);
    if (f && f->vsize == ((w >> 21) & 63) && f->vtype == ((w >> 27) & 7) &&
        !!(f->flags & O2N_FMT_BGRA) == !!(w >> 31)) {
      *fmt = i;
      break;
    }
  }
}

static int nvnDeviceBuilderGetFlags(const NvnDevBuilder *s) { return s->flags; }

static int nvnDeviceGetDepthMode(const NvnDev *s) { return s->depth; }

static int nvnDeviceGetFlags(const NvnDev *s) { return s->flags; }

static int nvnDeviceGetWindowOriginMode(const NvnDev *s) { return s->origin; }

static void *nvnBufferBuilderGetDevice(const NvnBufBuilder *s) {
  return (void *)s->dev;
}

static uint64_t nvnBufferBuilderGetMemoryOffset(const NvnBufBuilder *s) {
  return s->off;
}

static void *nvnBufferBuilderGetMemoryPool(const NvnBufBuilder *s) {
  return (void *)s->pool;
}

static uint64_t nvnBufferBuilderGetSize(const NvnBufBuilder *s) {
  return s->size;
}

static uint64_t nvnBufferGetDebugID(const NvnBuf *s) { return (uintptr_t)s; }

static uint64_t nvnBufferGetMemoryOffset(const NvnBuf *s) { return s->off; }

static uint64_t nvnEventBuilderGetMemoryOffset(const NvnEventBuilder *s) {
  return s->off;
}

static void *nvnEventBuilderGetMemoryPool(const NvnEventBuilder *s) {
  return (void *)s->pool;
}

static uint64_t nvnEventGetMemoryOffset(const NvnEvent *s) {
  return s->magic == NVN_EVENT_MAGIC ? s->off : 0;
}

static void *nvnEventGetMemoryPool(const NvnEvent *s) {
  return s->magic == NVN_EVENT_MAGIC ? (void *)s->pool : NULL;
}

static void *nvnMemoryPoolBuilderGetDevice(const NvnPoolBuilder *s) {
  return (void *)s->dev;
}

static int nvnMemoryPoolBuilderGetFlags(const NvnPoolBuilder *s) {
  return s->flags;
}

static void *nvnMemoryPoolBuilderGetMemory(const NvnPoolBuilder *s) {
  return (void *)s->mem;
}

static uint64_t nvnMemoryPoolBuilderGetSize(const NvnPoolBuilder *s) {
  return s->size;
}

static uint64_t nvnMemoryPoolGetSize(const NvnPool *s) {
  return s->magic == NVN_POOL_MAGIC ? s->size : 0;
}

static size_t nvnQueueBuilderGetCommandFlushThreshold(const NvnQueueBuilder *s) {
  return s->flush;
}

static size_t nvnQueueBuilderGetCommandMemorySize(const NvnQueueBuilder *s) {
  return s->cmd_size;
}

static size_t nvnQueueBuilderGetComputeMemorySize(const NvnQueueBuilder *s) {
  return s->comp_size;
}

static size_t nvnQueueBuilderGetControlMemorySize(const NvnQueueBuilder *s) {
  return s->ctl_size;
}

static void *nvnQueueBuilderGetDevice(const NvnQueueBuilder *s) {
  return (void *)s->dev;
}

static int nvnQueueBuilderGetFlags(const NvnQueueBuilder *s) {
  return s->flags;
}

static void *nvnQueueBuilderGetMemory(const NvnQueueBuilder *s) {
  return (void *)s->mem;
}

static size_t nvnQueueBuilderGetMemorySize(const NvnQueueBuilder *s) {
  return s->mem_size;
}

static void *nvnQueueBuilderGetPrimaryQueue(const NvnQueueBuilder *s) {
  return (void *)s->primary;
}

static int nvnQueueBuilderGetQueuePriority(const NvnQueueBuilder *s) {
  return s->priority;
}

static size_t nvnQueueBuilderGetRayTracingMemorySize(const NvnQueueBuilder *s) {
  return s->rt_size;
}

static int nvnWindowBuilderGetColorSpace(const NvnWinBuilder *s) {
  return s->color_space;
}

static void *nvnWindowBuilderGetDevice(const NvnWinBuilder *s) {
  return (void *)s->dev;
}

static void *nvnWindowBuilderGetNativeWindow(const NvnWinBuilder *s) {
  return (void *)s->native;
}

static int nvnWindowBuilderGetNumActiveTextures(const NvnWinBuilder *s) {
  return s->nactive > 0 && s->nactive <= s->ntex ? s->nactive : s->ntex;
}

static int nvnWindowBuilderGetNumTextures(const NvnWinBuilder *s) {
  return s->ntex;
}

static int nvnWindowBuilderGetPresentInterval(const NvnWinBuilder *s) {
  return s->interval;
}

static void *nvnWindowGetNativeWindow(const NvnWin *s) {
  return (void *)s->native;
}

static int nvnWindowGetNumActiveTextures(const NvnWin *s) {
  return s->nactive > 0 && s->nactive <= s->ntex ? s->nactive : s->ntex;
}

static int nvnWindowGetNumTextures(const NvnWin *s) { return s->ntex; }

static int nvnTextureBuilderGetDepth(const NvnTexBuilder *s) {
  return s->depth;
}

static int nvnTextureBuilderGetDepthStencilMode(const NvnTexBuilder *s) {
  return s->dsmode;
}

static int nvnTextureBuilderGetLevels(const NvnTexBuilder *s) {
  return s->levels;
}

static uint64_t nvnTextureBuilderGetMemoryOffset(const NvnTexBuilder *s) {
  return s->off;
}

static void *nvnTextureBuilderGetMemoryPool(const NvnTexBuilder *s) {
  return (void *)s->pool;
}

static int nvnTextureBuilderGetSamples(const NvnTexBuilder *s) {
  return s->samples;
}

static uint64_t nvnTextureBuilderGetStride(const NvnTexBuilder *s) {
  return s->stride;
}

static int nvnTextureBuilderGetTarget(const NvnTexBuilder *s) {
  return s->target;
}

static int nvnTextureBuilderGetFlags(const NvnTexBuilder *s) {
  return s->flags;
}

static int nvnTextureBuilderGetFormat(const NvnTexBuilder *s) {
  return s->format;
}

static void *nvnTextureBuilderGetDevice(const NvnTexBuilder *s) {
  return (void *)s->dev;
}

static int nvnTextureBuilderGetGLTextureName(const NvnTexBuilder *s) {
  return s->gl_name;
}

static void *nvnTextureBuilderGetPackagedTextureData(const NvnTexBuilder *s) {
  return (void *)s->pkg_data;
}

static int nvnTextureBuilderGetStorageClass(const NvnTexBuilder *s) {
  return o2n_nvn_storage_class(s->format, s->flags, s->target);
}

static int nvnTextureBuilderGetRawStorageClass(const NvnTexBuilder *s) {
  return o2n_nvn_raw_storage_class(s->format, s->flags);
}

static void nvnTextureBuilderGetSwizzle(const NvnTexBuilder *s, int *r, int *g, int *b,
                        int *a) {
  give_four(r, g, b, a, s->has_swizzle ? s->swizzle : straight);
}

static int nvnTextureGetDepth(const NvnTex *s) { return s->depth; }

static int nvnTextureGetDepthStencilMode(const NvnTex *s) { return s->dsmode; }

static int nvnTextureGetLevels(const NvnTex *s) { return s->levels; }

static uint64_t nvnTextureGetMemoryOffset(const NvnTex *s) { return s->off; }

static void *nvnTextureGetMemoryPool(const NvnTex *s) {
  return (void *)s->pool;
}

static int nvnTextureGetSamples(const NvnTex *s) { return s->samples; }

static uint64_t nvnTextureGetStride(const NvnTex *s) { return s->stride; }

static uint64_t nvnTextureGetTextureAddress(const NvnTex *s) {
  return s->magic == NVN_TEX_MAGIC ? s->gpu : 0;
}

static uint64_t nvnTextureGetDebugID(const NvnTex *s) { return (uintptr_t)s; }

static int nvnTextureGetStorageClass(const NvnTex *s) {
  return o2n_nvn_storage_class(s->format, s->flags, s->target);
}

static int nvnTextureGetRawStorageClass(const NvnTex *s) {
  return o2n_nvn_raw_storage_class(s->format, s->flags);
}

static void nvnTextureGetSwizzle(const NvnTex *s, int *r, int *g, int *b,
                        int *a) {
  give_four(r, g, b, a, s->has_swizzle ? s->swizzle : straight);
}

static void nvnEventBuilderSetDefaults(NvnEventBuilder *s) {
  *s = (NvnEventBuilder){0};
}

static void nvnEventBuilderSetStorage(NvnEventBuilder *s, const NvnPool *pool,
                                      int64_t off) {
  s->pool = pool;
  s->off = off;
}

static void nvnQueueBuilderSetQueuePriority(NvnQueueBuilder *s, int value) {
  s->priority = value;
}

static void nvnQueueBuilderSetRayTracingMemorySize(NvnQueueBuilder *s,
                                                   size_t size) {
  s->rt_size = limit32(size);
}

static void nvnQueueBuilderSetQueueMemory(NvnQueueBuilder *s, void *mem,
                                          size_t size) {
  s->mem = mem;
  s->mem_size = limit32(size);
}

static void nvnWindowBuilderSetColorSpace(NvnWinBuilder *s, int value) {
  if (value)
    SAY_ONCE(O2N_INFO,
             "NVN: window colour space %d asked for; the Switch 1 output is "
             "SDR (kept for the getter only)",
             value);
  s->color_space = value;
}

static void nvnWindowBuilderSetNumActiveTextures(NvnWinBuilder *s, int value) {
  s->nactive = value;
}

static const NvnTex *nvnWindowBuilderGetTexture(const NvnWinBuilder *s,
                                                int index) {
  return (unsigned)index < (unsigned)s->ntex && index < NVN_WINDOW_TEXTURES
             ? s->tex[index]
             : 0;
}

/* The rectangle is four ints: x, y, width, height. */
static void nvnWindowGetCrop(const NvnWin *s, int *rect) {
  if (rect)
    o2n_memcpy(rect, s->crop, 4 * sizeof *rect);
}

static void nvnTextureBuilderSetDepthStencilMode(NvnTexBuilder *s, int value) {
  s->dsmode = value;
}

static void nvnTextureBuilderSetGLTextureName(NvnTexBuilder *s,
                                              uint32_t value) {
  if (value)
    SAY_ONCE(O2N_INFO,
             "NVN: a GL texture name was given to a texture builder; there is "
             "no GL here (kept for the getter only)");
  s->gl_name = value;
}

static void nvnTextureBuilderSetPackagedTextureData(NvnTexBuilder *s,
                                                    const void *p) {
  s->pkg_data = p;
}

static void nvnTextureBuilderSetSwizzle(NvnTexBuilder *s, int r, int g, int b,
                                        int a) {
  const uint8_t order[4] = {(uint8_t)r, (uint8_t)g, (uint8_t)b, (uint8_t)a};
  uint8_t changed = 0;
  for (unsigned i = 0; i < 4; ++i) {
    s->swizzle[i] = order[i];
    changed |= order[i] ^ straight[i];
  }
  s->has_swizzle = changed != 0;
}

static bool nvnTextureViewGetDepthStencilMode(const NvnView *s, int *out) {
  bool set = s->set & NVN_VIEW_DSMODE;
  give(out, set ? s->dsmode : 0);
  return set;
}

static bool nvnTextureViewGetFormat(const NvnView *s, int *out) {
  bool set = s->set & NVN_VIEW_FORMAT;
  give(out, set ? s->format : NVN_FORMAT_NONE);
  return set;
}

static bool nvnTextureViewGetTarget(const NvnView *s, int *out) {
  bool set = s->set & NVN_VIEW_TARGET;
  give(out, set ? s->target : 0);
  return set;
}

static bool nvnTextureViewGetLevels(const NvnView *s, int *first, int *count) {
  bool set = s->set & NVN_VIEW_LEVELS;
  give(first, set ? s->base_level : 0);
  give(count, set ? s->nlevels : 0);
  return set;
}

static bool nvnTextureViewGetLayers(const NvnView *s, int *first, int *count) {
  bool set = s->set & NVN_VIEW_LAYERS;
  give(first, set ? s->min_layer : 0);
  give(count, set ? s->nlayers : 0);
  return set;
}

static bool nvnTextureViewGetSwizzle(const NvnView *s, int *r, int *g, int *b,
                                     int *a) {
  bool set = s->set & NVN_VIEW_SWIZZLE;
  give_four(r, g, b, a, set ? s->swizzle : straight);
  return set;
}

static float nvnSamplerBuilderGetLodBias(const NvnSamplerBuilder *s) {
  return s->p.lod_bias;
}

static float nvnSamplerBuilderGetMaxAnisotropy(const NvnSamplerBuilder *s) {
  return s->p.aniso;
}

static int nvnSamplerBuilderGetReductionFilter(const NvnSamplerBuilder *s) {
  return s->p.reduction;
}

static void nvnSamplerBuilderGetLodClamp(const NvnSamplerBuilder *s, float *v0,
                                         float *v1) {
  give_float(v0, s->p.lod_min);
  give_float(v1, s->p.lod_max);
}

static void nvnSamplerBuilderGetCompare(const NvnSamplerBuilder *s, int *v0,
                                        int *v1) {
  give(v0, s->p.compare_mode);
  give(v1, s->p.compare_func);
}

static void nvnSamplerBuilderGetMinMagFilter(const NvnSamplerBuilder *s,
                                             int *v0, int *v1) {
  give(v0, s->p.min_filter);
  give(v1, s->p.mag_filter);
}

static void nvnSamplerBuilderGetWrapMode(const NvnSamplerBuilder *s, int *v0,
                                         int *v1, int *v2) {
  give(v0, s->p.wrap_s);
  give(v1, s->p.wrap_t);
  give(v2, s->p.wrap_r);
}

static void nvnSamplerBuilderGetBorderColor(const NvnSamplerBuilder *s,
                                            float *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

static void nvnSamplerBuilderGetBorderColori(const NvnSamplerBuilder *s,
                                             int32_t *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

static void nvnSamplerBuilderGetBorderColorui(const NvnSamplerBuilder *s,
                                              uint32_t *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

static float nvnSamplerGetLodBias(const NvnSampler *s) { return s->p.lod_bias; }

static float nvnSamplerGetMaxAnisotropy(const NvnSampler *s) {
  return s->p.aniso;
}

static int nvnSamplerGetReductionFilter(const NvnSampler *s) {
  return s->p.reduction;
}

static void nvnSamplerGetLodClamp(const NvnSampler *s, float *v0, float *v1) {
  give_float(v0, s->p.lod_min);
  give_float(v1, s->p.lod_max);
}

static void nvnSamplerGetCompare(const NvnSampler *s, int *v0, int *v1) {
  give(v0, s->p.compare_mode);
  give(v1, s->p.compare_func);
}

static void nvnSamplerGetMinMagFilter(const NvnSampler *s, int *v0, int *v1) {
  give(v0, s->p.min_filter);
  give(v1, s->p.mag_filter);
}

static void nvnSamplerGetWrapMode(const NvnSampler *s, int *v0, int *v1,
                                  int *v2) {
  give(v0, s->p.wrap_s);
  give(v1, s->p.wrap_t);
  give(v2, s->p.wrap_r);
}

static void nvnSamplerGetBorderColor(const NvnSampler *s, float *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

static void nvnSamplerGetBorderColori(const NvnSampler *s, int32_t *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

static void nvnSamplerGetBorderColorui(const NvnSampler *s, uint32_t *out) {
  if (out)
    o2n_memcpy(out, s->p.border, sizeof s->p.border);
}

/* The device is set before the defaults and has to survive them. */
static void nvnSamplerBuilderSetDefaults(NvnSamplerBuilder *s) {
  void *device = s->dev;
  o2n_memset(s, 0, sizeof *s);
  s->dev = device;
  s->p.min_filter = s->p.mag_filter = 1;
  s->p.wrap_s = s->p.wrap_t = s->p.wrap_r = 1;
  s->p.compare_func = 2;
  s->p.lod_max = 1000;
  s->p.aniso = 1;
}

static void *nvnSamplerBuilderGetDevice(const NvnSamplerBuilder *s) {
  return s->dev;
}

static float nvnSamplerBuilderGetLodSnap(const NvnSamplerBuilder *s) {
  return 0.0f;
}

static void nvnSamplerBuilderSetLodSnap(NvnSamplerBuilder *s, float value) {
  (void)s;
  if (value != 0)
    SAY_ONCE(O2N_ERR,
             "NVN: sampler LOD snap %d/1000 is not kept; trilinear filtering "
             "stays exact",
             (int)(value * 1000));
}

static void nvnSamplerBuilderSetBorderColori(NvnSamplerBuilder *s,
                                             const int32_t *in) {
  if (in)
    o2n_memcpy(s->p.border, in, sizeof s->p.border);
}

static void nvnSamplerBuilderSetBorderColorui(NvnSamplerBuilder *s,
                                              const uint32_t *in) {
  if (in)
    o2n_memcpy(s->p.border, in, sizeof s->p.border);
}

static uint64_t nvnSamplerGetDebugID(const NvnSampler *s) {
  return (uintptr_t)s;
}

static bool nvnSamplerCompare(const NvnSampler *a, const NvnSampler *b) {
  return o2n_memcmp(&a->p, &b->p, sizeof a->p) == 0;
}

static bool nvnTextureViewCompare(const NvnView *a, const NvnView *b) {
  if (a->set != b->set)
    return false;
  unsigned fields = a->set;
  return (!(fields & NVN_VIEW_LEVELS) ||
          (a->base_level == b->base_level && a->nlevels == b->nlevels)) &&
         (!(fields & NVN_VIEW_LAYERS) ||
          (a->min_layer == b->min_layer && a->nlayers == b->nlayers)) &&
         (!(fields & NVN_VIEW_FORMAT) || a->format == b->format) &&
         (!(fields & NVN_VIEW_TARGET) || a->target == b->target) &&
         (!(fields & NVN_VIEW_SWIZZLE) ||
          !o2n_memcmp(a->swizzle, b->swizzle, 4)) &&
         (!(fields & NVN_VIEW_DSMODE) || a->dsmode == b->dsmode);
}

static bool nvnTextureCompare(const NvnTex *a, const NvnTex *b) {
  return a->flags == b->flags && a->target == b->target &&
         a->format == b->format && a->width == b->width &&
         a->height == b->height && a->depth == b->depth &&
         a->levels == b->levels && a->samples == b->samples &&
         a->pool == b->pool && a->off == b->off && a->stride == b->stride &&
         a->dsmode == b->dsmode && a->has_swizzle == b->has_swizzle &&
         (!a->has_swizzle || !o2n_memcmp(a->swizzle, b->swizzle, 4));
}

static size_t nvnQueueBuilderGetQueueMemorySize(const NvnQueueBuilder *s) {
  (void)s;
  return 4096;
}

static const void *
nvnTextureBuilderGetPackagedTextureLayout(const NvnTexBuilder *s) {
  return s->has_layout ? s->layout : NULL;
}

/* The size of NVN's struct for it. It is in the game's memory: not a byte
   behind it may be written. */
enum { SPARSE_LAYOUT_BYTES = 32 };

static void sparse_layout(void *out) {
  SAY_ONCE(O2N_ERR,
           "NVN: a sparse texture tile layout was asked for; the Switch 1 "
           "backend has no sparse textures (no tiled levels returned)");
  if (out)
    o2n_memset(out, 0, SPARSE_LAYOUT_BYTES);
}

static void nvnTextureGetSparseTileLayout(const NvnTex *s, void *out) {
  (void)s;
  sparse_layout(out);
}

static size_t nvnTextureGetZCullStorageSize(const NvnTex *s) {
  (void)s;
  return 0;
}

static void nvnTextureBuilderGetSparseTileLayout(const NvnTexBuilder *s,
                                                 void *out) {
  (void)s;
  sparse_layout(out);
}

static size_t nvnTextureBuilderGetZCullStorageSize(const NvnTexBuilder *s) {
  (void)s;
  return 0;
}

static const O2nNvnEntry state_entries[] = {
    {"nvnBlendStateGetAdvancedMode", (void *)nvnBlendStateGetAdvancedMode},
    {"nvnBlendStateGetAdvancedNormalizedDst",
     (void *)nvnBlendStateGetAdvancedNormalizedDst},
    {"nvnBlendStateGetAdvancedOverlap",
     (void *)nvnBlendStateGetAdvancedOverlap},
    {"nvnBlendStateGetAdvancedPremultipliedSrc",
     (void *)nvnBlendStateGetAdvancedPremultipliedSrc},
    {"nvnBlendStateGetBlendEquation", (void *)nvnBlendStateGetBlendEquation},
    {"nvnBlendStateGetBlendFunc", (void *)nvnBlendStateGetBlendFunc},
    {"nvnBlendStateGetBlendTarget", (void *)nvnBlendStateGetBlendTarget},
    {"nvnBlendStateSetAdvancedMode", (void *)nvnBlendStateSetAdvancedMode},
    {"nvnBlendStateSetAdvancedNormalizedDst",
     (void *)nvnBlendStateSetAdvancedNormalizedDst},
    {"nvnBlendStateSetAdvancedOverlap",
     (void *)nvnBlendStateSetAdvancedOverlap},
    {"nvnBlendStateSetAdvancedPremultipliedSrc",
     (void *)nvnBlendStateSetAdvancedPremultipliedSrc},
    {"nvnBlendStateSetBlendEquation", (void *)nvnBlendStateSetBlendEquation},
    {"nvnBlendStateSetBlendFunc", (void *)nvnBlendStateSetBlendFunc},
    {"nvnBlendStateSetBlendTarget", (void *)nvnBlendStateSetBlendTarget},
    {"nvnBlendStateSetDefaults", (void *)nvnBlendStateSetDefaults},
    {"nvnBufferBuilderGetDevice", (void *)nvnBufferBuilderGetDevice},
    {"nvnBufferBuilderGetMemoryOffset",
     (void *)nvnBufferBuilderGetMemoryOffset},
    {"nvnBufferBuilderGetMemoryPool", (void *)nvnBufferBuilderGetMemoryPool},
    {"nvnBufferBuilderGetSize", (void *)nvnBufferBuilderGetSize},
    {"nvnBufferGetDebugID", (void *)nvnBufferGetDebugID},
    {"nvnBufferGetMemoryOffset", (void *)nvnBufferGetMemoryOffset},
    {"nvnChannelMaskStateGetChannelMask",
     (void *)nvnChannelMaskStateGetChannelMask},
    {"nvnChannelMaskStateSetChannelMask",
     (void *)nvnChannelMaskStateSetChannelMask},
    {"nvnChannelMaskStateSetDefaults", (void *)nvnChannelMaskStateSetDefaults},
    {"nvnColorStateGetAlphaTest", (void *)nvnColorStateGetAlphaTest},
    {"nvnColorStateGetBlendEnable", (void *)nvnColorStateGetBlendEnable},
    {"nvnColorStateGetLogicOp", (void *)nvnColorStateGetLogicOp},
    {"nvnColorStateSetAlphaTest", (void *)nvnColorStateSetAlphaTest},
    {"nvnColorStateSetBlendEnable", (void *)nvnColorStateSetBlendEnable},
    {"nvnColorStateSetDefaults", (void *)nvnColorStateSetDefaults},
    {"nvnColorStateSetLogicOp", (void *)nvnColorStateSetLogicOp},
    {"nvnDepthStencilStateGetDepthFunc",
     (void *)nvnDepthStencilStateGetDepthFunc},
    {"nvnDepthStencilStateGetDepthTestEnable",
     (void *)nvnDepthStencilStateGetDepthTestEnable},
    {"nvnDepthStencilStateGetDepthWriteEnable",
     (void *)nvnDepthStencilStateGetDepthWriteEnable},
    {"nvnDepthStencilStateGetStencilFunc",
     (void *)nvnDepthStencilStateGetStencilFunc},
    {"nvnDepthStencilStateGetStencilOp",
     (void *)nvnDepthStencilStateGetStencilOp},
    {"nvnDepthStencilStateGetStencilTestEnable",
     (void *)nvnDepthStencilStateGetStencilTestEnable},
    {"nvnDepthStencilStateSetDefaults",
     (void *)nvnDepthStencilStateSetDefaults},
    {"nvnDepthStencilStateSetDepthFunc",
     (void *)nvnDepthStencilStateSetDepthFunc},
    {"nvnDepthStencilStateSetDepthTestEnable",
     (void *)nvnDepthStencilStateSetDepthTestEnable},
    {"nvnDepthStencilStateSetDepthWriteEnable",
     (void *)nvnDepthStencilStateSetDepthWriteEnable},
    {"nvnDepthStencilStateSetStencilFunc",
     (void *)nvnDepthStencilStateSetStencilFunc},
    {"nvnDepthStencilStateSetStencilOp",
     (void *)nvnDepthStencilStateSetStencilOp},
    {"nvnDepthStencilStateSetStencilTestEnable",
     (void *)nvnDepthStencilStateSetStencilTestEnable},
    {"nvnDeviceBuilderGetFlags", (void *)nvnDeviceBuilderGetFlags},
    {"nvnDeviceGetDepthMode", (void *)nvnDeviceGetDepthMode},
    {"nvnDeviceGetFlags", (void *)nvnDeviceGetFlags},
    {"nvnDeviceGetWindowOriginMode", (void *)nvnDeviceGetWindowOriginMode},
    {"nvnEventBuilderGetMemoryOffset", (void *)nvnEventBuilderGetMemoryOffset},
    {"nvnEventBuilderGetMemoryPool", (void *)nvnEventBuilderGetMemoryPool},
    {"nvnEventBuilderSetDefaults", (void *)nvnEventBuilderSetDefaults},
    {"nvnEventBuilderSetStorage", (void *)nvnEventBuilderSetStorage},
    {"nvnEventGetMemoryOffset", (void *)nvnEventGetMemoryOffset},
    {"nvnEventGetMemoryPool", (void *)nvnEventGetMemoryPool},
    {"nvnMemoryPoolBuilderGetDevice", (void *)nvnMemoryPoolBuilderGetDevice},
    {"nvnMemoryPoolBuilderGetFlags", (void *)nvnMemoryPoolBuilderGetFlags},
    {"nvnMemoryPoolBuilderGetMemory", (void *)nvnMemoryPoolBuilderGetMemory},
    {"nvnMemoryPoolBuilderGetSize", (void *)nvnMemoryPoolBuilderGetSize},
    {"nvnMemoryPoolGetSize", (void *)nvnMemoryPoolGetSize},
    {"nvnMultisampleStateGetAlphaToCoverageDither",
     (void *)nvnMultisampleStateGetAlphaToCoverageDither},
    {"nvnMultisampleStateGetAlphaToCoverageEnable",
     (void *)nvnMultisampleStateGetAlphaToCoverageEnable},
    {"nvnMultisampleStateGetCoverageModulationMode",
     (void *)nvnMultisampleStateGetCoverageModulationMode},
    {"nvnMultisampleStateGetCoverageToColorEnable",
     (void *)nvnMultisampleStateGetCoverageToColorEnable},
    {"nvnMultisampleStateGetCoverageToColorOutput",
     (void *)nvnMultisampleStateGetCoverageToColorOutput},
    {"nvnMultisampleStateGetCoverageTruncationEnable",
     (void *)nvnMultisampleStateGetCoverageTruncationEnable},
    {"nvnMultisampleStateGetMultisampleEnable",
     (void *)nvnMultisampleStateGetMultisampleEnable},
    {"nvnMultisampleStateGetRasterSamples",
     (void *)nvnMultisampleStateGetRasterSamples},
    {"nvnMultisampleStateGetSampleLocationsEnable",
     (void *)nvnMultisampleStateGetSampleLocationsEnable},
    {"nvnMultisampleStateGetSampleLocationsGrid",
     (void *)nvnMultisampleStateGetSampleLocationsGrid},
    {"nvnMultisampleStateGetSampleLocationsGridEnable",
     (void *)nvnMultisampleStateGetSampleLocationsGridEnable},
    {"nvnMultisampleStateGetSamples", (void *)nvnMultisampleStateGetSamples},
    {"nvnMultisampleStateSetAlphaToCoverageDither",
     (void *)nvnMultisampleStateSetAlphaToCoverageDither},
    {"nvnMultisampleStateSetAlphaToCoverageEnable",
     (void *)nvnMultisampleStateSetAlphaToCoverageEnable},
    {"nvnMultisampleStateSetCoverageModulationMode",
     (void *)nvnMultisampleStateSetCoverageModulationMode},
    {"nvnMultisampleStateSetCoverageToColorEnable",
     (void *)nvnMultisampleStateSetCoverageToColorEnable},
    {"nvnMultisampleStateSetCoverageToColorOutput",
     (void *)nvnMultisampleStateSetCoverageToColorOutput},
    {"nvnMultisampleStateSetCoverageTruncationEnable",
     (void *)nvnMultisampleStateSetCoverageTruncationEnable},
    {"nvnMultisampleStateSetDefaults", (void *)nvnMultisampleStateSetDefaults},
    {"nvnMultisampleStateSetMultisampleEnable",
     (void *)nvnMultisampleStateSetMultisampleEnable},
    {"nvnMultisampleStateSetRasterSamples",
     (void *)nvnMultisampleStateSetRasterSamples},
    {"nvnMultisampleStateSetSampleLocations",
     (void *)nvnMultisampleStateSetSampleLocations},
    {"nvnMultisampleStateSetSampleLocationsEnable",
     (void *)nvnMultisampleStateSetSampleLocationsEnable},
    {"nvnMultisampleStateSetSampleLocationsGridEnable",
     (void *)nvnMultisampleStateSetSampleLocationsGridEnable},
    {"nvnMultisampleStateSetSamples", (void *)nvnMultisampleStateSetSamples},
    {"nvnPolygonStateGetCullFace", (void *)nvnPolygonStateGetCullFace},
    {"nvnPolygonStateGetFrontFace", (void *)nvnPolygonStateGetFrontFace},
    {"nvnPolygonStateGetPolygonMode", (void *)nvnPolygonStateGetPolygonMode},
    {"nvnPolygonStateGetPolygonOffsetEnables",
     (void *)nvnPolygonStateGetPolygonOffsetEnables},
    {"nvnPolygonStateSetCullFace", (void *)nvnPolygonStateSetCullFace},
    {"nvnPolygonStateSetDefaults", (void *)nvnPolygonStateSetDefaults},
    {"nvnPolygonStateSetFrontFace", (void *)nvnPolygonStateSetFrontFace},
    {"nvnPolygonStateSetPolygonMode", (void *)nvnPolygonStateSetPolygonMode},
    {"nvnPolygonStateSetPolygonOffsetEnables",
     (void *)nvnPolygonStateSetPolygonOffsetEnables},
    {"nvnQueueBuilderGetCommandFlushThreshold",
     (void *)nvnQueueBuilderGetCommandFlushThreshold},
    {"nvnQueueBuilderGetCommandMemorySize",
     (void *)nvnQueueBuilderGetCommandMemorySize},
    {"nvnQueueBuilderGetComputeMemorySize",
     (void *)nvnQueueBuilderGetComputeMemorySize},
    {"nvnQueueBuilderGetControlMemorySize",
     (void *)nvnQueueBuilderGetControlMemorySize},
    {"nvnQueueBuilderGetDevice", (void *)nvnQueueBuilderGetDevice},
    {"nvnQueueBuilderGetFlags", (void *)nvnQueueBuilderGetFlags},
    {"nvnQueueBuilderGetMemory", (void *)nvnQueueBuilderGetMemory},
    {"nvnQueueBuilderGetMemorySize", (void *)nvnQueueBuilderGetMemorySize},
    {"nvnQueueBuilderGetPrimaryQueue", (void *)nvnQueueBuilderGetPrimaryQueue},
    {"nvnQueueBuilderGetQueueMemorySize",
     (void *)nvnQueueBuilderGetQueueMemorySize},
    {"nvnQueueBuilderGetQueuePriority",
     (void *)nvnQueueBuilderGetQueuePriority},
    {"nvnQueueBuilderGetRayTracingMemorySize",
     (void *)nvnQueueBuilderGetRayTracingMemorySize},
    {"nvnQueueBuilderSetQueueMemory", (void *)nvnQueueBuilderSetQueueMemory},
    {"nvnQueueBuilderSetQueuePriority",
     (void *)nvnQueueBuilderSetQueuePriority},
    {"nvnQueueBuilderSetRayTracingMemorySize",
     (void *)nvnQueueBuilderSetRayTracingMemorySize},
    {"nvnSamplerBuilderGetBorderColor",
     (void *)nvnSamplerBuilderGetBorderColor},
    {"nvnSamplerBuilderGetBorderColori",
     (void *)nvnSamplerBuilderGetBorderColori},
    {"nvnSamplerBuilderGetBorderColorui",
     (void *)nvnSamplerBuilderGetBorderColorui},
    {"nvnSamplerBuilderGetCompare", (void *)nvnSamplerBuilderGetCompare},
    {"nvnSamplerBuilderGetDevice", (void *)nvnSamplerBuilderGetDevice},
    {"nvnSamplerBuilderGetLodBias", (void *)nvnSamplerBuilderGetLodBias},
    {"nvnSamplerBuilderGetLodClamp", (void *)nvnSamplerBuilderGetLodClamp},
    {"nvnSamplerBuilderGetLodSnap", (void *)nvnSamplerBuilderGetLodSnap},
    {"nvnSamplerBuilderGetMaxAnisotropy",
     (void *)nvnSamplerBuilderGetMaxAnisotropy},
    {"nvnSamplerBuilderGetMinMagFilter",
     (void *)nvnSamplerBuilderGetMinMagFilter},
    {"nvnSamplerBuilderGetReductionFilter",
     (void *)nvnSamplerBuilderGetReductionFilter},
    {"nvnSamplerBuilderGetWrapMode", (void *)nvnSamplerBuilderGetWrapMode},
    {"nvnSamplerBuilderSetBorderColori",
     (void *)nvnSamplerBuilderSetBorderColori},
    {"nvnSamplerBuilderSetBorderColorui",
     (void *)nvnSamplerBuilderSetBorderColorui},
    {"nvnSamplerBuilderSetDefaults", (void *)nvnSamplerBuilderSetDefaults},
    {"nvnSamplerBuilderSetLodSnap", (void *)nvnSamplerBuilderSetLodSnap},
    {"nvnSamplerCompare", (void *)nvnSamplerCompare},
    {"nvnSamplerGetBorderColor", (void *)nvnSamplerGetBorderColor},
    {"nvnSamplerGetBorderColori", (void *)nvnSamplerGetBorderColori},
    {"nvnSamplerGetBorderColorui", (void *)nvnSamplerGetBorderColorui},
    {"nvnSamplerGetCompare", (void *)nvnSamplerGetCompare},
    {"nvnSamplerGetDebugID", (void *)nvnSamplerGetDebugID},
    {"nvnSamplerGetLodBias", (void *)nvnSamplerGetLodBias},
    {"nvnSamplerGetLodClamp", (void *)nvnSamplerGetLodClamp},
    {"nvnSamplerGetMaxAnisotropy", (void *)nvnSamplerGetMaxAnisotropy},
    {"nvnSamplerGetMinMagFilter", (void *)nvnSamplerGetMinMagFilter},
    {"nvnSamplerGetReductionFilter", (void *)nvnSamplerGetReductionFilter},
    {"nvnSamplerGetWrapMode", (void *)nvnSamplerGetWrapMode},
    {"nvnTextureBuilderGetDepth", (void *)nvnTextureBuilderGetDepth},
    {"nvnTextureBuilderGetDepthStencilMode",
     (void *)nvnTextureBuilderGetDepthStencilMode},
    {"nvnTextureBuilderGetDevice", (void *)nvnTextureBuilderGetDevice},
    {"nvnTextureBuilderGetFlags", (void *)nvnTextureBuilderGetFlags},
    {"nvnTextureBuilderGetFormat", (void *)nvnTextureBuilderGetFormat},
    {"nvnTextureBuilderGetGLTextureName",
     (void *)nvnTextureBuilderGetGLTextureName},
    {"nvnTextureBuilderGetLevels", (void *)nvnTextureBuilderGetLevels},
    {"nvnTextureBuilderGetMemoryOffset",
     (void *)nvnTextureBuilderGetMemoryOffset},
    {"nvnTextureBuilderGetMemoryPool", (void *)nvnTextureBuilderGetMemoryPool},
    {"nvnTextureBuilderGetPackagedTextureData",
     (void *)nvnTextureBuilderGetPackagedTextureData},
    {"nvnTextureBuilderGetPackagedTextureLayout",
     (void *)nvnTextureBuilderGetPackagedTextureLayout},
    {"nvnTextureBuilderGetRawStorageClass",
     (void *)nvnTextureBuilderGetRawStorageClass},
    {"nvnTextureBuilderGetSamples", (void *)nvnTextureBuilderGetSamples},
    {"nvnTextureBuilderGetSparseTileLayout",
     (void *)nvnTextureBuilderGetSparseTileLayout},
    {"nvnTextureBuilderGetStorageClass",
     (void *)nvnTextureBuilderGetStorageClass},
    {"nvnTextureBuilderGetStride", (void *)nvnTextureBuilderGetStride},
    {"nvnTextureBuilderGetSwizzle", (void *)nvnTextureBuilderGetSwizzle},
    {"nvnTextureBuilderGetTarget", (void *)nvnTextureBuilderGetTarget},
    {"nvnTextureBuilderGetZCullStorageSize",
     (void *)nvnTextureBuilderGetZCullStorageSize},
    {"nvnTextureBuilderSetDepthStencilMode",
     (void *)nvnTextureBuilderSetDepthStencilMode},
    {"nvnTextureBuilderSetGLTextureName",
     (void *)nvnTextureBuilderSetGLTextureName},
    {"nvnTextureBuilderSetPackagedTextureData",
     (void *)nvnTextureBuilderSetPackagedTextureData},
    {"nvnTextureBuilderSetSwizzle", (void *)nvnTextureBuilderSetSwizzle},
    {"nvnTextureCompare", (void *)nvnTextureCompare},
    {"nvnTextureGetDebugID", (void *)nvnTextureGetDebugID},
    {"nvnTextureGetDepth", (void *)nvnTextureGetDepth},
    {"nvnTextureGetDepthStencilMode", (void *)nvnTextureGetDepthStencilMode},
    {"nvnTextureGetLevels", (void *)nvnTextureGetLevels},
    {"nvnTextureGetMemoryOffset", (void *)nvnTextureGetMemoryOffset},
    {"nvnTextureGetMemoryPool", (void *)nvnTextureGetMemoryPool},
    {"nvnTextureGetRawStorageClass", (void *)nvnTextureGetRawStorageClass},
    {"nvnTextureGetSamples", (void *)nvnTextureGetSamples},
    {"nvnTextureGetSparseTileLayout", (void *)nvnTextureGetSparseTileLayout},
    {"nvnTextureGetStorageClass", (void *)nvnTextureGetStorageClass},
    {"nvnTextureGetStride", (void *)nvnTextureGetStride},
    {"nvnTextureGetSwizzle", (void *)nvnTextureGetSwizzle},
    {"nvnTextureGetTextureAddress", (void *)nvnTextureGetTextureAddress},
    {"nvnTextureGetZCullStorageSize", (void *)nvnTextureGetZCullStorageSize},
    {"nvnTextureViewCompare", (void *)nvnTextureViewCompare},
    {"nvnTextureViewGetDepthStencilMode",
     (void *)nvnTextureViewGetDepthStencilMode},
    {"nvnTextureViewGetFormat", (void *)nvnTextureViewGetFormat},
    {"nvnTextureViewGetLayers", (void *)nvnTextureViewGetLayers},
    {"nvnTextureViewGetLevels", (void *)nvnTextureViewGetLevels},
    {"nvnTextureViewGetSwizzle", (void *)nvnTextureViewGetSwizzle},
    {"nvnTextureViewGetTarget", (void *)nvnTextureViewGetTarget},
    {"nvnVertexAttribStateGetFormat", (void *)nvnVertexAttribStateGetFormat},
    {"nvnVertexAttribStateGetStreamIndex",
     (void *)nvnVertexAttribStateGetStreamIndex},
    {"nvnVertexAttribStateSetDefaults",
     (void *)nvnVertexAttribStateSetDefaults},
    {"nvnVertexAttribStateSetFormat", (void *)nvnVertexAttribStateSetFormat},
    {"nvnVertexAttribStateSetStreamIndex",
     (void *)nvnVertexAttribStateSetStreamIndex},
    {"nvnVertexStreamStateGetDivisor", (void *)nvnVertexStreamStateGetDivisor},
    {"nvnVertexStreamStateGetStride", (void *)nvnVertexStreamStateGetStride},
    {"nvnVertexStreamStateSetDefaults",
     (void *)nvnVertexStreamStateSetDefaults},
    {"nvnVertexStreamStateSetDivisor", (void *)nvnVertexStreamStateSetDivisor},
    {"nvnVertexStreamStateSetStride", (void *)nvnVertexStreamStateSetStride},
    {"nvnWindowBuilderGetColorSpace", (void *)nvnWindowBuilderGetColorSpace},
    {"nvnWindowBuilderGetDevice", (void *)nvnWindowBuilderGetDevice},
    {"nvnWindowBuilderGetNativeWindow",
     (void *)nvnWindowBuilderGetNativeWindow},
    {"nvnWindowBuilderGetNumActiveTextures",
     (void *)nvnWindowBuilderGetNumActiveTextures},
    {"nvnWindowBuilderGetNumTextures", (void *)nvnWindowBuilderGetNumTextures},
    {"nvnWindowBuilderGetPresentInterval",
     (void *)nvnWindowBuilderGetPresentInterval},
    {"nvnWindowBuilderGetTexture", (void *)nvnWindowBuilderGetTexture},
    {"nvnWindowBuilderSetColorSpace", (void *)nvnWindowBuilderSetColorSpace},
    {"nvnWindowBuilderSetNumActiveTextures",
     (void *)nvnWindowBuilderSetNumActiveTextures},
    {"nvnWindowGetCrop", (void *)nvnWindowGetCrop},
    {"nvnWindowGetNativeWindow", (void *)nvnWindowGetNativeWindow},
    {"nvnWindowGetNumActiveTextures", (void *)nvnWindowGetNumActiveTextures},
    {"nvnWindowGetNumTextures", (void *)nvnWindowGetNumTextures},
};
const O2nNvnCalls o2n_nvn_state_calls = {
    state_entries, sizeof state_entries / sizeof state_entries[0]};
void *o2n_nvn_state_lookup(const char *name) {
  size_t lo = 0, hi = o2n_nvn_state_calls.count;
  while (lo < hi) {
    size_t mid = lo + (hi - lo) / 2;
    int order = o2n_strcmp(name, state_entries[mid].name);
    if (!order)
      return state_entries[mid].fn;
    if (order < 0)
      hi = mid;
    else
      lo = mid + 1;
  }
  return NULL;
}
