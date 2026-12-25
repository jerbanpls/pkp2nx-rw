/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "o2n/log.h"
#include "o2n/movie_core.h"
#include "o2n/player.h"
#include "o2n/spin.h"
#include "vpx_player.h"

#define MV_MAX_DEC  4           /* decoders at once */
#define MV_INCAP    (4u << 20)  /* bytes of one input buffer */

/* The numbers the game's movie::Decoder has for these. */
enum { MV_CODEC_VP8 = 2, MV_CODEC_VP9 = 3 };
enum { MV_OUTPUT_RGBA = 3, MV_OUTPUT_NV12 = 4 };
enum { MV_INTO_TEXTURE = 2 }; /* the mode; any other is for the CPU */

/* What a game thread asks of the worker (O2nMovieDec.ask). */
enum {
    MV_REQ_FLUSH = 1, /* drop what is queued */
    MV_REQ_CLOSE,     /* and libvpx's decoder with it */
    MV_REQ_FREE       /* and all memory: the client is gone */
};

typedef struct {
    int w, h;
} MvSize;

typedef struct O2nMovieDec {
    O2nSpin lk;        /* for core, picture size, in[] and the key; see mv_enter */
    uint32_t key, gen; /* key: its place + 1, and gen above it; 0: not in use */

    /* All from here on is zero for a new decoder. First what the client said. */
    int codec, mode;
    struct {
        void **list;  /* where the client has its four events, */
        void *was[4]; /* and what was there when it told us */
    } events;

    /* The pictures' size: 0 until known. It is settled once the client was told
       it, for it makes its textures and buffers from that. */
    MvSize size;
    bool settled;

    /* Which buffer is whose, and their memory: `in` for packets, `pic` for the
       pictures (NV12). Who has a buffer may use its memory without the lock. */
    O2nMvCore core;
    uint8_t *in[O2N_MV_NIN];
    VpxRoom pic[O2N_MV_NOUT];
    O2nYuvColours colours; /* the worker's, from the latest picture */
    VpxAsk ask;

    /* Only for the thread of the client that fetches pictures. */
    VpxRoom rgba; /* one on its way to a texture */
    struct {
        uint64_t frames, convert, upload, upload_max; /* ns */
    } shown;
    struct {
        uint32_t pictures;
        uint64_t from; /* when the first of them was fetched, */
        int64_t pts;   /* and its time in the stream */
    } pace;

    /* For the log. */
    VpxTally decoded;   /* the worker's */
    uint32_t calls[20]; /* by CALL_* */
    uint32_t told;      /* see vpx_first */
} O2nMovieDec;

/* What the hooks use of the SDK, and the class's table: found by movie.c's list. */
enum {
    SDK_vtable, SDK_signal_event, SDK_create_thread, SDK_start_thread, SDK_set_thread_name,
    SDK_buf_set_data, SDK_buf_set_range, SDK_buf_data, SDK_buf_capacity, SDK_buf_nvn_sync,
    SDK_md_set_i32, SDK_md_set_rect, SDK_md_find_i32, SDK_COUNT
};

/* The player. */
extern struct O2nMovieState {
    uint64_t sdk[SDK_COUNT];
    O2nMovieDec dec[MV_MAX_DEC];
    VpxWorker worker;
} g_o2n_movie; /* movie.c */

/* The bookkeeping of a decoder, to be left again soon: no log line and no
   system call before that. */
static inline O2nMvCore *mv_enter(O2nMovieDec *d) {
    o2n_spin_lock(&d->lk);
    return &d->core;
}

/* True: what was done gave the worker something to do, so ring for it. */
static inline bool mv_leave(O2nMovieDec *d) {
    const bool kick = d->core.kick;
    d->core.kick = false;
    o2n_spin_unlock(&d->lk);
    return kick;
}

/* The client's events for this news are raised at `due` (vpx_now). */
void o2n_movie_tell(O2nMovieDec *d, O2nMvNews news, uint64_t due);
/* Memory of the GPU for at least `need` bytes; what was there is lost. False:
   there is none, and the room is empty. */
bool o2n_movie_room(VpxRoom *r, size_t need);
bool o2n_movie_start(void); /* movie_vpx.c: the worker */

/* Until the size is known: 1920 x 1080. */
static inline MvSize mv_size(const O2nMovieDec *d) {
    return (MvSize){d->size.w > 0 ? d->size.w : 1920, d->size.h > 0 ? d->size.h : 1080};
}

/* --- for the log ----------------------------------------------------------- */

static inline uint32_t mv_index(const O2nMovieDec *d) {
    return (uint32_t)(d - g_o2n_movie.dec);
}

#define MV_LOG(level, d, text, ...) \
    o2n_log(level, "movie: decoder %u: " text, mv_index(d), ##__VA_ARGS__)
#define MV_INFO(...) MV_LOG(O2N_LOG_INFO, __VA_ARGS__)
#define MV_ERR(...)  MV_LOG(O2N_LOG_ERROR, __VA_ARGS__)

/* What a decoder says once, see vpx_first. */
enum {
    MV_TOLD_REFUSED = VPX_TOLD_OWN,
    MV_TOLD_NO_TEXTURE,
    MV_TOLD_FORMAT,
    MV_TOLD_NO_RGBA,
    MV_TOLD_WRITE,
    MV_TOLD_SYNC,
    MV_TOLD_SMALL,
    MV_TOLD_QUEUE_FULL,
    MV_TOLD_NO_EVENT /* one for each event: the last */
};

static inline bool mv_first(O2nMovieDec *d, unsigned what) {
    return vpx_first(&d->told, what);
}
