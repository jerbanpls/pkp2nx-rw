// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/log.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static size_t seen;
static char lines[12][256];
static void save(void *ctx, const char *line, size_t len)
{
    CHECK(ctx == lines && len < sizeof lines[0]);
    if (seen < 12 && len < 256) {
        memcpy(lines[seen], line, len);
        lines[seen][len] = 0;
    }
    ++seen;
}

static void basics(void)
{
    /* Black-box defaults, prefixes, raw bypass and ring capacity. */
    CHECK(o2n_log_get_level() == O2N_LOG_INFO);
    O2N_DEBUG("hidden");
    O2N_ERR("first");
    O2N_INFO("value %d", 42);
    o2n_log_set_level(O2N_LOG_OFF);
    O2N_ERR("hidden");
    o2n_log_raw("raw!", 3);
    o2n_log_set_level(O2N_LOG_TRACE);
    O2N_DEBUG("debug");
    o2n_log(O2N_LOG_TRACE, "trace");
    CHECK(o2n_log_drain(save, lines) == 5 && seen == 5);
    CHECK(!strcmp(lines[0],"E first") && !strcmp(lines[1],"I value 42"));
    CHECK(!strcmp(lines[2],"raw") && !strcmp(lines[3],"D debug") && !strcmp(lines[4],"T trace"));
    CHECK(!o2n_log_drain(save, lines));
    char recent[2][5];
    CHECK(o2n_log_recent(*recent, 5, 2) == 2);
    CHECK(!strcmp(recent[0],"D de") && !strcmp(recent[1],"T tr"));
    char text[1500];
    memset(text, 'x', sizeof text - 1);
    text[1499] = 0;
    seen = 0;
    O2N_INFO("%s", text);
    o2n_log_raw(text, 1499);
    text[200] = ';';
    text[201] = ' ';
    O2N_INFO_LONG("tag: %s", text);
    CHECK(o2n_log_drain(save, lines) == 7);
    CHECK(strlen(lines[0]) == 239 && strlen(lines[1]) == 246);
    CHECK(strlen(lines[2]) == 208 && lines[2][207] == ';');
    size_t total = 207; /* original message bytes including the skipped space */
    for (int i = 3; i < 7; ++i) {
        CHECK(!strncmp(lines[i], "I tag:   ", 9) && strlen(lines[i]) <= 239);
        total += strlen(lines[i])-9;
    }
    CHECK(total == 1023);
    seen = 0;
    for (int i = 0; i < 8200; ++i) O2N_INFO("%d", i);
    CHECK(!o2n_log_dropped());
    CHECK(o2n_log_drain(save, lines) == 8192 && seen == 8192);
    CHECK(!strcmp(lines[0],"I 8") && o2n_log_dropped() == 8);
    CHECK(o2n_log_recent(lines[0], 256, 1) == 1 && !strcmp(lines[0],"I 8199"));
}

static atomic_int ready, done;
static int rounds;
static void *writer(void *context)
{
    unsigned id = *(unsigned *)context;
    ++ready;
    while (ready < 5) {}
    for (unsigned i = 1; i <= rounds; ++i)
        O2N_INFO("%u:%08x:%08x", id, i, ~(i + id));
    ++done;
    return NULL;
}

static unsigned last[4];
static void validate(void *ctx, const char *line, size_t len)
{
    (void)ctx;
    ++seen;
    if (rounds > 100000) return;
    char copy[32] = {0};
    unsigned id, i = 0, check;
    if (len == 21) memcpy(copy, line, len);
    CHECK(sscanf(copy, "I %u:%x:%x", &id, &i, &check) == 3 &&
          id < 4 && i > last[id] && i <= rounds && check == ~(i+id));
    if (len == 21 && copy[2] >= '0' && copy[2] <= '3') last[copy[2]-'0'] = i;
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + 1e-9*ts.tv_nsec;
}

int main(int argc, char **argv)
{
    int bench = argc == 2 && !strcmp(argv[1], "bench");
    if (!bench) basics();
    rounds = bench ? 500000 : 50000;
    pthread_t threads[4];
    unsigned ids[] = {0,1,2,3};
    uint64_t before = o2n_log_dropped();
    seen = 0;
    for (int i = 0; i < 4; ++i)
        if (pthread_create(&threads[i], NULL, writer, &ids[i])) return 2;
    while (ready < 4) {}
    double start = now();
    ++ready;
    while (done != 4) o2n_log_drain(validate, NULL);
    o2n_log_drain(validate, NULL);
    double elapsed = now() - start;
    for (int i = 0; i < 4; ++i) CHECK(!pthread_join(threads[i], NULL));
    CHECK(seen && seen + o2n_log_dropped() - before == 4u*rounds);
    if (failures) return 1;
    if (bench) printf("%.2f M/s drained=%zu\n", 4e-6*rounds/elapsed, seen);
    else puts("LOG_PASS");
}
