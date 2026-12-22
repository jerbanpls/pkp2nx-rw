// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/log.h>
#include <o2n/util.h>
#include <stdarg.h>
#include <stdatomic.h>

enum { CAPACITY = 8192, RAW_LIMIT = 246 };
/* Tickets start at one. The low byte of a stamp is the committed
 * length, or 255 while a writer owns the slot. */
typedef struct {
    _Atomic uint64_t stamp;
    _Atomic uint64_t words[31];
} Slot;

static Slot ring[CAPACITY];
static _Atomic uint64_t skipped[CAPACITY];
static _Alignas(64) _Atomic uint64_t issued;
static _Alignas(64) _Atomic uint64_t discarded;
static uint64_t consumed;
static _Alignas(64) atomic_int threshold = O2N_LOG_INFO;

void o2n_log_set_level(int level)
{
    atomic_store_explicit(&threshold, level, memory_order_relaxed);
}

int o2n_log_get_level(void)
{
    return atomic_load_explicit(&threshold, memory_order_relaxed);
}

uint64_t o2n_log_dropped(void)
{
    return atomic_load_explicit(&discarded, memory_order_relaxed);
}

void o2n_log_raw(const char *text, size_t len)
{
    if (len > RAW_LIMIT) len = RAW_LIMIT;
    uint64_t ticket = atomic_fetch_add_explicit(&issued, 1, memory_order_relaxed) + 1;
    size_t index = ticket % CAPACITY;
    Slot *slot = ring + index;
    uint64_t prior = atomic_load_explicit(&slot->stamp, memory_order_relaxed);
    /* A preempted producer can be lapped. Never let two producers
     * write the same payload, or wait for the preempted thread. */
    if ((prior >> 8) >= ticket || (prior & 255) == 255 ||
        !atomic_compare_exchange_strong_explicit(&slot->stamp, &prior,
            (ticket << 8) | 255, memory_order_relaxed, memory_order_relaxed)) {
        /* Reservations can fail out of order after multiple wraps. */
        uint64_t mark = atomic_load_explicit(&skipped[index], memory_order_relaxed);
        while (mark < ticket &&
               !atomic_compare_exchange_weak_explicit(&skipped[index], &mark, ticket,
                   memory_order_release, memory_order_relaxed)) {
            /* A failed exchange refreshed mark. */
        }
        return;
    }
    atomic_thread_fence(memory_order_release);
    for (size_t i = 0; i < len; i += 8) {
        uint64_t word = 0;
        size_t take = len-i < 8 ? len-i : 8;
        if (take == 8) __builtin_memcpy(&word, text+i, 8);
        else o2n_memcpy(&word, text+i, take);
        atomic_store_explicit(&slot->words[i/8], word, memory_order_relaxed);
    }
    atomic_store_explicit(&slot->stamp, (ticket << 8) | len, memory_order_release);
}

/* -1 means overwritten, -2 means still pending. The payload itself
 * uses atomic words so an interrupted reader can safely retry. */
static int read_line(uint64_t ticket, char *buffer)
{
    size_t index = ticket % CAPACITY;
    Slot *slot = ring + index;
    uint64_t stamp = atomic_load_explicit(&slot->stamp, memory_order_acquire);
    if ((stamp >> 8) > ticket) return -1;
    unsigned len = stamp & 255;
    if ((stamp >> 8) != ticket || len == 255)
        return atomic_load_explicit(&skipped[index], memory_order_acquire) >= ticket ? -1 : -2;
    for (unsigned i = 0; i < len; i += 8) {
        uint64_t word = atomic_load_explicit(&slot->words[i/8], memory_order_relaxed);
        __builtin_memcpy(buffer + i, &word, 8);
    }
    atomic_thread_fence(memory_order_acquire);
    if (atomic_load_explicit(&slot->stamp, memory_order_relaxed) != stamp) return -1;
    buffer[len] = 0;
    return (int)len;
}

size_t o2n_log_drain(O2nLogSink sink, void *ctx)
{
    char buffer[248];
    uint64_t end = atomic_load_explicit(&issued, memory_order_relaxed);
    size_t sent = 0;
    uint64_t start = consumed;
    if (end - consumed > CAPACITY) consumed = end - CAPACITY;
    while (consumed < end) {
        int length = read_line(consumed+1, buffer);
        if (length == -2) break;
        ++consumed;
        if (length >= 0) {
            sink(ctx, buffer, length);
            ++sent;
        }
    }
    uint64_t lost = consumed - start - sent;
    if (lost) atomic_fetch_add_explicit(&discarded, lost, memory_order_relaxed);
    return sent;
}

size_t o2n_log_recent(char *out, size_t cols, size_t n)
{
    if (!cols || !n) return 0;
    char buffer[248];
    uint64_t end = atomic_load_explicit(&issued, memory_order_relaxed);
    size_t available = end < CAPACITY ? end : CAPACITY;
    if (available > n) available = n;
    size_t rows = 0;
    for (uint64_t ticket = end - available + 1; ticket <= end; ++ticket) {
        if (read_line(ticket, buffer) < 0) continue;
        o2n_strlcpy(out + rows*cols, buffer, cols);
        ++rows;
    }
    return rows;
}

static char marker(int level)
{
    return (unsigned)level <= O2N_LOG_TRACE ? "EIDT"[level] : '?';
}

void o2n_log(int level, const char *fmt, ...)
{
    if (level > o2n_log_get_level()) return;
    char line[O2N_LOG_LINE_MAX];
    line[0] = marker(level);
    line[1] = ' ';
    va_list args;
    va_start(args, fmt);
    int count = o2n_vsnprintf(line+2, sizeof line-2, fmt, args);
    va_end(args);
    size_t length = (size_t)count + 2;
    o2n_log_raw(line, length < sizeof line ? length : sizeof line-1);
}

void o2n_log_long(int level, const char *fmt, ...)
{
    if (level > o2n_log_get_level()) return;
    char message[O2N_LOG_LONG_MAX], line[O2N_LOG_LINE_MAX];
    va_list args;
    va_start(args, fmt);
    o2n_vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    size_t length = o2n_strlen(message);
    size_t tag = 0;
    for (size_t i = 0; i < 32 && i+1 < length; ++i) {
        if (message[i] == ':' && message[i+1] == ' ') {
            tag = i+2;
            break;
        }
    }
    line[0] = marker(level);
    line[1] = ' ';
    size_t prefix = 2, pos = 0;
    do {
        size_t room = sizeof line - prefix - 1;
        size_t take = length - pos, skip = 0;
        if (take > room) {
            take = room;
            /* Avoid splitting off a very short fragment. */
            for (size_t i = room; i > room/2; --i) {
                char ch = message[pos+i-1];
                if ((ch == ',' || ch == ';') && message[pos+i] == ' ') {
                    take = i;
                    skip = 1;
                    break;
                }
            }
        }
        o2n_memcpy(line+prefix, message+pos, take);
        o2n_log_raw(line, prefix+take);
        pos += take + skip;
        if (prefix == 2) {
            o2n_memcpy(line+2, message, tag);
            line[2+tag] = line[3+tag] = ' ';
            prefix = 4+tag;
        }
    } while (pos < length);
}
