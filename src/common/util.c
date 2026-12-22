// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/util.h>
#include <o2n/spin.h>
#include <limits.h>
#include <stdarg.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

void o2n_spin_yield(void)
{
#ifdef __SWITCH__
    svcSleepThread(-2);
#endif
}

void o2n_memcpy(void *dst, const void *src, size_t n)
{
    /* Not the C library's: game threads come here from places where every
       SIMD register still holds the game's values, and its memset uses them.
       Word moves, aligned or not, are fine on the memory the runtime copies. */
    unsigned char *to = dst;
    const unsigned char *from = src;
    if (n < 8) {
        while (n--) *to++ = *from++;
        return;
    }
    size_t at = 0;
    for (; n - at >= 32; at += 32) {
        uint64_t w[4];
        __builtin_memcpy(w, from + at, sizeof w);
        __builtin_memcpy(to + at, w, sizeof w);
    }
    for (; n - at >= 8; at += 8) {
        uint64_t w;
        __builtin_memcpy(&w, from + at, sizeof w);
        __builtin_memcpy(to + at, &w, sizeof w);
    }
    for (; at < n; ++at) to[at] = from[at];
}

void o2n_memset(void *dst, int value, size_t n)
{
    unsigned char *to = dst;
    while (n && (uintptr_t)to % 8) {
        *to++ = (unsigned char)value;
        --n;
    }
    uint64_t word = (unsigned char)value * UINT64_C(0x0101010101010101);
    for (; n >= 8; n -= 8, to += 8) __builtin_memcpy(to, &word, sizeof word);
    while (n--) *to++ = (unsigned char)value;
}

int o2n_memcmp(const void *a, const void *b, size_t n)
{
    const unsigned char *x = a, *y = b;
    for (size_t i = 0; i < n; ++i)
        if (x[i] != y[i]) return x[i] - y[i];
    return 0;
}

size_t o2n_strlen(const char *s)
{
    const char *end = s;
    while (*end) ++end;
    return (size_t)(end - s);
}

size_t o2n_strnlen(const char *s, size_t max)
{
    size_t used = 0;
    while (used < max && s[used]) ++used;
    return used;
}

int o2n_strncmp(const char *a, const char *b, size_t n)
{
    for (size_t i = 0; i < n; ++i) {
        int delta = (unsigned char)a[i] - (unsigned char)b[i];
        if (delta || !a[i]) return delta;
    }
    return 0;
}

int o2n_strcmp(const char *a, const char *b)
{
    return o2n_strncmp(a, b, SIZE_MAX);
}

size_t o2n_strlcpy(char *dst, const char *src, size_t dstsz)
{
    size_t length = o2n_strlen(src);
    if (dstsz) {
        size_t fit = length < dstsz ? length : dstsz - 1;
        o2n_memcpy(dst, src, fit);
        dst[fit] = 0;
    }
    return length;
}

size_t o2n_strlcat(char *dst, const char *src, size_t dstsz)
{
    size_t prefix = o2n_strnlen(dst, dstsz);
    if (prefix == dstsz) return prefix + o2n_strlen(src);
    return prefix + o2n_strlcpy(dst + prefix, src, dstsz - prefix);
}

bool o2n_path_join(char *dst, size_t dstsz, const char *dir, const char *name)
{
    size_t left = o2n_strlen(dir);
    while (left > 1 && dir[left-1] == '/') --left;
    while (*name == '/') ++name;
    size_t right = o2n_strlen(name);
    if (dstsz <= left || dstsz - left <= right + 1) return false;
    if (dst != dir) o2n_memcpy(dst, dir, left);
    dst[left] = '/';
    o2n_memcpy(dst + left + 1, name, right + 1);
    return true;
}

/* Count all requested bytes even once the output buffer is full. */
typedef struct {
    char *next;
    size_t room, total;
} Output;

static inline void emit(Output *o, const char *text, char fill, size_t amount)
{
    size_t fit = amount < o->room ? amount : o->room;
    if (fit) {
        if (text) o2n_memcpy(o->next, text, fit);
        else o2n_memset(o->next, fill, fit);
        o->next += fit;
        o->room -= fit;
    }
    o->total += amount;
}

static unsigned decimal(const char **cursor)
{
    unsigned value = 0;
    while (**cursor >= '0' && **cursor <= '9') {
        unsigned digit = *(*cursor)++ - '0';
        value = value > (INT_MAX - digit) / 10 ? INT_MAX : 10 * value + digit;
    }
    return value;
}

