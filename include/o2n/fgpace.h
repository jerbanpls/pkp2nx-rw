/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */
/*
 * When the pictures of frame generation (o2n/lsfg.h) reach the screen, counted
 * in screen refreshes. No console calls here; the times come from
 * src/runtime/nvn_fgpace.c. All times are nanoseconds of the CPU's clock.
 *
 * Two ways, which check each other:
 *  - worked out: the display takes the pictures in order, each at the first
 *    refresh after its present and the GPU's end of it, one a refresh;
 *  - told: the display queue's own history has a time for each picture.
 */
#ifndef O2N_FGPACE_H
#define O2N_FGPACE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define O2N_FGP_TICKS 128u  /* refreshes remembered, about 2 s */
#define O2N_FGP_PICS 32u    /* pictures remembered */
#define O2N_FGP_HISTORY 8u  /* pictures in a reply of the display queue */

/* The refreshes, written by the thread that waits for them. */
typedef struct {
    uint64_t at[O2N_FGP_TICKS];
    uint64_t n;         /* refreshes so far; the newest is n - 1 */
    uint64_t period;    /* measured, 0: not yet */
    uint64_t filled;    /* refreshes nobody was woken for, put in between */
    uint64_t restarts;  /* pauses, after which the count begins anew */
} O2nFgpTicks;

typedef struct {
    bool generated;
    bool first;         /* no picture right before it: nothing to compare with */
    uint64_t asked;     /* the game's present began */
    uint64_t drawn;     /* the GPU finished the game's frame behind it, 0: not noted */
    uint64_t queued;    /* handed to the display */
    uint64_t done;      /* the GPU finished it, 0: not known yet */
    uint64_t told;      /* the display queue's time for it, 0: none */
    uint64_t land;      /* the refresh it was shown at (worked out), 0: not yet */
} O2nFgpPic;

/* Where the time from the game's present to its picture's refresh goes, as sums
   over n pictures. */
typedef struct {
    uint32_t n;
    int64_t frame;      /* to the GPU's end of the game's frame */
    int64_t made;       /* to the end of the first picture made of it: passes, copies and
                           the GPU's wait for the image to copy into */
    int64_t second;     /* with a generated picture: to the end of the game's own */
    int64_t refresh;    /* to the next refresh */
    int64_t order;      /* further refreshes, behind other pictures */
    uint32_t spare[4];  /* the frame's first picture could have come so many refreshes
                           earlier, had the display been free: 0, 1, 2, 3 or more */
} O2nFgpSplit;

/* The same by the display queue's own times. */
typedef struct {
    uint32_t n;
    int64_t delay;      /* from the game's present to its picture's time */
    int64_t wait;       /* from the GPU's end of the frame's first picture to that one's time */
    int64_t turn;       /* from there to the game's picture's time; one refresh is meant */
    uint32_t spare[4];  /* as in O2nFgpSplit; a time before it could be done counts as 0 */
} O2nFgpToldSplit;

/* Counts of one way over a window. Pairs: a generated picture and the game's
   after it, whose time on the screen ends with the next picture. */
typedef struct {
    uint32_t pairs;
    uint32_t even;         /* both for one refresh */
    uint32_t gen_unseen;   /* the game's picture has the same refresh as the generated one,
                              which nobody saw then; only told times can say so */
    uint32_t real_unseen;  /* the next picture has the game's one's refresh */
    uint32_t gen_long;     /* generated picture for 2 refreshes or more */
    uint32_t real_two;     /* game's picture for 2 */
    uint32_t real_more;    /* game's picture for 3 or more */
    uint32_t alone;        /* game's pictures without a generated one before */
    uint32_t alone_two;    /* of those: 2 refreshes after the game's picture before */
    uint32_t alone_late;   /* more than 2 */
} O2nFgpCounts;

typedef struct {
    O2nFgpCounts worked, told;
    uint32_t agree, differ;      /* pictures both ways know: same number of refreshes or not */
    uint32_t lost;               /* pictures whose refresh stayed unknown */
    uint32_t untold;             /* pictures the display queue's history had no time for */
    uint32_t off_grid;           /* told times 2 ms or more off a whole number of refreshes */
    uint32_t queue_at[2][4];     /* present in which quarter of the refresh; [1] generated */
    uint32_t ready_at[2][4];     /* the GPU's end, the same */
    uint64_t delay_ns, delay_n;  /* game's present to its picture's refresh */
    int64_t gpu_least;           /* least GPU end minus begin of the present: below 0,
                                    the two clocks do not agree */
    uint32_t gpu_n;
    O2nFgpSplit split[2];        /* game's pictures: [1] behind a generated one */
    O2nFgpToldSplit told_split[2];
    uint32_t told_n, told_early; /* pictures with a told time; of those, before the GPU's end */
    int64_t told_least;          /* least told time minus the GPU's end */
    int64_t phase, phase_least, phase_most; /* told time after its refresh: sum, bounds */
    uint32_t against[4];         /* told refresh against the worked-out one: 2 or more
                                    earlier, 1 earlier, the same, later */
    uint32_t image_n, image_early; /* pictures whose image another one had before; done before
                                    that one had left the screen as worked out, which cannot be */
} O2nFgpWindow;

typedef struct {
    O2nFgpPic pic[O2N_FGP_PICS];
    uint64_t made;      /* pictures so far; the newest is made - 1 */
    uint64_t landed;    /* worked out up to here */
    uint64_t counted[2];/* counted up to here: worked out, told */
    uint64_t least[2];  /* from the game's frame to its first picture at best; [1] generated */
    uint32_t images;    /* of the swapchain, 0: not told */
    O2nFgpWindow w;
} O2nFgpace;

/* The display queue's history: one picture. */
typedef struct {
    uint64_t frame;
    int64_t queued, shown;
    uint32_t state;
} O2nFgpHistory;

void o2n_fgp_tick(O2nFgpTicks *t, uint64_t now);
/* The next picture comes after a break: what was on the screen before is not
   one of these. */
void o2n_fgp_break(O2nFgpace *p);
O2nFgpPic *o2n_fgp_begin(O2nFgpace *p, bool generated, uint64_t asked);
/* The picture with this number, NULL once it is forgotten. */
O2nFgpPic *o2n_fgp_pic(O2nFgpace *p, uint64_t number);
/* Works out and counts what can be known by now. */
void o2n_fgp_settle(O2nFgpace *p, const O2nFgpTicks *t);
/* Reads a reply's words; false: not a history as it is known. Newest first. */
bool o2n_fgp_history_read(const void *reply, size_t bytes, O2nFgpHistory out[O2N_FGP_HISTORY],
                          uint32_t *count);
/* Gives the pictures their told times. False: none of them fits. */
bool o2n_fgp_history_take(O2nFgpace *p, const O2nFgpHistory *h, uint32_t count);

#endif
