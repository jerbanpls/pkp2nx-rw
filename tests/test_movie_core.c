// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/movie_core.h>
#include <stdio.h>
static unsigned failures;
#define CHECK(c) do{if(!(c)){fprintf(stderr,"%d: %s\n",__LINE__,#c);++failures;}}while(0)

static O2nMvCore c;
static O2nMvJob job;

static void begin(int outputs)
{
    o2n_mv_init(&c, 64, outputs);
    o2n_mv_run(&c, true);
}

static O2nMvSent send(int32_t in, int32_t off, int32_t size, int64_t pts, uint32_t flags)
{
    return o2n_mv_send(&c, &(O2nMvPacket){.in = in, .off = off, .size = size, .flags = flags, .pts = pts});
}

/* Takes every input there is: each at most once, and `want` of them. */
static void get_all(int want)
{
    bool seen[O2N_MV_NIN] = {false};
    int n = 0;
    for (O2nMvInput got; n <= O2N_MV_NIN && (got = o2n_mv_get_input(&c, 1)).idx >= 0; n++) {
        CHECK(got.idx < O2N_MV_NIN && !seen[got.idx]);
        seen[got.idx] = true;
    }
    CHECK(n == want);
}

static int free_inputs(void)
{
    int n = 0;
    for (int i = 0; i < O2N_MV_NIN; i++) n += c.in[i].where == O2N_MV_FREE;
    return n;
}

static void packets_and_pictures(void)
{
    o2n_mv_init(&c, 64, 2);
    CHECK(o2n_mv_get_input(&c, 1).idx == -1);
    o2n_mv_run(&c, true);
    O2nMvInput in = o2n_mv_get_input(&c, 1);
    CHECK(in.idx == 0 && in.left == 3 && !in.again);
    CHECK(send(0, 60, 5, 0, 0) == O2N_MV_REFUSED && !c.kick);
    CHECK(send(0, 4, 8, 17, 0) == O2N_MV_ACCEPTED && c.kick);
    CHECK(send(0, 4, 8, 17, 0) == O2N_MV_REFUSED);
    c.kick = false;
    CHECK(o2n_mv_waiting(&c) == 1 && o2n_mv_take(&c, &job));
    CHECK(job.packet.in == 0 && job.packet.pts == 17 && !o2n_mv_waiting(&c));
    O2nMvNews news = o2n_mv_done(&c, &job, true);
    CHECK(news.input && news.output);
    O2nMvPicture pic = o2n_mv_get_output(&c);
    CHECK(pic.idx == 0 && pic.pts == 17 && !pic.flags && !pic.left);
    CHECK(o2n_mv_get_output(&c).idx == -1);
    CHECK(o2n_mv_release(&c, pic.idx) && !o2n_mv_release(&c, pic.idx) && !c.kick);

    /* What the client had at a reset rests a while. */
    const int32_t held = o2n_mv_get_input(&c, 2).idx;
    o2n_mv_flush(&c, 100);
    for (int j = 0; j < 3; j++) {
        in = o2n_mv_get_input(&c, 101);
        CHECK(in.idx >= 0 && in.idx != held);
    }
    in = o2n_mv_get_input(&c, 101);
    const uint64_t stale = 250000000u; /* ns: a quarter of a second */
    CHECK(in.idx == -1 && in.again == 100 + stale);
    CHECK(o2n_mv_get_input(&c, in.again).idx == held);

    /* The end, without data and without a picture. */
    CHECK(send(held, 0, 0, 33, O2N_MV_FLAG_EOS) == O2N_MV_ACCEPTED);
    CHECK(o2n_mv_get_input(&c, 300000000).idx == -1);
    CHECK(send(held, 0, 0, 0, 0) == O2N_MV_REFUSED);
    CHECK(o2n_mv_take(&c, &job) && !job.packet.size);
    news = o2n_mv_done(&c, &job, false);
    CHECK(!news.input && news.output);
    pic = o2n_mv_get_output(&c);
    CHECK(pic.idx == 0 && pic.flags == O2N_MV_FLAG_EOS);
}

/* A picture that was shown is free as the next one is; not for a client that
   releases what it has shown. The worker is told if it has a packet for it. */
static void shown(bool releases)
{
    begin(2);
    o2n_mv_run(&c, false);
    CHECK(o2n_mv_get_input(&c, 1).idx == -1);
    o2n_mv_run(&c, true);
    for (int i = 0; i < 2; i++) {
        CHECK(send(i, 0, 8, i, 0) == O2N_MV_ACCEPTED && o2n_mv_take(&c, &job));
        o2n_mv_done(&c, &job, true);
    }
    o2n_mv_shown(&c, o2n_mv_get_output(&c).idx);
    if (releases) {
        CHECK(o2n_mv_release(&c, 0));
        CHECK(send(2, 0, 8, 2, 0) == O2N_MV_ACCEPTED && o2n_mv_take(&c, &job) && job.out == 0);
        o2n_mv_done(&c, &job, true);
    }
    CHECK(send(3, 0, 8, 3, 0) == O2N_MV_ACCEPTED && !o2n_mv_take(&c, &job));
    c.kick = false;
    o2n_mv_shown(&c, o2n_mv_get_output(&c).idx);
    if (releases) o2n_mv_shown(&c, o2n_mv_get_output(&c).idx);
    CHECK(c.kick == !releases && o2n_mv_take(&c, &job) == !releases);
    CHECK(c.held_max == 2);
    o2n_mv_shown(&c, 99);
}

