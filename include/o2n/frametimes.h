#pragma once

/*
 * Frame-time histogram for the 1% and 0.1% lows of the frame pacing report
 * (nvn_dk.c) and the game's last-summary.txt. Fixed bins of 0.25 ms up to
 * 250 ms plus one overflow bin; adding a frame is a divide by a constant, a
 * compare and one increment, with no allocation and no lock. Plain C, so
 * tests/test_frametimes.c builds it on the host.
 *
 * A low is the frame rate at a percentile frame time: the frame time that
 * the slowest 1% (or 0.1%) of the frames reach, as 1000 / that time. The
 * time is the nearest rank (the ceil(n * 99%)-th shortest frame) read as
 * the upper edge of its bin, so a low is never better than the real one
 * by more than one bin. Frames of 250 ms or more share the overflow bin,
 * read as exactly 250 ms (a low of 4.0 fps is then "at most 4.0").
 */

#include <stdint.h>
#include <stdio.h>

#define O2N_FT_BIN_NS 250000ull /* 0.25 ms */
#define O2N_FT_BINS 1000u       /* 0 to 250 ms; bin[O2N_FT_BINS] is the overflow */

typedef struct {
    uint32_t bin[O2N_FT_BINS + 1];
    uint64_t n;
} O2nFrameHist;

static inline void o2n_ft_add(O2nFrameHist *h, uint64_t ns)
{
    uint64_t i = ns / O2N_FT_BIN_NS;
    h->bin[i < O2N_FT_BINS ? i : O2N_FT_BINS]++;
    h->n++;
}

/* The frame time, in microseconds, that the slowest `permille` thousandths
   of the frames reach (10: 1% low, 1: 0.1% low); 0 when there are no frames. */
static inline uint32_t o2n_ft_low_us(const O2nFrameHist *h, uint32_t permille)
{
    if (!h->n || permille == 0 || permille > 1000) {
        return 0;
    }
    uint64_t rank = (h->n * (1000u - permille) + 999u) / 1000u;
    if (rank == 0) {
        rank = 1;
    }
    uint64_t seen = 0;
    for (uint32_t i = 0; i <= O2N_FT_BINS; i++) {
        seen += h->bin[i];
        if (seen >= rank) {
            return i >= O2N_FT_BINS ? O2N_FT_BINS * (uint32_t)(O2N_FT_BIN_NS / 1000u)
                                    : (i + 1u) * (uint32_t)(O2N_FT_BIN_NS / 1000u);
        }
    }
    return 0; /* not reached */
}

/* The same as frames a second times 10 (298 is 29.8 fps); 0: no frames. */
static inline uint32_t o2n_ft_low_fps10(const O2nFrameHist *h, uint32_t permille)
{
    uint32_t us = o2n_ft_low_us(h, permille);
    return us ? 10000000u / us : 0;
}

/* "1% low 29.8 fps, 0.1% low 29.5 fps" (or "n/a" with no frames). */
static inline int o2n_ft_text(const O2nFrameHist *h, char *out, size_t outsz)
{
    uint32_t a = o2n_ft_low_fps10(h, 10), b = o2n_ft_low_fps10(h, 1);
    if (!a || !b) {
        return snprintf(out, outsz, "1%% low n/a, 0.1%% low n/a");
    }
    return snprintf(out, outsz, "1%% low %u.%u fps, 0.1%% low %u.%u fps", a / 10, a % 10, b / 10,
                    b % 10);
}
