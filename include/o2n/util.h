/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* Small helpers that need no C library, so that code on game threads may use
   them. */

#pragma once

#include <stdbool.h> /* bool */
#include <stddef.h>  /* size_t */
#include <stdint.h>

/* a: a power of two */
#define O2N_ALIGN_UP(x, a) ((x) + ((0 - (x)) & ((a) - 1)))
/* elements of an array (not of a pointer) */
#define O2N_ARRAY_SIZE(array) (sizeof(array) / sizeof *(array))

/* ---- memory ---- */

void o2n_memset(void *dst, int value, size_t n);
void o2n_memcpy(void *dst, const void *src, size_t n);
int o2n_memcmp(const void *a, const void *b, size_t n);

/* ---- strings ---- */

size_t o2n_strlen(const char *s);
size_t o2n_strnlen(const char *s, size_t max);
int o2n_strncmp(const char *a, const char *b, size_t n);
int o2n_strcmp(const char *a, const char *b);
/* copy and append that always terminate; the length wanted is returned */
size_t o2n_strlcpy(char *dst, const char *src, size_t dstsz);
size_t o2n_strlcat(char *dst, const char *src, size_t dstsz);
/* behind the spaces and tabs at s */
static inline const char *o2n_skip_blanks(const char *s)
{
    while (*s == ' ' || *s == '\t')
        ++s;
    return s;
}
/* 0 to 15, or 16 for a character that is no hexadecimal digit */
static inline unsigned o2n_hex_digit(char c)
{
    const unsigned digit = (unsigned char)c - (unsigned)'0', letter = ((unsigned char)c | 32u) - 'a';
    return digit < 10 ? digit : letter < 6 ? letter + 10 : 16;
}
/* "dir/name"; false when it does not fit */
bool o2n_path_join(char *dst, size_t dstsz, const char *dir, const char *name);

/* "192.0.2.10" and nothing else; false for anything that is no IPv4 address */
static inline bool o2n_parse_ipv4(const char *s, uint8_t out[4])
{
    for (int part = 0; s && part < 4; ++part) {
        unsigned value = 0;
        if (*s < '0' || *s > '9')
            return false;
        for (; *s >= '0' && *s <= '9'; ++s) {
            value = value * 10 + (unsigned)(*s - '0');
            if (value > 255)
                return false;
        }
        out[part] = (uint8_t)value;
        if (part == 3)
            return *s == '\0';
        if (*s++ != '.')
            return false;
    }
    return false;
}

/* ---- formatting ---- */

/* a printf subset */
int o2n_snprintf(char *dst, size_t dstsz, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));
int o2n_vsnprintf(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap);
/* The same for a message of the game: readable is asked before a %s is read, so that an argument
   that is no text does not end the game. */
typedef bool (*o2n_readable_fn)(uint64_t addr, uint64_t size);
int o2n_vsnprintf_checked(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap,
                          o2n_readable_fn readable);
/* For "return o2n_refuse(...)": the reason goes to err, if there is one, and the answer is -1. */
int o2n_refuse(char *err, size_t errsz, const char *fmt, ...)
    __attribute__((format(printf, 3, 4)));

/* ---- hashing ---- */

/* FNV-1a over n more bytes; the first h is O2N_FNV64_INIT */
#define O2N_FNV64_INIT UINT64_C(0xcbf29ce484222325)
uint64_t o2n_fnv64(uint64_t h, const void *p, size_t n);

/* ---- little-endian numbers at any address ---- */

#if __BYTE_ORDER__ != __ORDER_LITTLE_ENDIAN__
#error "these read and write in the processor's own byte order"
#endif

/* The builtin with a fixed size is one load or store, never a call. */
static inline uint32_t o2n_rd32(const void *p)
{
    uint32_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

static inline uint64_t o2n_rd64(const void *p)
{
    uint64_t v;
    __builtin_memcpy(&v, p, sizeof(v));
    return v;
}

static inline void o2n_wr32(void *p, uint32_t v)
{
    __builtin_memcpy(p, &v, sizeof(v));
}

static inline void o2n_wr64(void *p, uint64_t v)
{
    __builtin_memcpy(p, &v, sizeof(v));
}

/* ---- time ---- */

#ifdef __aarch64__
/* The console's clock, 19200000 ticks a second. */
static inline uint64_t o2n_system_tick(void)
{
    uint64_t t;
    __asm__ volatile("mrs %0, cntpct_el0" : "=r"(t));
    return t;
}
#endif