int o2n_vsnprintf(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap)
{
    Output out = {dst, dstsz ? dstsz - 1 : 0, 0};
    while (*fmt) {
        if (*fmt != '%') {
            const char *start = fmt;
            do ++fmt; while (*fmt && *fmt != '%');
            emit(&out, start, 0, fmt - start);
            continue;
        }
        ++fmt;
        bool left = false, zero = false;
        bool plus = false;
        for (;; ++fmt) {
            if (*fmt == '-') left = true;
            else if (*fmt == '0') zero = true;
            else if (*fmt == '+') plus = true;
            else break;
        }
        unsigned width;
        if (*fmt == '*') {
            int given = va_arg(ap, int);
            ++fmt;
            if (given < 0) left = true;
            width = given < 0 ? 0u - (unsigned)given : (unsigned)given;
        } else width = decimal(&fmt);
        int precision = -1;
        if (*fmt == '.') {
            ++fmt;
            if (*fmt == '*') {
                ++fmt;
                precision = va_arg(ap, int);
            } else precision = (int)decimal(&fmt);
        }
        enum { NORMAL, LONG, WIDE, SIZE } kind = NORMAL;
        if (*fmt == 'l') {
            ++fmt;
            kind = LONG;
            if (*fmt == 'l') { ++fmt; kind = WIDE; }
        } else if (*fmt == 'z') { ++fmt; kind = SIZE; }

        char code = *fmt;
        if (code) ++fmt;
        char scratch[32], *end = scratch + sizeof scratch;
        const char *text = scratch, *prefix = "";
        size_t length = 1, lead = 0;
        if (code == 's') {
            text = va_arg(ap, const char *);
            if (!text) text = "(null)";
            length = precision < 0 ? o2n_strlen(text) : o2n_strnlen(text, precision);
            zero = false;
        } else if (code == 'c') {
            scratch[0] = (char)va_arg(ap, int);
            zero = false;
        } else if (code == '%' || !code) {
            scratch[0] = '%';
        } else if (code == 'i' || code == 'd' || code == 'u' ||
                   code == 'p' || code == 'x' || code == 'X') {
            uint64_t value;
            if (code == 'p') {
                value = (uintptr_t)va_arg(ap, void *);
                prefix = "0x";
                lead = 2;
            } else if (code == 'd' || code == 'i') {
                int64_t signed_value;
                switch (kind) {
                case SIZE: signed_value = va_arg(ap, ptrdiff_t); break;
                case LONG: signed_value = va_arg(ap, long); break;
                case WIDE: signed_value = va_arg(ap, long long); break;
                default: signed_value = va_arg(ap, int);
                }
                value = (uint64_t)signed_value;
                if (signed_value < 0) {
                    value = 0 - value;
                    prefix = "-";
                    lead = 1;
                } else if (plus) {
                    prefix = "+";
                    lead = 1;
                }
            } else {
                switch (kind) {
                case SIZE: value = va_arg(ap, size_t); break;
                case LONG: value = va_arg(ap, unsigned long); break;
                case WIDE: value = va_arg(ap, unsigned long long); break;
                default: value = va_arg(ap, unsigned);
                }
            }
            char *digits = end;
            if (code == 'x' || code == 'X' || code == 'p') {
                const char *alphabet = code == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
                do {
                    *--digits = alphabet[value & 15];
                    value >>= 4;
                } while (value);
            } else {
                do {
                    *--digits = '0' + value % 10;
                    value /= 10;
                } while (value);
            }
            text = digits;
            length = end - digits;
        } else {
            scratch[0] = '%';
            scratch[1] = code;
            length = 2;
        }
        size_t pad = width > length + lead ? width - length - lead : 0;
        if (pad && !left && !zero) emit(&out, NULL, ' ', pad);
        if (lead) emit(&out, prefix, 0, lead);
        if (pad && !left && zero) emit(&out, NULL, '0', pad);
        emit(&out, text, 0, length);
        if (pad && left) emit(&out, NULL, ' ', pad);
    }
    if (dstsz) *out.next = 0;
    return (int)out.total;
}

int o2n_snprintf(char *dst, size_t dstsz, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    int written = o2n_vsnprintf(dst, dstsz, fmt, args);
    va_end(args);
    return written;
}
