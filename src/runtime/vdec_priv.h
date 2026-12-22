/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/spin.h"
#include "o2n/vdec.h"
#include "o2n/vdec_core.h"

#define VD_MAX_DEC    8
#define VD_MAX_POOL   64
#define VD_MAX_FRAMES 48
#define VD_MAX_SPT    64

#define VD_MAGIC      0x4456324Fu /* "O2VD" */
#define VD_SYNC_MAGIC 0x5356324Fu /* "O2VS" */
#define VD_SPT_MAGIC  0x5456324Fu /* "O2VT" */

#define VD_EVENT_OFF  0x8u
#define VD_SPT_OFF    0x40u

enum {
    VD_VP8 = 0,
    VD_VP9 = 1,
    VD_H264 = 2,
    VD_AV1 = 3
};

enum {
    VD_REQ_NONE = 0,
    VD_REQ_GROW = 1,
    VD_REQ_FREE = 2
};

typedef struct {
    uint8_t *mem;
    uint32_t cap;
    uint16_t w;
    uint16_t h;
    bool bt709;
    bool full;
    uint32_t refs;
} VdFrame;

typedef struct {
    uint32_t magic;
    uint16_t w;
    uint16_t h;
    uint32_t fmt;
    uint32_t count;
    void *type;
} VdPool;

typedef struct {
    uint32_t magic;
    uint32_t key;
} VdTypeHead;

typedef struct {
    uint32_t magic;
    uint32_t armed;
    uint32_t want[4];
    uint32_t sig;
} VdSpt;

typedef struct {
    uint32_t key;
    uint32_t gen;
    int codec;
    uint16_t w;
    uint16_t h;
    void *type;
    void *event;
    int ev_want;
    bool ev_pend;
    O2nVdCore c;
    uint8_t *in[O2N_VD_HOLD];
    uint32_t in_cap[O2N_VD_HOLD];
    bool quit;
    uint32_t req;
    uint32_t req_slot;
    uint64_t req_size;
    uint32_t req_ok;
    O2nSpin rq;
    uint64_t dec_n;
    uint64_t dec_ns;
    uint64_t dec_max;
    uint64_t cvt_ns;
    uint64_t nopic;
    uint32_t once;
    uint32_t props_early;
} VdDec;

typedef struct {
    O2nVdecSdk sdk;
    O2nSpin lk;
    VdDec dec[VD_MAX_DEC];
    VdPool pool[VD_MAX_POOL];
    VdFrame frm[VD_MAX_FRAMES];
    void *spt[VD_MAX_SPT];
    uint32_t work;
    uint32_t nseq;
    bool worker_up;
    uint32_t reads;
    uint32_t reads_black;
    bool read_noted;
} VdState;

extern VdState g_vd;

bool vd_apply(VdDec *d, const O2nVdFilled *f, const O2nVdDropped *drop, int ev, bool sdk);
void vd_wake_worker(void);
void vd_wake_notifier(void);
bool vd_worker_start(void);
