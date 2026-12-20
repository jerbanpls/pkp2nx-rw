// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/slab.h>
#include <sched.h>
#include <string.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>

static atomic_int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

/* Host equivalent of the platform yield hook. */
void o2n_spin_yield(void) { sched_yield(); }

#define P O2N_SLAB_PAGE
#define TOTAL (64 * P)
static _Alignas(P) unsigned char pool[TOTAL];
static O2nSlab arena;

static void basics(void)
{
    O2nSlab *s = &arena;
    CHECK(!o2n_slab_init(s, pool+1, TOTAL-1));
    CHECK(o2n_slab_init(s, pool, TOTAL-1));
    CHECK(s->pages == 63 && !s->used_pages && !s->in_use && !s->peak && !s->fails);
    CHECK(!o2n_slab_alloc(s, P*2, 1) && s->fails == 1);
    CHECK(!o2n_slab_size(s, NULL) && !o2n_slab_size(s, s));
    CHECK(!o2n_slab_owns(s, s) && !o2n_slab_owns(s, pool + TOTAL - P));
    for (size_t block = 16; block <= P/2; block *= 2) {
        size_t request = block/2 + 1;
        void *a = o2n_slab_alloc(s, 0, request);
        void *b = o2n_slab_alloc(s, block, 1);
        CHECK(a && b && a != b);
        CHECK((uintptr_t)a % block == 0 && (uintptr_t)b % block == 0);
        CHECK(o2n_slab_owns(s, a) && o2n_slab_owns(s, b));
        CHECK(o2n_slab_size(s, a) == block && o2n_slab_size(s, b) == block);
        CHECK(s->in_use == 2*block && s->peak == 2*block);
        o2n_slab_free(s, a);
        CHECK(o2n_slab_alloc(s, 0, request) == a);
        o2n_slab_free(s, a);
        o2n_slab_free(s, b);
        CHECK(!s->in_use && s->peak == 2*block);
    }
    CHECK(s->used_pages == O2N_SLAB_CLASSES);
    CHECK(o2n_slab_trim(s, P) == O2N_SLAB_CLASSES * P);
    CHECK(!o2n_slab_size(s, pool+1));
#ifdef CHECK_FREED_SMALL
    /* Original allocator still reports the class for a returned slot. */
    CHECK(!o2n_slab_size(s, pool));
#endif
    CHECK(o2n_slab_init(s, pool, 3*P));
    void *big = o2n_slab_alloc(s, 0, P+1);
    CHECK(big && (uintptr_t)big % P == 0);
    CHECK(s->used_pages == 2 && s->in_use == 2*P && s->peak == 2*P);
    CHECK(o2n_slab_size(s, big) == 2*P);
    CHECK(!o2n_slab_alloc(s, 0, 2*P) && s->fails == 1);
    CHECK(o2n_slab_trim(s, 4*P) == 3*P);
    CHECK(o2n_slab_trim(s, P) == 2*P);
    CHECK(o2n_slab_grow(s, 5*P+10) && s->pages == 5);
    (void)o2n_slab_grow(s, P);
    CHECK(s->pages == 5);
    void *tail = o2n_slab_alloc(s, P, 1);
    CHECK(tail && o2n_slab_size(s, tail) == P && s->used_pages == 3);
    o2n_slab_free(s, big);
    CHECK(!o2n_slab_size(s, big) && s->used_pages == 1);
    CHECK(o2n_slab_trim(s, 2*P) == 4*P);
    o2n_slab_free(s, tail);
    CHECK(!s->used_pages && !s->in_use && s->peak == 3*P);
    CHECK(o2n_slab_trim(s, P) == 0);
}

enum { THREADS = 4, SLOTS = 16 };
typedef struct {
    unsigned char *ptr;
    size_t len;
    unsigned char pattern;
} Block;
static Block live[THREADS * SLOTS];
static pthread_mutex_t guard = PTHREAD_MUTEX_INITIALIZER;
static atomic_int waiting;

static void release(Block *b)
{
    for (size_t i = 0; i < b->len; ++i) {
        if (b->ptr[i] != b->pattern) {
            CHECK(0);
            break;
        }
    }
    void *address = b->ptr;
    pthread_mutex_lock(&guard);
    *b = (Block){0};
    pthread_mutex_unlock(&guard);
    o2n_slab_free(&arena, address);
}

static void *stress(void *arg)
{
    unsigned id = *(unsigned *)arg;
    Block *mine = live + id*SLOTS;
    unsigned state = id + 1234;
    ++waiting;
    while (waiting < THREADS) sched_yield();
    for (unsigned i = 0; i < 4000; ++i) {
        state = 1664525u * state + 1013904223u;
        Block *b = mine + (state >> 16) % SLOTS;
        if (b->ptr) {
            release(b);
            continue;
        }
        size_t bytes = 1 + (state & 131071u) / (1u << (state >> 28));
        unsigned char *ptr = o2n_slab_alloc(&arena, 0, bytes);
        if (!ptr) {
            CHECK(0);
            continue;
        }
        size_t len = o2n_slab_size(&arena, ptr);
        CHECK(len >= bytes && ptr >= pool && ptr + len <= pool + TOTAL);
        pthread_mutex_lock(&guard);
        for (unsigned j = 0; j < THREADS*SLOTS; ++j) {
            Block other = live[j];
            if (other.ptr)
                CHECK(ptr + len <= other.ptr || other.ptr + other.len <= ptr);
        }
        *b = (Block){ptr, len, (unsigned char)(state >> 8)};
        pthread_mutex_unlock(&guard);
        memset(ptr, b->pattern, len);
    }
    for (unsigned i = 0; i < SLOTS; ++i)
        if (mine[i].ptr) release(&mine[i]);
    return NULL;
}

int main(void)
{
    basics();
    CHECK(o2n_slab_init(&arena, pool, TOTAL));
    pthread_t tasks[THREADS];
    unsigned ids[THREADS];
    for (unsigned i = 0; i < THREADS; ++i) {
        ids[i] = i;
        if (pthread_create(&tasks[i], NULL, stress, &ids[i])) return 2;
    }
    for (unsigned i = 0; i < THREADS; ++i)
        CHECK(!pthread_join(tasks[i], NULL));
    CHECK(!arena.in_use && arena.peak && !arena.fails);
    if (failures) return 1;
    puts("SLAB_PASS");
}
