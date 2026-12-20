/* Longer days (owner, 2026-12-20, PKP1.3-pre2): the runtime's slower game clock (include/o2n/s2clock.h, used by
   src/runtime/s2only.c for both nn::time clocks). Checks that the game's time never goes back: at a speed change, when the
   slider goes back to normal (the time reached is kept as the offset), around a time travel, with a console time read before a
   switch, and with reading threads racing a thread that changes the speed. Build and run on the host:
     cc -std=c11 -O2 -Wall -Iinclude tests/clock_rate.c -o /tmp/clock_rate -lpthread && /tmp/clock_rate
   Prints "clock_rate: all passed". */
#include <assert.h>
#include <pthread.h>
#include <stdio.h>

#include "o2n/s2clock.h"

static O2nS2Clock c; /* all zero: normal speed, offset 0, as the runtime starts */

static int64_t rd(int64_t t) { return o2n_s2_rate_read(&c, t, true); }

/* Racing threads: one console clock that only moves on, readers that check their own reads never go back, one thread
   switching the speed and travelling forward. */
static volatile int64_t g_console = 1800000000;
static volatile int g_stop;

static void *reader(void *arg)
{
    (void)arg;
    int64_t last = 0;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        int64_t t = __atomic_load_n(&g_console, __ATOMIC_ACQUIRE);
        int64_t v = rd(t);
        assert(v >= last);
        last = v;
    }
    return NULL;
}

static void *ticker(void *arg)
{
    (void)arg;
    for (int k = 0; k < 400000; ++k) {
        __atomic_add_fetch(&g_console, 1, __ATOMIC_ACQ_REL);
    }
    __atomic_store_n(&g_stop, 1, __ATOMIC_RELEASE);
    return NULL;
}

static void *switcher(void *arg)
{
    (void)arg;
    static const uint32_t speeds[] = {150, 100, 300, 200, 100, 0, 250};
    unsigned k = 0;
    while (!__atomic_load_n(&g_stop, __ATOMIC_ACQUIRE)) {
        int64_t t = __atomic_load_n(&g_console, __ATOMIC_ACQUIRE);
        o2n_s2_rate_set(&c, t, speeds[k++ % 7]);
    }
    return NULL;
}

int main(void)
{
    const int64_t t0 = 1800000000; /* a console time (2027) */

    /* Normal speed: the console's time plus the offset, as before Longer days. */
    assert(rd(t0) == t0 && o2n_s2_rate_percent(&c) == 100 && o2n_s2_rate_offset_now(&c, true, t0) == 0);
    o2n_s2_rate_offset(&c, 3600, true, t0);
    assert(rd(t0) == t0 + 3600 && rd(t0 + 10) == t0 + 3610 && o2n_s2_rate_offset_now(&c, true, t0 + 10) == 3600);

    /* 2x: starts at the time in force, then one game second per two console seconds; nothing jumps. */
    int64_t g = o2n_s2_rate_set(&c, t0 + 10, 200);
    assert(g == t0 + 3610 && o2n_s2_rate_percent(&c) == 200);
    assert(rd(t0 + 10) == g && rd(t0 + 11) == g && rd(t0 + 12) == g + 1 && rd(t0 + 210) == g + 100);
    assert(o2n_s2_rate_offset_now(&c, true, t0 + 210) == 3600 - 100);   /* the offset falls behind as time passes */
    /* A console time from before the switch (read by another thread just before it): the anchor, not earlier. */
    assert(rd(t0 + 5) == g + 100);   /* never below what was handed out */

    /* Monotonic over a long run at 1.5x and 3x, one read per console second, and every frame's read of the same second. */
    int64_t last = rd(t0 + 210);
    o2n_s2_rate_set(&c, t0 + 210, 150);
    for (int64_t t = t0 + 210; t <= t0 + 210 + 3 * 86400; ++t) {
        int64_t v = rd(t);
        assert(v >= last && v - last <= 1);   /* forward by a second at most: never the game's "time skipped" (> 600 s) */
        last = v;
    }
    /* A day of game time took 1.5 days of console time. */
    assert(last - (g + 100) == 3 * 86400 * 100 / 150);
    int64_t t = t0 + 210 + 3 * 86400;
    o2n_s2_rate_set(&c, t, 300);
    assert(rd(t) == last && rd(t + 3) == last + 1 && rd(t + 300) == last + 100);
    last = last + 100;
    t += 300;

    /* Off (the slider at Game's own, Testing off, the title, Link Play): the time reached stays, normal speed from there. */
    g = o2n_s2_rate_set(&c, t, 100);
    assert(g == last && o2n_s2_rate_percent(&c) == 100 && rd(t) == last && rd(t + 1) == last + 1 && rd(t + 60) == last + 60);
    assert(o2n_s2_rate_offset_now(&c, true, t + 60) == last - t);   /* the difference built up is the offset now */
    assert(rd(t - 2) == last);   /* a console time read just before the switch does not go back either */
    last += 60;
    t += 60;

    /* Off again while off, on again: still no jump. */
    assert(o2n_s2_rate_set(&c, t, 100) == last && rd(t) == last);
    assert(o2n_s2_rate_set(&c, t, 200) == last && rd(t + 4) == last + 2);
    last += 2;
    t += 4;

    /* A time travel (the Time tab, Time of day) while slower: a deliberate jump, the speed stays; the game reloads after it. */
    o2n_s2_rate_offset(&c, 7200, true, t);
    assert(o2n_s2_rate_percent(&c) == 200 && rd(t) == t + 7200 && rd(t + 10) == t + 7205);
    /* Back to real time going back (only the Time tab asks that, and it saves and reloads): allowed, the high mark starts again. */
    o2n_s2_rate_offset(&c, 0, true, t + 10);
    assert(rd(t + 10) == t + 10 && rd(t + 12) == t + 11);
    /* A travel without a console time cannot anchor a slower clock: normal speed (the mods ask again). */
    o2n_s2_rate_offset(&c, 100, false, 0);
    assert(o2n_s2_rate_percent(&c) == 100 && rd(t + 20) == t + 120);
    /* Out of range speeds are capped. */
    o2n_s2_rate_set(&c, t + 20, 5000);
    assert(o2n_s2_rate_percent(&c) == O2N_S2_RATE_MAX);
    o2n_s2_rate_set(&c, t + 20, 100);

    /* Normal speed, a reader with a later console time than the switch's (another thread, just before the switch): the slower
       clock starts from that later time, not before it. */
    {
        O2nS2Clock d = {0};
        int64_t a = o2n_s2_rate_read(&d, t0 + 5, true);   /* handed out t0 + 5 */
        assert(o2n_s2_rate_set(&d, t0 + 3, 200) == a && o2n_s2_rate_read(&d, t0 + 3, true) == a &&
               o2n_s2_rate_read(&d, t0 + 4, true) == a);   /* from t0 + 5, never t0 + 3 or t0 + 4 */
        assert(o2n_s2_rate_read(&d, t0 + 7, true) == a + 2);
    }

    /* Racing threads. */
    {
        O2nS2Clock zero = {0};
        c = zero;
        pthread_t r[3], tk, sw;
        for (int k = 0; k < 3; ++k) pthread_create(&r[k], NULL, reader, NULL);
        pthread_create(&sw, NULL, switcher, NULL);
        pthread_create(&tk, NULL, ticker, NULL);
        pthread_join(tk, NULL);
        pthread_join(sw, NULL);
        for (int k = 0; k < 3; ++k) pthread_join(r[k], NULL);
    }

    puts("clock_rate: all passed");
    return 0;
}
