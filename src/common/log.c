// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/log.h>
#include <o2n/util.h>
#include <stdarg.h>
#include <stdatomic.h>

/* Places in the ring: enough for a burst between two visits of the reader. */
enum { CAPACITY = 8192 };
/* A place's text is kept in words, for a reader may meet a writer there. Two bytes
 * less than they hold are used: one for the reader's end mark, and no length may
 * be BUSY. */
enum { TEXT_WORDS = 31, TEXT_ROOM = 8 * TEXT_WORDS, LONGEST = TEXT_ROOM - 2, BUSY = 255 };

/* A stamp says whose line a place has: the ticket, counted from one and never given
 * twice, and in its low byte the length, or BUSY while the text is being written. */
static uint64_t stamped(uint64_t ticket, unsigned length) { return ticket << 8 | length; }
static uint64_t ticket_of(uint64_t stamp) { return stamp >> 8; }
static unsigned length_of(uint64_t stamp) { return stamp & 0xff; }

struct place {
    _Atomic uint64_t stamp, text[TEXT_WORDS];
};
_Static_assert(LONGEST < BUSY, "a length would look like a line being written");

static struct place ring[CAPACITY];
/* For each place the last ticket whose writer gave up, so that nobody waits for its line. */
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

/* Takes the place for a ticket. Not when a later line is there, and not while
 * another writer is at work: that one may be suspended for ever, and two must
 * never write the same text. */
static bool claim(struct place *place, uint64_t ticket)
{
    uint64_t found = atomic_load_explicit(&place->stamp, memory_order_relaxed);
    if (ticket_of(found) >= ticket || length_of(found) == BUSY) return false;
    return atomic_compare_exchange_strong_explicit(&place->stamp, &found, stamped(ticket, BUSY),
                                                   memory_order_relaxed, memory_order_relaxed);
}

/* Only upwards: after several rounds writers can give up out of order. */
static void give_up(_Atomic uint64_t *last, uint64_t ticket)
{
    uint64_t known = atomic_load_explicit(last, memory_order_relaxed);
    while (known < ticket &&
           !atomic_compare_exchange_weak_explicit(last, &known, ticket, memory_order_release,
                                                  memory_order_relaxed)) {}
}

static void store_text(struct place *place, const char *text, size_t length)
{
    size_t word = 0;
    for (; length - 8 * word >= 8; ++word)
        atomic_store_explicit(&place->text[word], o2n_rd64(text + 8 * word), memory_order_relaxed);
    if (length % 8) {
        uint64_t rest = 0;
        o2n_memcpy(&rest, text + 8 * word, length % 8);
        atomic_store_explicit(&place->text[word], rest, memory_order_relaxed);
    }
}

void o2n_log_raw(const char *text, size_t len)
{
    const unsigned length = len < LONGEST ? (unsigned)len : LONGEST;
    const uint64_t ticket = 1 + atomic_fetch_add_explicit(&issued, 1, memory_order_relaxed);
    struct place *const place = &ring[ticket % CAPACITY];
    if (!claim(place, ticket)) {
        give_up(&skipped[ticket % CAPACITY], ticket);
        return;
    }
    /* Who reads a new word has to see BUSY on the second look at the stamp. */
    atomic_thread_fence(memory_order_release);
    store_text(place, text, length);
    atomic_store_explicit(&place->stamp, stamped(ticket, length), memory_order_release);
}

/* -1 means overwritten, -2 means still pending. The payload itself
 * uses atomic words so an interrupted reader can safely retry. */
static int read_line(uint64_t ticket, char *buffer)
{
    size_t index = ticket % CAPACITY;
    struct place *const place = &ring[index];
    const uint64_t stamp = atomic_load_explicit(&place->stamp, memory_order_acquire);
    if (ticket_of(stamp) > ticket) return -1;
    const unsigned len = length_of(stamp);
    if (ticket_of(stamp) != ticket || len == BUSY)
        return atomic_load_explicit(&skipped[index], memory_order_acquire) >= ticket ? -1 : -2;
    for (unsigned i = 0; i < len; i += 8) {
        uint64_t word = atomic_load_explicit(&place->text[i/8], memory_order_relaxed);
        __builtin_memcpy(buffer + i, &word, 8);
    }
    atomic_thread_fence(memory_order_acquire);
    if (atomic_load_explicit(&place->stamp, memory_order_relaxed) != stamp) return -1;
    buffer[len] = 0;
    return (int)len;
}

size_t o2n_log_drain(O2nLogSink sink, void *ctx)
{
    char buffer[TEXT_ROOM];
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
    if (!cols) return 0;
    const uint64_t newest = atomic_load_explicit(&issued, memory_order_relaxed);
    /* What the ring can still have of the lines asked for. */
    uint64_t back = newest < CAPACITY ? newest : CAPACITY;
    if (back > n) back = n;
    char line[TEXT_ROOM], *row = out;
    for (; back; --back) {
        if (read_line(newest - back + 1, line) < 0) continue; /* lost, or not ready */
        o2n_strlcpy(row, line, cols);
        row += cols;
    }
    return (size_t)(row - out) / cols;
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
