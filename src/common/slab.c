// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/slab.h>

enum { LARGE_HEAD = 0x80, LARGE_TAIL = 0x81 };

static size_t capacity(const O2nSlab *arena)
{
    return (size_t)__atomic_load_n(&arena->pages, __ATOMIC_ACQUIRE) * O2N_SLAB_PAGE;
}

bool o2n_slab_owns(const O2nSlab *s, const void *p)
{
    return (uintptr_t)p - (uintptr_t)s->base < capacity(s);
}

/* What changes the arena goes through here: one thread at a time, for a few hundred
 * instructions and never over a system call. The work gets two numbers and has one. */
typedef uintptr_t Work(O2nSlab *arena, uintptr_t a, uintptr_t b);

static inline __attribute__((always_inline)) uintptr_t alone(O2nSlab *arena, Work *work,
                                                             uintptr_t a, uintptr_t b)
{
    o2n_spin_lock(&arena->lock);
    uintptr_t result = work(arena, a, b);
    o2n_spin_unlock(&arena->lock);
    return result;
}

bool o2n_slab_init(O2nSlab *s, void *base, size_t size)
{
    size_t count = size / O2N_SLAB_PAGE;
    if (!base || (uintptr_t)base % O2N_SLAB_PAGE || !count) return false;
    if (count > O2N_SLAB_MAX_PAGES) count = O2N_SLAB_MAX_PAGES;

    atomic_init(&s->lock.v, 0);
    s->base = base;
    s->pages = (uint32_t)count;
    s->used_pages = 0;
    s->in_use = s->peak = s->fails = 0;
    /* Explicit stores keep freestanding builds independent of memset. */
    void *volatile *lists = s->free_list;
    volatile uint8_t *types = s->kind;
    volatile uint32_t *lengths = s->run;
    for (unsigned i = 0; i < O2N_SLAB_CLASSES; ++i)
        lists[i] = NULL;
    for (unsigned i = 0; i < O2N_SLAB_MAX_PAGES; ++i) {
        types[i] = 0;
        lengths[i] = 0;
    }
    return true;
}

static uintptr_t grow(O2nSlab *arena, uintptr_t count, uintptr_t unused)
{
    (void)unused;
    /* Trim only discards unused pages, so the newly exposed tags are zero. */
    if (count > arena->pages)
        __atomic_store_n(&arena->pages, (uint32_t)count, __ATOMIC_RELEASE);
    return 0;
}

/* To size bytes; false if that is smaller than now, or more than an arena can be. */
bool o2n_slab_grow(O2nSlab *s, size_t size)
{
    size_t count = size / O2N_SLAB_PAGE;
    if (count > O2N_SLAB_MAX_PAGES || count < __atomic_load_n(&s->pages, __ATOMIC_ACQUIRE))
        return false;
    alone(s, grow, count, 0);
    return true;
}

/* Down to a multiple of step that still has every page in use. */
static uintptr_t trim(O2nSlab *arena, uintptr_t step, uintptr_t unused)
{
    (void)unused;
    size_t limit = capacity(arena);
    uint32_t end = arena->pages;
    while (end && !arena->kind[end-1]) --end;
    if (step >= O2N_SLAB_PAGE && !(step & (step-1))) {
        size_t bytes = (size_t)end * O2N_SLAB_PAGE;
        size_t rounded = (bytes + step - 1) & ~(step - 1);
        if (rounded < limit) {
            limit = rounded;
            __atomic_store_n(&arena->pages, limit / O2N_SLAB_PAGE, __ATOMIC_RELEASE);
        }
    }
    return limit;
}

/* Gives up free pages at the end; how many bytes the arena has then. */
size_t o2n_slab_trim(O2nSlab *s, size_t step)
{
    return alone(s, trim, step, 0);
}

/* Caller holds the lock throughout reservation and page labelling. */
static uint8_t *reserve(O2nSlab *arena, uint32_t needed, uint8_t label)
{
    if (needed > arena->pages - arena->used_pages) return NULL;
    uint32_t available = 0;
    for (uint32_t i = 0; i < arena->pages; ++i) {
        available = arena->kind[i] ? 0 : available + 1;
        if (available != needed) continue;
        uint32_t first = i + 1 - needed;
        arena->kind[first] = label;
        if (label == LARGE_HEAD) {
            arena->run[first] = needed;
            volatile uint8_t *labels = arena->kind;
            for (uint32_t j = first+1; j <= i; ++j)
                labels[j] = LARGE_TAIL;
        }
        arena->used_pages += needed;
        return arena->base + first * O2N_SLAB_PAGE;
    }
    return NULL;
}

