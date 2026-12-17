#include <stdio.h>
#include "o2n/s2clock.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); fails++; } } while (0)

static int64_t g_console = 1700000000;
static uint32_t fake_internal(uint64_t g, int64_t *out) { (void)g; *out = g_console; return 0; }

/* The user clock path as s2only.c runs it (the net clock and now are the same). */
static uint32_t user(uint64_t g, int64_t off, int64_t *out)
{
    return o2n_s2_clock_shift(o2n_s2_clock_base(g, fake_internal, out), out, off);
}

int main(void)
{
    uint32_t code[32] = {0};
    code[0] = 0xb0004468u; code[1] = 0xf945f108u; code[2] = 0x39412108u; code[3] = 0x34000168u;
    for (int i = 4; i < 32; i++) code[i] = 0xd503201fu;
    code[10] = 0x9409684eu; /* bl at 0x556368 */
    uint64_t slot = 0, internal = 0;
    CHECK(o2n_s2_clock_decode(code, 0x556340, &slot, &internal));
    CHECK(slot == 0xde3000u + 0xbe0u);
    CHECK(internal == 0x7b04a0u);
    code[2] = 0x39412508u; /* ldrb with another offset */
    CHECK(!o2n_s2_clock_decode(code, 0x556340, &slot, &internal));
    code[2] = 0x39412108u; code[10] = 0xd503201fu;
    CHECK(!o2n_s2_clock_decode(code, 0x556340, &slot, &internal));

    uint8_t obj[96] = {0};
    uint64_t g = (uint64_t)(uintptr_t)obj;
    int64_t t = 0;
    CHECK(user(g, 0, &t) == 0x74u);  /* not ready: error, as the original */
    obj[72] = 1;
    CHECK(user(g, 0, &t) == 0 && t == g_console);          /* offset 0: console time */
    CHECK(user(g, 86400, &t) == 0 && t == g_console + 86400); /* offset N */
    CHECK(user(g, -3600, &t) == 0 && t == g_console - 3600);
    t = 5; obj[72] = 0;
    CHECK(user(g, 99, &t) == 0x74u && t == 5);             /* errors pass through unshifted */
    printf("%d failed\n", fails);
    return fails != 0;
}
