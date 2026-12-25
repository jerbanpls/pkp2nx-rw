/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "o2n/spin.h"
#include "o2n/player.h"
#include "o2n/vdec_core.h"
#include "vpx_player.h"

#define VD_MAX_DEC 8 /* decoders at once */
/* Pictures of all decoders. One can use 37: a buffer each, those that wait, and
   one in work. So there is room for a second one that has fewer buffers. */
#define VD_FRAMES 48

#define VD_MAGIC 0x4456324Fu /* "O2VD" */

enum {
    VD_VP8 = 0,
    VD_VP9 = 1,
    VD_H264 = 2,
    VD_AV1 = 3
};

/* What we keep at the start of an object of the game that the SDK would fill, a
   DecoderType or an image pool: with the magic and a key it is one of ours. */
typedef struct {
    uint32_t magic, key;
} VdMark;

/* nn::codec's DecoderType: all of it that we use. The game is given the event. */
typedef struct {
    VdMark mark; /* key: VdDec.key */
    uint8_t event[0x30];
} VdType;
_Static_assert(sizeof(VdType) == 0x38, "the SDK's event is at 8, and what follows it is not ours");

/* A decoded picture, NV12. Its memory stays for the next one when nobody needs
   the picture any more, and only then the worker writes to it or frees it. */
typedef struct VdFrame {
    uint32_t users; /* the queue or buffer it is in, and who copies it out now */
    VpxRoom room;
    uint16_t w, h;
    O2nYuvColours colours;
} VdFrame;

/* A request of a game thread to the worker (VdDec.ask). */
enum { VD_REQ_GROW = 1, VD_REQ_FREE };

/* One decoder; in use while key is not 0. */
typedef struct VdDec {
    uint32_t key;  /* its place + 1, and uses above it */
    uint32_t uses; /* of the place: an old type or sync handle does not fit */
    bool quit;     /* is being finalized: found by nobody */
    int codec;     /* VD_VP8 ... */
    uint16_t w, h;
    O2nVdCore core;
    VpxRoom packet[O2N_VD_HOLD]; /* by the core's place */

    void *event;   /* the game's "submission ready", */
    int ev_left;   /* and what the notifier has to do with it (O2N_VD_EV_*) */

    VpxAsk ask;
    struct {       /* what belongs to VD_REQ_GROW: */
        uint32_t place;
        uint64_t size;
    } grow;
    bool done;     /* the answer */

    /* For the log; all but the last are the worker's. */
    VpxTally decoded;
    uint64_t no_picture; /* packets that gave none */
    uint32_t told;       /* see vpx_first */
    uint32_t props_early; /* times a picture's properties were asked for before it came */
} VdDec;

/* The SDK's functions that are called here, all in nn::os. */
enum {
    VD_SDK_create_system_event, VD_SDK_signal_system_event, VD_SDK_clear_system_event,
    VD_SDK_destroy_system_event, VD_SDK_holder_system_event, VD_SDK_trywait_system_event,
    VD_SDK_create_thread, VD_SDK_start_thread, VD_SDK_set_thread_name, VD_SDK_COUNT
};

/* The player. The lock covers all of it but the bytes of packets and pictures. */
extern struct VdState {
    uint64_t sdk[VD_SDK_COUNT]; /* by VD_SDK_*, found by vdec.c's list */
    O2nSpin lk;
    VdDec dec[VD_MAX_DEC];
    VdFrame frame[VD_FRAMES];
    VpxWorker worker;
    VpxBell notifier; /* events of the worker's wait for it */
    uint32_t reads, reads_black; /* pictures copied out */
} g_vd; /* vdec.c */

extern const char *const g_vd_codec[]; /* the names, by VD_VP8 ... */

/* A decoder's number in the log. */
static inline uint32_t vd_number(const VdDec *d)
{
    return (uint32_t)(d - g_vd.dec) + 1;
}

/* Nothing is logged and no system call made between these two. */
static inline void vd_hold(void)
{
    o2n_spin_lock(&g_vd.lk);
}

static inline void vd_leave(void)
{
    o2n_spin_unlock(&g_vd.lk);
}

/* nn::gs::NativeSyncHandle, passed by value in two registers. */
typedef struct {
    uint32_t magic, key;  /* the decoder's */
    O2nVdTicket ticket;
} VdSync;
#define VD_SYNC_MAGIC 0x5356324Fu /* "O2VS" */

/* Logged once a boot. */
enum {
    VD_ONCE_UNSUPPORTED, VD_ONCE_ENCRYPTED, VD_ONCE_FOREIGN_SYNC, VD_ONCE_HDR,
    VD_ONCE_NATIVE, VD_ONCE_ALIAS, VD_ONCE_REGION, VD_ONCE_RGBA_REGION,
    VD_ONCE_SPT_FULL, VD_ONCE_SPT_FOREIGN, VD_ONCE_PREF, VD_ONCE_FIFO,
    VD_ONCE_NO_WORKER,
};
bool vd_once(int kind); /* true the first time */
/* The answer to a call that is not served; the first one's text is logged. */
uint32_t vd_refuse(int kind, const char *text);

/* vdec.c: the decoder of an SDK DecoderType, between vd_hold and vd_leave from
   here on; NULL, and nothing held: the type is none of ours, or its decoder is
   finalized. */
VdDec *vd_enter(const VdType *type);
/* Does what a step of the core led to; the last two as for the events below. */
bool vd_apply(VdDec *d, const O2nVdOutcome *o, bool sdk);

/* vdec_vpx.c: the worker. */
bool vd_worker_start(void);

/* vdec_event.c. Those with "sdk": true on a thread that nn::os knows, which
   then sets the event itself; or else the notifier has to, and they return
   true: ring for it after vd_leave. All but the first two are called between
   vd_hold and vd_leave. */
bool vd_events_up(void);
bool vd_event_make(void *ev, const char *what);
void vd_event_set(void *ev, int what);
bool vd_event_dec(VdDec *d, int ev, bool sdk);
bool vd_event_filled(const VdDec *d, uint32_t buffer, bool sdk);
void vd_event_dec_gone(const VdDec *d);
void vd_event_buffer_gone(const VdDec *d, uint32_t buffer);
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

uint32_t vd_pool_of(const void *type); /* its number from 1; 0: none of ours. In vd_hold */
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
