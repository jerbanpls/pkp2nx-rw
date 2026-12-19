/* Percentile math of the frame-time histogram (include/o2n/frametimes.h).
   Build: clang++ -fsanitize=address,undefined -Iinclude -x c++ tests/test_frametimes.c
   (also builds as C). Run with no arguments. */
#include <o2n/frametimes.h>

#include <stdio.h>
#include <string.h>

static int fails;
#define CHECK(c)                                                                         \
    do {                                                                                 \
        if (!(c)) {                                                                      \
            printf("FAIL line %d: %s\n", __LINE__, #c);                                  \
            fails++;                                                                     \
        }                                                                                \
    } while (0)

static O2nFrameHist h;

static void reset(void) { memset(&h, 0, sizeof(h)); }
static void add_ms(double ms, int times)
{
    while (times-- > 0) {
        o2n_ft_add(&h, (uint64_t)(ms * 1e6));
    }
}

int main(void)
{
    char t[96];
    /* empty */
    reset();
    CHECK(o2n_ft_low_us(&h, 10) == 0 && o2n_ft_low_fps10(&h, 1) == 0);
    o2n_ft_text(&h, t, sizeof(t));
    CHECK(strcmp(t, "1% low n/a, 0.1% low n/a") == 0);

    /* one frame of 33.3 ms: bin 133, upper edge 33.5 ms, 29.8 fps */
    reset();
    add_ms(33.3, 1);
    CHECK(o2n_ft_low_us(&h, 10) == 33500 && o2n_ft_low_us(&h, 1) == 33500);
    CHECK(o2n_ft_low_fps10(&h, 10) == 298);

    /* 100 frames: 99 of 16 ms and 1 of 100 ms. 1%: rank ceil(99) = 99 is
       still a 16 ms frame; 0.1%: rank ceil(99.9) = 100 is the 100 ms frame. */
    reset();
    add_ms(16.0, 99);
    add_ms(100.0, 1);
    CHECK(o2n_ft_low_us(&h, 10) == 16250);
    CHECK(o2n_ft_low_us(&h, 1) == 100250);
    CHECK(o2n_ft_low_fps10(&h, 1) == 99); /* 9.97 fps -> 99 tenths */

    /* 1000 frames: 989 of 20 ms, 11 of 50 ms: 1% rank 990 is a 50 ms frame */
    reset();
    add_ms(20.0, 989);
    add_ms(50.0, 11);
    CHECK(o2n_ft_low_us(&h, 10) == 50250);
    CHECK(o2n_ft_low_us(&h, 1) == 50250);
    reset();
    add_ms(20.0, 990);
    add_ms(50.0, 10);
    CHECK(o2n_ft_low_us(&h, 10) == 20250); /* rank 990 is the last 20 ms frame */
    CHECK(o2n_ft_low_us(&h, 1) == 50250);  /* rank 999 */

    /* overflow: 250 ms and longer count as exactly 250 ms */
    reset();
    add_ms(250.0, 1);
    add_ms(9000.0, 1);
    CHECK(h.bin[O2N_FT_BINS] == 2);
    CHECK(o2n_ft_low_us(&h, 10) == 250000 && o2n_ft_low_fps10(&h, 10) == 40);
    /* bin boundaries: 0.25 ms is bin 1, 249.99 ms is the last real bin */
    reset();
    o2n_ft_add(&h, 249999999ull);
    CHECK(h.bin[999] == 1);
    o2n_ft_add(&h, 250000ull);
    CHECK(h.bin[1] == 1);

    /* steady 60 fps */
    reset();
    add_ms(16.667, 600);
    o2n_ft_text(&h, t, sizeof(t));
    CHECK(strcmp(t, "1% low 59.7 fps, 0.1% low 59.7 fps") == 0);

    puts(fails ? "frametimes: FAILED" : "frametimes: ok");
    return fails != 0;
}
