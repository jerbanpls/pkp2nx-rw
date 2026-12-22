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
} VdState;

extern VdState g_vd;
extern const char *const g_vd_codec[]; /* the names, by VD_VP8 ... */

/* nn::gs::NativeSyncHandle, passed by value in two registers. */
typedef struct {
    uint32_t w[4]; /* VD_SYNC_MAGIC, decoder key, buffer, its generation */
} VdSync;

/* Logged once a boot. */
enum {
    VD_ONCE_UNSUPPORTED, VD_ONCE_ENCRYPTED, VD_ONCE_FOREIGN_SYNC, VD_ONCE_HDR,
    VD_ONCE_NATIVE, VD_ONCE_ALIAS, VD_ONCE_REGION, VD_ONCE_RGBA_REGION,
    VD_ONCE_SPT_FULL, VD_ONCE_SPT_FOREIGN, VD_ONCE_PREF, VD_ONCE_FIFO,
    VD_ONCE_NO_WORKER,
};
bool vd_once(int kind); /* true the first time */

/* vdec.c: the decoder of an SDK DecoderType, with g_vd.lk taken; NULL, and the
   lock not held: the type is none of ours, or its decoder is finalized. */
VdDec *vd_enter(void *type);
void vd_leave(void);
bool vd_apply(VdDec *d, const O2nVdFilled *f, const O2nVdDropped *drop, int ev, bool sdk);
void vd_wake_worker(void);

/* vdec_event.c. Those with "sdk": true on a thread that nn::os knows, which
   then sets the event itself; or else the notifier has to, and they return
   true for vd_wake_notifier. All but the first two want g_vd.lk held. */
bool vd_events_up(void);
bool vd_event_make(void *ev, const char *what);
void vd_event_set(void *ev, int what);
bool vd_event_dec(VdDec *d, int ev, bool sdk);
bool vd_event_filled(const VdDec *d, uint32_t buffer, bool sdk);
void vd_event_dec_gone(const VdDec *d);
void vd_wake_notifier(void);
bool vd_sync_trywait(const VdSync *s);
void vd_sync_wait(const VdSync *s);
bool vd_sync_timedwait(const VdSync *s, int64_t ns);
uint32_t vd_spt_create(void *e);
void vd_spt_holder(void *holder, void *e);
uint32_t vd_spt_request(void *e, const VdSync *want);
void vd_spt_cancel(void *e);
bool vd_spt_trywait(const void *e);
void vd_spt_destroy(void *e);

/* vdec_image.c. */
/* nn::codec::VideoDecoderImagePreference, returned through x8. */
typedef struct {
    uint32_t magic;
    uint16_t w, h;
    uint32_t fmt, mode;
    uint8_t rest[48];
} VdPref;
_Static_assert(sizeof(VdPref) == 64, "what the SDK's MakeDecodeImagePreference writes");

uint32_t vd_pool_of(const void *type); /* its number from 1; 0: none of ours */
VdPref vd_pref(uint16_t w, uint16_t h, uint32_t fmt, uint32_t mode);
uint32_t vd_pool_size(uint64_t *size, uint64_t *align, const VdPref *p, uint32_t n);
uint32_t vd_pool_init(void *t, void *mem, uint64_t size, const VdPref *p, uint32_t n,
                      uint32_t mode);
void vd_pool_fin(void *t);
uint32_t vd_pool_alias(void);
uint32_t vd_pool_native(void);
uint32_t vd_read_nv12(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *luma, uint64_t luma_stride, uint64_t luma_size, void *chroma,
                      uint64_t chroma_stride, uint64_t chroma_size);
uint32_t vd_read_rgba(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *dst, uint64_t stride, uint64_t size);
uint32_t vd_read_bgra(const void *t, uint32_t i, uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                      void *dst, uint64_t stride, uint64_t size);
uint32_t vd_read_hdr(void);

/* vdec_vpx.c */
bool vd_worker_start(void);
