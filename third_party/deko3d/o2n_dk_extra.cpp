// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
// What the runtime needs of deko3d 0.5.0 beyond its interface: two functions
// that are corrected on their way into the library (app/Makefile wraps them),
// two registers it never writes, and a look into a fence. README.md has the
// reasons.
#include "cmdbuf_writer.h"
#include "dk_device.h"
#include "dk_fence.h"
#include "dk_image.h"

using namespace dk::detail;

// The names the linker gives a wrapped function: __wrap_ ours, __real_ the library's.
#define ZCULL_INFO _ZN2dk6detail6Device20calcZcullStorageInfoERNS0_16ZcullStorageInfoEjjj13DkImageFormat8DkMsMode
#define BLIT_2D    _ZN2dk6detail12Blit2DEngineEPNS0_6CmdBufERKNS0_9ImageInfoES5_RKNS0_10BlitParamsEiijj
#define JOIN_(a, b) a##b
#define JOIN(a, b) JOIN_(a, b)

extern "C" {

void JOIN(__real_, ZCULL_INFO)(Device *, ZcullStorageInfo &, uint32_t, uint32_t, uint32_t,
                               DkImageFormat, DkMsMode);
void JOIN(__real_, BLIT_2D)(DkCmdBuf, const ImageInfo &, const ImageInfo &, const BlitParams &,
                            int32_t, int32_t, uint32_t, uint32_t);

// The GPU takes 16 bits of the layer's size.
void JOIN(__wrap_, ZCULL_INFO)(Device *device, ZcullStorageInfo &info, uint32_t width,
                               uint32_t height, uint32_t depth, DkImageFormat format, DkMsMode ms)
{
    JOIN(__real_, ZCULL_INFO)(device, info, width, height, depth, format, ms);
    info.layerSize = uint16_t(info.layerSize);
}

// The 2D engine wants the width of the picture, not of the tiles it fills.
static ImageInfo picture_width(ImageInfo image)
{
    if (!image.m_isLinear) {
        image.m_horizontal = image.m_widthMs;
    }
    return image;
}

void JOIN(__wrap_, BLIT_2D)(DkCmdBuf cb, const ImageInfo &from, const ImageInfo &to,
                            const BlitParams &area, int32_t step_x, int32_t step_y, uint32_t flags,
                            uint32_t factor)
{
    JOIN(__real_, BLIT_2D)(cb, picture_width(from), picture_width(to), area, step_x, step_y, flags,
                           factor);
}

// Registers of the 3D engine, in words. A colour target has 16, from 0x200 on.
enum : uint16_t {
    TARGET_LAYERS = 0x206,
    TARGET_FIRST_LAYER = 0x208,
    TARGET_STRIDE = 0x10,
    CONDITION = 0x554, // address, high and low half, then the mode
};

// Draw into colour target `id` from layer `first` on. count: the layers up to
// the last that may be drawn into; 0 leaves that as the bind has set it.
void o2nCmdBufSetColorTargetLayer(DkCmdBuf cb, uint32_t id, uint32_t first, uint32_t count)
{
    const uint16_t target = uint16_t(id * TARGET_STRIDE);
    CmdBufWriter w{cb};
    w.reserve(4);
    w << maxwell::MakeIncreasingCmd(maxwell::Subchannel3D, target + TARGET_FIRST_LAYER, first);
    if (count) {
        w << maxwell::MakeIncreasingCmd(maxwell::Subchannel3D, target + TARGET_LAYERS,
                                        first + count);
    }
}

// mode 1: draw. 3, 4: draw while the 64-bit values at addr and addr + 16 are
// equal, or are not.
void o2nCmdBufSetRenderCondition(DkCmdBuf cb, DkGpuAddr addr, uint32_t mode)
{
    CmdBufWriter w{cb};
    w.reserve(4);
    w << maxwell::MakeIncreasingCmd(maxwell::Subchannel3D, CONDITION, Iova(addr), mode);
}

// The word in memory that a queue's fence waits for, and the value it waits
// for. False for a fence that was never signalled or is not from a queue.
bool o2n_dk_fence_semaphore(const DkFence *fence, volatile uint32_t **word, uint32_t *value)
{
    if (fence->m_type != Fence::Internal) {
        return false;
    }
    *word = fence->m_internal.m_semaphoreCpuAddr;
    *value = fence->m_internal.m_semaphoreValue;
    return true;
}

} // extern "C"
