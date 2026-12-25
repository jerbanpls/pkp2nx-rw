// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/fpsblock.h>
#include <o2n/util.h>

long o2n_fps_find(const uint8_t *mem, size_t len)
{
    /* The magic alone is not enough: the whole block has to be there. */
    const uint8_t *at = mem;
    for (size_t left = len; left >= O2N_FPS_BLOCK_SIZE; left -= 4, at += 4)
        if (o2n_rd32(at) == O2N_FPS_MAGIC) return at - mem;
    return -1;
}

static void record(O2nFpsRes *rows, uint32_t w, uint32_t h)
{
    if (h < 161 || h > 1440 || w > 2592 || 5*w < 3*h || 5*w > 9*h) return;
    for (unsigned i=0; i<O2N_FPS_RES_SLOTS; ++i) {
        O2nFpsRes *r = rows+i;
        if (!r->calls) {
            *r = (O2nFpsRes){w,h,1};
            return;
        }
        if (r->w == w && r->h == h) {
            if (r->calls < O2N_FPS_RES_ASK-1) ++r->calls;
            return;
        }
    }
}

void o2n_fps_bind(O2nFpsState *s, int color, uint32_t w, uint32_t h)
{
    if (s->res_on && color) record(s->depths,w,h);
}

void o2n_fps_viewport(O2nFpsState *s, float x, float y, float w, float h)
{
    if (!s->res_on || x || y || !(w>0 && h>0 && w<2593 && h<1441)) return;
    s->last_vp_w = (uint32_t)w;
    s->last_vp_h = (uint32_t)h;
    record(s->views,s->last_vp_w,s->last_vp_h);
}

void o2n_fps_scissor(O2nFpsState *s, int32_t x, int32_t y, int32_t w, int32_t h)
{
    /* Original reports a scissor only when both dimensions differ. */
    if (s->res_on && !x && !y && (uint32_t)w != s->last_vp_w && (uint32_t)h != s->last_vp_h)
        record(s->views,w,h);
}

void o2n_fps_frame(uint8_t *block, O2nFpsState *s, uint64_t tick, uint64_t hz)
{
    if (s->last && tick > s->last) {
        uint64_t elapsed = tick-s->last;
        o2n_wr32(block+O2N_FPS_OFF_TICKS+4*s->slot,(uint32_t)elapsed);
        s->slot = (s->slot+1)%O2N_FPS_TICKS;
        s->avg = s->avg ? s->avg + (elapsed-s->avg)*0.1 : (double)elapsed;
        float rate = (float)(hz/s->avg);
        __builtin_memcpy(block+O2N_FPS_OFF_AVG,&rate,sizeof rate);
    }
    if (!s->last) s->window = tick;
    if (hz && tick-s->window >= hz) {
        block[O2N_FPS_OFF_FPS] = s->count > 255 ? 255 : s->count;
        s->count = 0;
        s->window += hz;
        if (tick-s->window >= hz) s->window = tick;
    }
    s->last = tick;
    ++s->count;
    o2n_wr64(block+O2N_FPS_OFF_FRAME,++s->frame);
    block[O2N_FPS_OFF_API] = O2N_FPS_API_NVN;
    uint8_t *depth = block+O2N_FPS_OFF_DEPTHS;
    if (depth[4]==255 && depth[5]==255) s->res_on = 1;
    if (s->res_on) {
        /* Both supported targets are little-endian. */
        _Static_assert(sizeof(O2nFpsRes)==6,"packed overlay row");
        __builtin_memcpy(depth,s->depths,sizeof s->depths);
        __builtin_memcpy(block+O2N_FPS_OFF_VIEWS,s->views,sizeof s->views);
        __builtin_memset(s->depths,0,sizeof s->depths);
        __builtin_memset(s->views,0,sizeof s->views);
        s->last_vp_w = s->last_vp_h = 0;
    }
    block[O2N_FPS_OFF_ACTIVE] = 1; /* last: an overlay may look at any time */
}
