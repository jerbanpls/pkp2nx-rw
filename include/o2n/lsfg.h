/* SPDX-License-Identifier: GPL-3.0-or-later */
/*
 * Frame generation (frame_gen setting; src/runtime/nvn_lsfg.cpp), NVN
 * service thread.
 *
 * At the 30 fps present gate each shown game frame becomes two presents of
 * one refresh each: first a frame generated between the previous game frame
 * and this one, then this frame. The passes are lsfg-deko3d's
 * (third_party/lsfg-deko3d, GPL-3.0-or-later) over shaders prepared on the
 * PC from the user's own Lossless.dll (tools/lsfg/o2n-lsfg-prep) and copied
 * to O2N_LSFG_DIR; nothing of Lossless Scaling ships with PKP2NX.
 *
 * The work runs on a graphics queue of its own, fenced against the game's
 * queue like the present upscaler, so the game queue's state is untouched.
 */
#ifndef O2N_LSFG_H
#define O2N_LSFG_H

#include <stdbool.h>
#include <stdint.h>
#include <deko3d.h>

#ifdef __cplusplus
extern "C" {
#endif

#include <o2n/lsfg_status.h>
#define O2N_LSFG_DIR O2N_LSFG_CACHE_DIR
/* Images, code, descriptors and command memory together may not pass this. */
#define O2N_LSFG_BUDGET (48u * 1024u * 1024u)

/* Loads the cache and makes the session for a w x h output, once; with another
   size later on, its images are made anew, for which it waits until the game's
   queues are idle. False: frame generation is off for this run (the reason is
   logged once). */
bool o2n_lsfg_setup(DkDevice dev, uint32_t w, uint32_t h);
/* The image to put this game frame into (RGBA8, w x h; render target, 2D
   engine and load/store), before o2n_lsfg_run. NULL when not set up. */
const DkImage *o2n_lsfg_history(void);
/* After before: the passes; signals done. *gen: the generated frame
   (between the previous game frame and this one) or NULL while the history
   fills. False: an error, frame generation is now off (logged). */
bool o2n_lsfg_run(const DkFence *before, DkFence *done, const DkImage **gen);
/* Turns frame generation off for the rest of the run. */
void o2n_lsfg_off(void);
/* Writes a status change o2n_lsfg_run recorded (o2n/lsfg_status.h) to the
   game's log folder. Call after the guarded o2n_lsfg_run, never inside it. */
void o2n_lsfg_flush_status(void);

#ifdef __cplusplus
}
#endif

#endif