/* The first word of each returned slot links it to the previous one.
 * Copy the pointer representation so byte-array arenas also work. */
static void link_slot(void *slot, void *next)
{
    __builtin_memcpy(slot, &next, sizeof next);
}

static void *successor(const void *slot)
{
    void *next;
    __builtin_memcpy(&next, slot, sizeof next);
    return next;
}

static void *take_small(O2nSlab *arena, unsigned cls, size_t width)
{
    void **head = &arena->free_list[cls];
    if (!*head) {
        uint8_t *page = reserve(arena, 1, cls + 1);
        if (!page) return NULL;
        for (size_t offset = O2N_SLAB_PAGE; offset; offset -= width) {
            void *slot = page + offset - width;
            link_slot(slot, *head);
            *head = slot;
        }
    }
    void *result = *head;
    *head = successor(result);
    return result;
}

static uintptr_t take(O2nSlab *s, uintptr_t align, uintptr_t size)
{
    void *result = NULL;
    size_t charge = 1u << O2N_SLAB_MIN_SHIFT;
    if (align <= O2N_SLAB_PAGE && !(align & (align - 1)) && size <= capacity(s)) {
        size_t required = size > align ? size : align;
        if (required <= O2N_SLAB_PAGE / 2) {
            unsigned cls = 0;
            while (charge < required) {
                charge *= 2;
                ++cls;
            }
            result = take_small(s, cls, charge);
        } else {
            uint32_t pages = 1 + (size ? (size - 1) / O2N_SLAB_PAGE : 0);
            result = reserve(s, pages, LARGE_HEAD);
            charge = pages * O2N_SLAB_PAGE;
        }
    }
    if (result) {
        s->in_use += charge;
        if (s->peak < s->in_use) s->peak = s->in_use;
    } else {
        ++s->fails;
    }
    return (uintptr_t)result;
}

void *o2n_slab_alloc(O2nSlab *s, size_t align, size_t size)
{
    return (void *)alone(s, take, align, size);
}

static size_t block_width(const O2nSlab *arena, const void *ptr, uint32_t page)
{
    unsigned label = arena->kind[page];
    size_t width;
    if (label == LARGE_HEAD) {
        if ((uintptr_t)ptr % O2N_SLAB_PAGE) return 0;
        return arena->run[page] * O2N_SLAB_PAGE;
    }
    if (!label || label > O2N_SLAB_CLASSES) return 0;
    width = (size_t)1 << (O2N_SLAB_MIN_SHIFT + label - 1);
    return (uintptr_t)ptr % width ? 0 : width;
}

static uint32_t page_of(const O2nSlab *arena, const void *ptr)
{
    return (uint32_t)(((uintptr_t)ptr - (uintptr_t)arena->base) / O2N_SLAB_PAGE);
}

static uintptr_t give_back(O2nSlab *arena, uintptr_t address, uintptr_t unused)
{
    (void)unused;
    void *ptr = (void *)address;
    uint32_t page = page_of(arena, ptr);
    size_t width = block_width(arena, ptr, page);
    if (!width) return 0; /* the start of no block */

    if (width < O2N_SLAB_PAGE) {
        void **head = &arena->free_list[arena->kind[page] - 1];
        link_slot(ptr, *head);
        *head = ptr;
    } else {
        uint32_t count = arena->run[page];
        arena->run[page] = 0;
        arena->used_pages -= count;
        volatile uint8_t *labels = arena->kind + page;
        while (count) labels[--count] = 0;
    }
    arena->in_use -= width;
    return width;
}

void o2n_slab_free(O2nSlab *s, void *p)
{
    if (p && o2n_slab_owns(s, p)) alone(s, give_back, (uintptr_t)p, 0);
}

size_t o2n_slab_size(O2nSlab *s, const void *p)
{
    /* No lock: the caller holds the block, so its page's label cannot change.
       realloc asks this on every call. */
    return o2n_slab_owns(s, p) ? block_width(s, p, page_of(s, p)) : 0;
}