/* An input the decoder is working on is sent once more, or is free again before
   the decoder is through: it must never be handed out twice. */
static void input_in_use_again(void)
{
    /* Sent again: accepted and decoded as well; free once, after the second. */
    begin(4);
    CHECK(o2n_mv_get_input(&c, 1).idx == 0);
    CHECK(send(0, 0, 8, 1, 0) == O2N_MV_ACCEPTED && o2n_mv_take(&c, &job));
    CHECK(send(0, 0, 8, 2, 0) == O2N_MV_ACCEPTED);
    CHECK(o2n_mv_done(&c, &job, true).input);
    get_all(3);
    CHECK(o2n_mv_take(&c, &job) && job.packet.in == 0 && job.packet.pts == 2);
    o2n_mv_done(&c, &job, true);
    get_all(1);

    /* The second is the end. */
    begin(4);
    CHECK(send(0, 0, 8, 1, 0) == O2N_MV_ACCEPTED && o2n_mv_take(&c, &job));
    CHECK(send(0, 0, 8, 2, O2N_MV_FLAG_EOS) == O2N_MV_ACCEPTED);
    o2n_mv_done(&c, &job, true);
    CHECK(free_inputs() == 3);
    CHECK(o2n_mv_take(&c, &job));
    o2n_mv_done(&c, &job, true);
    CHECK(free_inputs() == 4);

    /* Free already, then with the client already. The decoder's thread does not
       reset while it works, but it must hold even then. */
    for (int owned = 0; owned < 2; owned++) {
        begin(4);
        CHECK(send(0, 0, 8, 1, 0) == O2N_MV_ACCEPTED && o2n_mv_take(&c, &job));
        o2n_mv_flush(&c, 1);
        if (owned) CHECK(o2n_mv_get_input(&c, 1).idx == 0);
        o2n_mv_done(&c, &job, true);
        get_all(4 - owned);
    }
}

static void events(void)
{
    static O2nMvLaters l;
    O2nMvLater e;
    CHECK(o2n_mv_later_add(&l, (O2nMvLater){100, 1, O2N_MV_EV_INPUT}));
    CHECK(o2n_mv_later_add(&l, (O2nMvLater){200, 1, O2N_MV_EV_INPUT}) && l.n == 1);
    CHECK(o2n_mv_later_add(&l, (O2nMvLater){50, 2, O2N_MV_EV_OUTPUT}));
    CHECK(!o2n_mv_later_next(&l, 49, &e) && e.due == 50);
    CHECK(o2n_mv_later_next(&l, 50, &e) && e.dec == 2);
    o2n_mv_later_drop(&l, 1);
    CHECK(!l.n && !o2n_mv_later_next(&l, 500, &e) && !e.due);
    for (int i = 0; i < O2N_MV_LATER_MAX; i++)
        CHECK(o2n_mv_later_add(&l, (O2nMvLater){9, 1 + i % 2, O2N_MV_EV_OUTPUT}));
    CHECK(!o2n_mv_later_add(&l, (O2nMvLater){9, 1, O2N_MV_EV_OUTPUT}));
    o2n_mv_later_drop(&l, 1);
    CHECK(l.n == O2N_MV_LATER_MAX / 2);
}

static bool is(const O2nMvFormat *f, int w, int h)
{
    const O2nMvSize s = o2n_mv_size(f);
    return s.w == w && s.h == h;
}

static void size(void)
{
    O2nMvFormat f = {0};
    const O2nMvSize none = {0, 0}, small = {640, 360}, large = {1280, 720};
    CHECK(is(&f, 1920, 1080) && o2n_mv_size_open(&f));
    o2n_mv_size_configure(&f, small);
    CHECK(is(&f, 640, 360) && !o2n_mv_size_open(&f)); /* no key frame is asked */
    CHECK(o2n_mv_size_settle(&f) && !o2n_mv_size_settle(&f));
    o2n_mv_size_configure(&f, large);
    CHECK(is(&f, 640, 360)); /* the client's textures are made */

    /* Stop and Start again: the same movie, and nothing is told. */
    f.stopped = true;
    CHECK(!o2n_mv_size_open(&f) && !o2n_mv_size_settle(&f) && is(&f, 640, 360));
    /* With a Configure between them it is the next movie. */
    o2n_mv_size_configure(&f, large);
    CHECK(is(&f, 1280, 720) && o2n_mv_size_settle(&f));
    f.stopped = true;
    o2n_mv_size_configure(&f, none);
    CHECK(o2n_mv_size_open(&f) && is(&f, 1280, 720));
    CHECK(o2n_mv_size_offer(&f, small) && o2n_mv_size_settle(&f) && is(&f, 640, 360));

    /* After a Reset the key frame counts; without one, what there was. */
    f.stopped = false;
    o2n_mv_size_anew(&f);
    CHECK(o2n_mv_size_open(&f) && o2n_mv_size_offer(&f, large));
    CHECK(o2n_mv_size_settle(&f) && is(&f, 1280, 720));
    o2n_mv_size_anew(&f);
    CHECK(o2n_mv_size_settle(&f) && is(&f, 1280, 720));
}

int main(void)
{
    packets_and_pictures();
    shown(false);
    shown(true);
    input_in_use_again();
    events();
    size();
    if (failures) return 1;
    puts("MOVIE_CORE_PASS");
}
