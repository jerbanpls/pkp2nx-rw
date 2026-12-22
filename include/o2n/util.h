/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Small helpers that need no C library, so that code on game threads may use
   them. */

#pragma once

#include <stdbool.h> /* bool */
#include <stddef.h>  /* size_t */
#include <stdint.h>

/* a: a power of two */
#define O2N_ALIGN_DOWN(x, a) ((x) & ~((uint64_t)(a) - 1))
#define O2N_ALIGN_UP(x, a)   (((x) + ((a) - 1)) & ~((uint64_t)(a) - 1))
/* elements of an array (not of a pointer) */
#define O2N_ARRAY_SIZE(a)    (sizeof(a) / sizeof((a)[0]))

/* ---- memory ---- */

void o2n_memset(void *dst, int value, size_t n);
void o2n_memcpy(void *dst, const void *src, size_t n); /* no overlap */
int o2n_memcmp(const void *a, const void *b, size_t n);

/* ---- strings ---- */

size_t o2n_strlen(const char *s);
size_t o2n_strnlen(const char *s, size_t max); /* stops at max */
int o2n_strncmp(const char *a, const char *b, size_t n);
int o2n_strcmp(const char *a, const char *b);
/* copy and append that always terminate; the length wanted is returned */
size_t o2n_strlcpy(char *dst, const char *src, size_t dstsz);
size_t o2n_strlcat(char *dst, const char *src, size_t dstsz);
/* "dir/name"; false when it does not fit */
bool o2n_path_join(char *dst, size_t dstsz, const char *dir, const char *name);

/* ---- formatting ---- */

/* a printf subset */
int o2n_snprintf(char *dst, size_t dstsz, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int o2n_vsnprintf(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap);

/* ---- little-endian numbers at any address ---- */

static inline uint32_t o2n_rd32(const void *p)
{
    const uint8_t *in = (const uint8_t *)p;
    uint32_t low = (uint32_t)in[0] | ((uint32_t)in[1] << 8);
    uint32_t high = ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
    return low | high;
}

static inline uint64_t o2n_rd64(const void *p)
{
    const uint8_t *in = (const uint8_t *)p;
    const uint64_t high = o2n_rd32(in + 4);
    return high << 32 | o2n_rd32(in);
}

static inline void o2n_wr32(void *p, uint32_t v)
{
    uint8_t *out = (uint8_t *)p;
    for (unsigned k = 0; k < 4; k++)
        out[k] = (uint8_t)(v >> (8 * k));
}

static inline void o2n_wr64(void *p, uint64_t v)
{
    uint8_t *out = (uint8_t *)p;
    o2n_wr32(out, (uint32_t)v);
    o2n_wr32(out + 4, (uint32_t)(v >> 32));
}
