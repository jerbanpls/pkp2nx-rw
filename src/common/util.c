// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/util.h>
#include <o2n/spin.h>
#include <limits.h>
#include <stdarg.h>
#ifdef __SWITCH__
#include <switch.h>
#endif

/* For o2n_spin_lock: -2 lets a thread on any core have this one. Nothing on the PC. */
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

uint64_t o2n_fnv64(uint64_t h, const void *p, size_t n)
{
    const unsigned char *bytes = p;
    for (size_t i = 0; i < n; ++i)
        h = (h ^ bytes[i]) * UINT64_C(1099511628211);
    return h;
}

/* --- formatted text ------------------------------------------------------- */

/* One run: the format and the arguments that are still to be read, and where the
   text goes. */
struct format_run {
    const char *fmt;
    va_list args;
    char *to;
    size_t room;   /* bytes that still fit, not counting the end mark */
    size_t wanted; /* the whole text's length, with what did not fit */
    o2n_readable_fn readable; /* asked before a text is read; NULL: all can be */
};

/* What stands between the % and the letter. */
struct format_spec {
    bool left, zero, plus, space, prefixed;
    enum { NORMAL, LONG, WIDE, SIZE, SHORT, BYTE } size;
    unsigned width;
    int precision; /* below 0: none */
};

static size_t claim(struct format_run *run, size_t amount)
{
    const size_t fit = amount < run->room ? amount : run->room;
    run->wanted += amount;
    run->room -= fit;
    return fit;
}

static void put_text(struct format_run *run, const char *text, size_t length)
{
    const size_t fit = claim(run, length);
    o2n_memcpy(run->to, text, fit);
    run->to += fit;
}

static void put_fill(struct format_run *run, char fill, size_t amount)
{
    for (size_t fit = claim(run, amount); fit; --fit) *run->to++ = fill;
}

/* A width or a precision: digits, or a star for the next argument. */
static int read_amount(struct format_run *run)
{
    if (*run->fmt == '*') {
        ++run->fmt;
        return va_arg(run->args, int);
    }
    int amount = 0;
    for (; *run->fmt >= '0' && *run->fmt <= '9'; ++run->fmt) {
        const int digit = *run->fmt - '0';
        amount = amount > (INT_MAX - digit) / 10 ? INT_MAX : 10 * amount + digit;
    }
    return amount;
}

static struct format_spec read_spec(struct format_run *run)
{
    struct format_spec spec = {.precision = -1};
    for (;; ++run->fmt) {
        if (*run->fmt == '-') spec.left = true;
        else if (*run->fmt == '0') spec.zero = true;
        else if (*run->fmt == '+') spec.plus = true;
        else if (*run->fmt == ' ') spec.space = true;
        else if (*run->fmt == '#') spec.prefixed = true;
        else break;
    }
    const int width = read_amount(run);
    spec.width = width < 0 ? 0u - (unsigned)width : (unsigned)width;
    spec.left |= width < 0;
    if (*run->fmt == '.') {
        ++run->fmt;
        spec.precision = read_amount(run);
    }
    if (*run->fmt == 'z' || *run->fmt == 'j' || *run->fmt == 't') { /* all 64 bits here */
        ++run->fmt;
        spec.size = SIZE;
    } else if (*run->fmt == 'h') {
        spec.size = *++run->fmt == 'h' ? BYTE : SHORT;
        if (spec.size == BYTE) ++run->fmt;
    }
    for (; *run->fmt == 'l' && spec.size < WIDE; ++run->fmt) ++spec.size;
    return spec;
}

static int64_t read_signed(struct format_run *run, int size)
{
    switch (size) {
    case SIZE: return va_arg(run->args, ptrdiff_t);
    case WIDE: return va_arg(run->args, long long);
    case LONG: return va_arg(run->args, long);
    case SHORT: return (short)va_arg(run->args, int);
    case BYTE: return (signed char)va_arg(run->args, int);
    default: return va_arg(run->args, int);
    }
}

static uint64_t read_unsigned(struct format_run *run, int size)
{
    switch (size) {
    case SIZE: return va_arg(run->args, size_t);
    case WIDE: return va_arg(run->args, unsigned long long);
    case LONG: return va_arg(run->args, unsigned long);
    case SHORT: return (unsigned short)va_arg(run->args, unsigned);
    case BYTE: return (unsigned char)va_arg(run->args, unsigned);
    default: return va_arg(run->args, unsigned);
    }
}

