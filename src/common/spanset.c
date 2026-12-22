// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/spanset.h>

/* One writer, any number of readers. The writer's stores are releases, so its
 * odd marker is visible before any part of an edit. Readers load plainly (a
 * lookup runs for each texture bound) and fence once before the final check. */
#define read_field(p) __atomic_load_n((p), __ATOMIC_RELAXED)
#define publish(p, value) __atomic_store_n((p), (value), __ATOMIC_RELEASE)

static O2nSpan snapshot(const O2nSpan *entry)
{
    return (O2nSpan){
        read_field(&entry->lo), read_field(&entry->hi),
        read_field(&entry->tag), read_field(&entry->aux)
    };
}

static void replace(O2nSpan *slot, O2nSpan value)
{
    publish(&slot->lo, value.lo);
    publish(&slot->hi, value.hi);
    publish(&slot->tag, value.tag);
    publish(&slot->aux, value.aux);
}

/* Count entries ending at or before address. */
static uint32_t skip_left(const O2nSpanSet *set, uint64_t address)
{
    uint32_t begin = 0, end = read_field(&set->n);
    while (begin != end) {
        uint32_t pivot = begin + (end - begin) / 2;
        if (read_field(&set->e[pivot].hi) <= address)
            begin = pivot + 1;
        else
            end = pivot;
    }
    return begin;
}

bool o2n_spanset_add(O2nSpanSet *s, uint64_t lo, uint64_t hi, uint32_t tag, uint32_t aux)
{
    if (hi <= lo) return true;
    uint32_t position = skip_left(s, lo);
    uint32_t count = read_field(&s->n);
    bool fits = count < O2N_SPANSET_CAP &&
                (position == count || read_field(&s->e[position].lo) >= hi);
    uint32_t epoch = read_field(&s->seq);
    publish(&s->seq, epoch + 1);
    if (fits) {
        for (uint32_t i = count; i > position; --i)
            replace(&s->e[i], snapshot(&s->e[i-1]));
        replace(&s->e[position], (O2nSpan){lo, hi, tag, aux});
        publish(&s->n, count + 1);
    } else {
        publish(&s->lost, 1);
    }
    publish(&s->seq, epoch + 2);
    return fits;
}

uint32_t o2n_spanset_drop(O2nSpanSet *s, uint32_t tag)
{
    uint32_t epoch = read_field(&s->seq), count = read_field(&s->n), kept = 0;
    while (kept < count && read_field(&s->e[kept].tag) != tag) ++kept;
    if (kept == count) return 0; /* nothing to edit: readers go on undisturbed */
    publish(&s->seq, epoch + 1);
    for (uint32_t i = kept + 1; i < count; ++i)
        if (read_field(&s->e[i].tag) != tag) replace(&s->e[kept++], snapshot(&s->e[i]));
    publish(&s->n, kept);
    publish(&s->seq, epoch + 2);
    return count - kept;
}

int o2n_spanset_find_span(const O2nSpanSet *s, uint64_t a, O2nSpan *out)
{
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        uint32_t epoch = __atomic_load_n(&s->seq, __ATOMIC_ACQUIRE);
        if (epoch & 1) continue;
        if (read_field(&s->lost)) return -1;
        uint32_t at = skip_left(s, a);
        O2nSpan found = {0};
        if (at < O2N_SPANSET_CAP && at < read_field(&s->n)) found = snapshot(&s->e[at]);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (read_field(&s->seq) != epoch) continue;
        bool inside = a >= found.lo && a < found.hi;
        if (out) *out = inside ? found : (O2nSpan){0};
        return inside;
    }
    return -1;
}

int o2n_spanset_find(const O2nSpanSet *s, uint64_t a, uint32_t *tag)
{
    O2nSpan found;
    int result = o2n_spanset_find_span(s, a, &found);
    if (result >= 0 && tag) *tag = found.tag;
    return result;
}
