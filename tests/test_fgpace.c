// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/fgpace.h>
#include <stdio.h>
#include <string.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

#define PERIOD 16683350ull
#define START 5000000000ull
#define MS 1000000ull

static O2nFgpTicks ticks;
static O2nFgpace pace;
static uint64_t ticked; /* refreshes given so far */

static uint64_t refresh(uint64_t i)
{
    return START + i * PERIOD;
}

static void run_to(uint64_t i)
{
    for (; ticked <= i; ticked++) {
        o2n_fgp_tick(&ticks, refresh(ticked) + (ticked % 3) * 20000); /* woken a little late */
    }
}

static void reset(void)
{
    memset(&ticks, 0, sizeof(ticks));
    memset(&pace, 0, sizeof(pace));
    ticked = 0;
}

/* A picture that is ready `late` after refresh i. */
static void picture(bool generated, uint64_t i, uint64_t late, uint64_t shown_at)
{
    O2nFgpPic *x = o2n_fgp_begin(&pace, generated, refresh(i) + late - 8 * MS);
    x->queued = refresh(i) + late - 7 * MS;
    x->done = refresh(i) + late;
    x->told = shown_at ? refresh(shown_at) + 300000 : 0;
}

static void even_run(void)
{
    reset();
    for (uint64_t k = 0; k < 600; k++) {
        run_to(2 * k + 9);
        picture(true, 2 * k + 10, 2 * MS, 2 * k + 11);
        picture(false, 2 * k + 10, 3 * MS, 2 * k + 12);
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(1300);
    o2n_fgp_settle(&pace, &ticks);
    const O2nFgpWindow *w = &pace.w;
    CHECK(w->worked.pairs == 599 && w->worked.even == 599);
    CHECK(w->told.pairs == 599 && w->told.even == 599);
    CHECK(w->agree == 1199 && !w->differ && !w->lost && !w->untold && !w->off_grid);
    CHECK(w->ready_at[1][0] == 600 && w->ready_at[0][0] == 600);
    CHECK(w->queue_at[1][2] + w->queue_at[1][3] == 600);
    CHECK(w->gpu_least == 8 * (int64_t)MS);
    CHECK(w->delay_n == 600 && w->delay_ns / 600 > 36 * MS && w->delay_ns / 600 < 40 * MS);
}

/* Every tenth game frame comes one refresh late. */
static void late_run(void)
{
    reset();
    uint64_t at = 10;
    for (uint64_t k = 0; k < 100; k++) {
        at += k % 10 == 9 ? 3 : 2;
        run_to(at - 1);
        picture(true, at, 2 * MS, at + 1);
        picture(false, at, 2 * MS, at + 2);
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(at + 5);
    o2n_fgp_settle(&pace, &ticks);
    CHECK(pace.w.worked.pairs == 99 && pace.w.worked.even == 89);
    CHECK(pace.w.worked.real_two == 10 && !pace.w.worked.gen_long && !pace.w.worked.real_more);
    CHECK(!memcmp(&pace.w.worked, &pace.w.told, sizeof(pace.w.told)));
}

/* A generated picture that stays, and game's pictures without one. */
static void other_kinds(void)
{
    reset();
    run_to(9);
    picture(true, 10, MS, 11);
    picture(false, 11, MS, 13); /* told: one refresh later than worked out */
    picture(false, 13, MS, 14);
    picture(false, 16, MS, 17);
    o2n_fgp_break(&pace);
    o2n_fgp_break(&pace);
    picture(true, 20, MS, 21);
    picture(false, 20, MS, 22);
    run_to(40);
    o2n_fgp_settle(&pace, &ticks);
    const O2nFgpWindow *w = &pace.w;
    CHECK(pace.made == 7);
    CHECK(w->worked.pairs == 1 && w->worked.real_two == 1 && !w->worked.gen_long);
    CHECK(w->told.pairs == 1 && w->told.gen_long == 1);
    CHECK(w->worked.alone == 2 && w->worked.alone_two == 1 && w->worked.alone_late == 1);
    CHECK(w->differ == 2 && w->agree == 2);
}

/* Both pictures at one refresh, as told: the generated one was never seen. */
static void unseen_run(void)
{
    reset();
    for (uint64_t k = 0; k < 60; k++) {
        run_to(2 * k + 9);
        const bool seen = k % 3 != 0;
        picture(true, 2 * k + 10, 2 * MS, 2 * k + 11);
        picture(false, 2 * k + 10, 3 * MS, 2 * k + (seen ? 12 : 11));
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(200);
    o2n_fgp_settle(&pace, &ticks);
    const O2nFgpCounts *c = &pace.w.told;
    CHECK(c->pairs == 59 && c->gen_unseen == 20 && !c->real_unseen);
    CHECK(c->even == 39 && c->real_two == 20);
    CHECK(pace.w.worked.even == 59 && !pace.w.worked.gen_unseen);
    CHECK(pace.w.differ == 40 && !pace.w.off_grid);
}

static void missed_ticks(void)
{
    reset();
    for (uint64_t i = 0; i < 40; i++) {
        if (i % 7 != 3) {
            o2n_fgp_tick(&ticks, refresh(i));
        }
        if (i == 20) {
            o2n_fgp_tick(&ticks, refresh(i) + 50000);
        }
    }
    CHECK(ticks.n == 40 && ticks.filled == 6 && !ticks.restarts);
    CHECK(ticks.period > PERIOD - 1000 && ticks.period < PERIOD + 1000);
    for (uint64_t i = 0; i < 40; i++) {
        CHECK(ticks.at[i] + 1000 > refresh(i) && ticks.at[i] < refresh(i) + 51000);
    }
    o2n_fgp_tick(&ticks, refresh(4000)); /* the console slept */
    CHECK(ticks.restarts == 1 && ticks.n == 40 + O2N_FGP_TICKS + 1);
    /* What was asked for before the sleep does not hold up the rest. */
    ticked = 4001;
    picture(true, 39, 5 * MS, 0);
    pace.pic[0].done = 0;
    for (uint64_t k = 0; k < 40; k++) {
        run_to(4001 + 2 * k);
        picture(true, 4001 + 2 * k, MS, 0);
        picture(false, 4001 + 2 * k, MS, 0);
        o2n_fgp_settle(&pace, &ticks);
    }
    CHECK(pace.w.worked.pairs > 20 && pace.w.worked.pairs == pace.w.worked.even);
    CHECK(pace.w.lost >= 1 && pace.w.untold > 20 && !pace.w.told.pairs);
}

static void history(void)
{
    struct __attribute__((packed)) {
        int32_t head[2];
        struct __attribute__((packed)) { uint64_t frame; int64_t q, s; uint32_t state; } e[8];
    } r;
    O2nFgpHistory h[O2N_FGP_HISTORY];
    uint32_t n;
    reset();
    run_to(9);
    for (uint64_t k = 0; k < 4; k++) {
        picture(true, 10 + 2 * k, MS, 0);
        picture(false, 10 + 2 * k, 2 * MS, 0);
    }
    memset(&r, 0, sizeof(r));
    r.head[1] = 8;
    for (uint32_t i = 0; i < 8; i++) {
        const O2nFgpPic *x = o2n_fgp_pic(&pace, 7 - i);
        r.e[i].frame = 100 - i;
        r.e[i].q = (int64_t)x->queued + 100000;
        r.e[i].s = i > 1 ? (int64_t)refresh(18 - i) : 0;
        r.e[i].state = 3;
    }
    CHECK(o2n_fgp_history_read(&r, sizeof(r), h, &n) && n == 8 && h[2].frame == 98 && h[2].state == 3);
    CHECK(o2n_fgp_history_take(&pace, h, n));
    CHECK(!o2n_fgp_pic(&pace, 7)->told && !o2n_fgp_pic(&pace, 6)->told);
    CHECK(o2n_fgp_pic(&pace, 5)->told == refresh(16) && o2n_fgp_pic(&pace, 0)->told == refresh(11));
    /* The newest of ours is not in the history yet. */
    picture(true, 18, MS, 0);
    pace.pic[5].told = 0;
    CHECK(o2n_fgp_history_take(&pace, h, n) && pace.pic[5].told == refresh(16));
    CHECK(!pace.pic[8].told);
    /* Times of something else, and replies that are no history. */
    for (uint32_t i = 0; i < n; i++) {
        h[i].queued = 0;
    }
    CHECK(!o2n_fgp_history_take(&pace, h, n));
    CHECK(!o2n_fgp_history_read(&r, 100, h, &n) && !n);
    r.head[0] = -22;
    CHECK(!o2n_fgp_history_read(&r, sizeof(r), h, &n));
    r.head[0] = 0;
    r.e[3].frame = 7;
    CHECK(!o2n_fgp_history_read(&r, sizeof(r), h, &n));
    r.e[3].q = 0; /* the places from there on are not used yet */
    CHECK(o2n_fgp_history_read(&r, sizeof(r), h, &n) && n == 3);
    r.e[0].q = 0;
    CHECK(!o2n_fgp_history_read(&r, sizeof(r), h, &n) && !n);
    CHECK(!o2n_fgp_history_read(&r, 4, h, &n));
}

/* Three replies of a V1, 232 bytes each; the log has their first 26 words. */
static void history_console(void)
{
    static const struct { uint64_t now; uint32_t word[26], count; } k_reply[3] = {
        {60555418462447u, {0, 8, 3, 0, 0x28322040, 0x3713, 0, 0, 2, 2, 0, 0x1da2e71e, 0x3712,
                           0x1ecb589b, 0x3712, 3, 1, 0, 0xfd6e478b, 0x3711, 0xfe02e9e0, 0x3711,
                           3, 0, 0, 0}, 3},
        {60555484531770u, {0, 8, 5, 0, 0x2c2309e8, 0x3713, 0, 0, 2, 4, 0, 0x2a276a54, 0x3713,
                           0x2b03d6f5, 0x3713, 3, 3, 0, 0x28322040, 0x3713, 0x29087e96, 0x3713,
                           3, 2, 0, 0x1da2e71e}, 3},
        {60555551425468u, {0, 8, 7, 0, 0x301ed3fc, 0x3713, 0, 0, 2, 6, 0, 0x2e218a62, 0x3713,
                           0x2efd9527, 0x3713, 3, 5, 0, 0x2c2309e8, 0x3713, 0x2d009462, 0x3713,
                           3, 4, 0, 0x2a276a54}, 3},
    };
    for (uint32_t i = 0; i < 3; i++) {
        uint32_t reply[58] = {0};
        O2nFgpHistory h[O2N_FGP_HISTORY];
        uint32_t n;
        /* The fourth picture's words are cut off in the log: left out here. */
        memcpy(reply, k_reply[i].word, 23 * sizeof(uint32_t));
        CHECK(o2n_fgp_history_read(reply, sizeof(reply), h, &n) && n == k_reply[i].count);
        CHECK(h[0].frame == 2 * i + 3 && h[0].state == 2 && !h[0].shown && h[1].state == 3);
        CHECK(k_reply[i].now - (uint64_t)h[0].queued < MS);
        for (uint32_t k = 1; k < 3; k++) {
            CHECK(h[k].shown - h[k].queued > 9 * (int64_t)MS);
            CHECK(h[k].shown - h[k].queued < 20 * (int64_t)MS);
        }
    }
}

/* Game's frame k: presented 1 ms after refresh 2k + 10, the GPU ends it 20 ms
   later, a first picture takes 3 ms more, the game's behind it 1 ms. */
static void frame(uint64_t k, bool generated)
{
    const uint64_t asked = refresh(2 * k + 10) + 1 * MS, drawn = asked + 20 * MS;
    if (generated) {
        O2nFgpPic *g = o2n_fgp_begin(&pace, true, asked);
        g->drawn = drawn;
        g->queued = asked + MS;
        g->done = drawn + 3 * MS;
    }
    O2nFgpPic *x = o2n_fgp_begin(&pace, false, asked);
    x->drawn = drawn;
    x->queued = asked + MS;
    x->done = drawn + (generated ? 4 : 3) * MS;
}

/* Works out what it can, and the display queue tells the same, or `earlier`
   refreshes less. */
static void settle_told(uint64_t earlier)
{
    o2n_fgp_settle(&pace, &ticks);
    for (uint64_t i = 0; i < pace.made; i++) {
        O2nFgpPic *x = o2n_fgp_pic(&pace, i);
        if (x && x->land && !x->told) {
            x->told = refresh(x->land - earlier) + 300000;
        }
    }
    o2n_fgp_settle(&pace, &ticks);
}

/* 50 frames behind one picture too many. */
static void full_queue(uint64_t earlier)
{
    reset();
    run_to(9);
    picture(false, 11, 0, 0);
    picture(false, 11, 0, 0); /* refreshes 11 and 12, where frame 0 begins at 12 */
    pace.pic[0].asked = pace.pic[1].asked = refresh(10);
    for (uint64_t k = 0; k < 50; k++) {
        run_to(2 * k + 10);
        frame(k, true);
        settle_told(earlier);
    }
    run_to(150);
    settle_told(earlier);
}

static void split_run(void)
{
    /* Frame generation: ready 24 and 25 ms after refresh 2k + 10, so shown at
       + 2 and + 3. */
    reset();
    pace.images = 3;
    for (uint64_t k = 0; k < 50; k++) {
        run_to(2 * k + 10);
        frame(k, true);
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(150);
    o2n_fgp_settle(&pace, &ticks);
    const O2nFgpSplit *s = &pace.w.split[1];
    CHECK(s->n == 50 && !pace.w.split[0].n && s->spare[0] == 50);
    CHECK(s->frame == 50 * 20 * (int64_t)MS && s->made == 50 * 3 * (int64_t)MS);
    CHECK(s->second == 50 * (int64_t)MS);
    CHECK((uint64_t)(s->frame + s->made + s->second + s->refresh + s->order) == pace.w.delay_ns);
    CHECK(s->order > 50 * 16 * (int64_t)MS && s->order < 50 * 17 * (int64_t)MS);
    CHECK(pace.w.image_n == 97 && !pace.w.image_early);

    /* The same frames after one more picture before them: all come one refresh
       later and stay so, as pictures go at the pace they come. */
    reset();
    run_to(9);
    picture(false, 11, 0, 0);
    picture(false, 11, 0, 0); /* refreshes 11 and 12, where frame 0 begins at 12 */
    pace.pic[0].asked = pace.pic[1].asked = refresh(10);
    for (uint64_t k = 0; k < 50; k++) {
        run_to(2 * k + 10);
        frame(k, true);
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(150);
    o2n_fgp_settle(&pace, &ticks);
    CHECK(s->n == 50 && s->spare[1] == 50);
    CHECK(pace.w.worked.even == pace.w.worked.pairs);
    full_queue(0);
    const O2nFgpToldSplit *told = &pace.w.told_split[1];
    CHECK(told->n == 49 && told->spare[1] == 49);
    CHECK(pace.w.against[2] == pace.w.told_n && !pace.w.told_early && pace.w.phase_most < (int64_t)MS);
    CHECK(told->turn > 49 * 16 * (int64_t)MS && told->turn < 49 * 17 * (int64_t)MS);
    /* Worked out one refresh too late: the told times do not wait. */
    full_queue(1);
    CHECK(pace.w.split[1].spare[1] == 50 && told->n == 49 && told->spare[0] == 49);
    CHECK(pace.w.against[1] == pace.w.told_n);
    CHECK(pace.w.told_early == 1); /* the very first picture: no refresh is left before it */

    /* Without it: one picture a frame. */
    reset();
    pace.images = 3;
    for (uint64_t k = 0; k < 50; k++) {
        run_to(2 * k + 10);
        frame(k, false);
        o2n_fgp_settle(&pace, &ticks);
    }
    run_to(150);
    o2n_fgp_settle(&pace, &ticks);
    CHECK(pace.w.split[0].n == 50 && !pace.w.split[1].n && !pace.w.split[0].order);
    CHECK(pace.w.split[0].spare[0] == 50 && !pace.w.split[0].second);

    /* Done long before the picture that had its image can have left. */
    reset();
    pace.images = 3;
    run_to(9);
    for (uint32_t i = 0; i < 6; i++) {
        picture(false, 10, MS, 0);
    }
    run_to(40);
    o2n_fgp_settle(&pace, &ticks);
    CHECK(pace.w.image_n == 3 && pace.w.image_early == 3);
}

int main(void)
{
    split_run();
    even_run();
    late_run();
    other_kinds();
    missed_ticks();
    unseen_run();
    history();
    history_console();
    if (failures) {
        return 1;
    }
    puts("ok");
    return 0;
}