/* Writes the digits so that they stop at end; the first one's place. */
static char *digits_before(char *end, uint64_t value, char letter)
{
    const char *const alphabet = letter == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    const bool hexadecimal = letter == 'X' || letter == 'x' || letter == 'p';
    do {
        *--end = alphabet[hexadecimal ? value & 15 : value % 10];
        value = hexadecimal ? value >> 4 : value / 10;
    } while (value);
    return end;
}

/* Prefix and text, filled up to the width. Zeros go between the two. */
static void put_field(struct format_run *run, const struct format_spec *spec, const char *prefix,
                      const char *text, size_t length)
{
    const size_t lead = o2n_strlen(prefix);
    const size_t pad = spec->width > length + lead ? spec->width - length - lead : 0;
    if (!spec->left && !spec->zero) put_fill(run, ' ', pad);
    put_text(run, prefix, lead);
    if (!spec->left && spec->zero) put_fill(run, '0', pad);
    put_text(run, text, length);
    if (spec->left) put_fill(run, ' ', pad);
}

/* The text's length, most bytes at most. It ends where nothing can be read. */
static size_t text_length(const struct format_run *run, const char *text, size_t most)
{
    size_t length = 0;
    for (; length < most; ++length) {
        const uintptr_t at = (uintptr_t)text + length;
        if (run->readable && (!length || !(at & 0xfff)) && !run->readable(at, 1)) break;
        if (!text[length]) break;
    }
    return length;
}

/* From behind a % to behind its letter. */
static void put_conversion(struct format_run *run)
{
    struct format_spec spec = read_spec(run);
    const char letter = *run->fmt;
    if (letter) ++run->fmt;
    char scratch[24]; /* 2^64 has 20 digits */
    char *const end = scratch + sizeof scratch;
    const char *text = scratch, *prefix = "";
    size_t length = 1;
    uint64_t value;
    switch (letter) {
    case 's':
        text = va_arg(run->args, const char *);
        if (!text) text = "(null)";
        else if (run->readable && !run->readable((uintptr_t)text, 1)) text = "(unreadable)";
        length = text_length(run, text, spec.precision < 0 ? SIZE_MAX : (size_t)spec.precision);
        spec.zero = false;
        break;
    case 'c':
        scratch[0] = (char)va_arg(run->args, int);
        spec.zero = false;
        break;
    case 'd':
    case 'i': {
        const int64_t number = read_signed(run, spec.size);
        prefix = number < 0 ? "-" : spec.plus ? "+" : spec.space ? " " : "";
        value = number < 0 ? 0 - (uint64_t)number : (uint64_t)number;
        goto digits;
    }
    case 'p':
        value = (uintptr_t)va_arg(run->args, void *);
        prefix = "0x";
        goto digits;
    case 'u':
    case 'x':
    case 'X':
        value = read_unsigned(run, spec.size);
        if (spec.prefixed && value && letter != 'u') prefix = letter == 'x' ? "0x" : "0X";
    digits:
        text = digits_before(end, value, letter);
        length = (size_t)(end - text);
        break;
    default: /* shown as it stands; the end of the format as a lone % */
        scratch[0] = '%';
        scratch[1] = letter;
        length = letter && letter != '%' ? 2 : 1;
    }
    put_field(run, &spec, prefix, text, length);
}

int o2n_vsnprintf_checked(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap,
                          o2n_readable_fn readable)
{
    /* Member by member: an initializer clears the rest, args too, with a call of memset. */
    struct format_run run;
    run.fmt = fmt;
    run.to = dst;
    run.room = dstsz ? dstsz - 1 : 0;
    run.wanted = 0;
    run.readable = readable;
    va_copy(run.args, ap);
    for (;;) {
        const char *const text = run.fmt;
        while (*run.fmt && *run.fmt != '%') ++run.fmt;
        put_text(&run, text, (size_t)(run.fmt - text));
        if (!*run.fmt) break;
        ++run.fmt;
        put_conversion(&run);
    }
    va_end(run.args);
    if (dstsz) *run.to = 0;
    return (int)run.wanted;
}

int o2n_vsnprintf(char *dst, size_t dstsz, const char *fmt, __builtin_va_list ap)
{
    return o2n_vsnprintf_checked(dst, dstsz, fmt, ap, NULL);
}

int o2n_snprintf(char *dst, size_t dstsz, const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    const int length = o2n_vsnprintf(dst, dstsz, fmt, args);
    va_end(args);
    return length;
}

int o2n_refuse(char *err, size_t errsz, const char *fmt, ...)
{
    if (err && errsz) {
        va_list args;
        va_start(args, fmt);
        o2n_vsnprintf(err, errsz, fmt, args);
        va_end(args);
    }
    return -1;
}
