// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <o2n/usb_mouse.h>
#include <stdio.h>

static int failures;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "line %d failed %s\n", __LINE__, #expr); \
    ++failures; \
} } while (0)

static void put(O2nMouseLifo *l, uint64_t sample, int x, uint32_t attributes)
{
    l->tail = (l->tail + 1) % O2N_MOUSE_ENTRIES;
    if (l->count < O2N_MOUSE_ENTRIES) l->count++;
    l->entry[l->tail] = (O2nMouseEntry){sample, {.sample=sample, .x=x, .attributes=attributes}};
}

int main(void)
{
    O2nMouseLifo l = {.capacity = O2N_MOUSE_ENTRIES};
    O2nMouse m[O2N_MOUSE_ENTRIES];
    CHECK(o2n_mouse_read(&l, m, 16) == 0);
    for (unsigned i = 1; i <= 40; i++) put(&l, i, (int)i, 2);
    CHECK(o2n_mouse_read(&l, m, 1) == 1 && m[0].sample == 40);
    CHECK(o2n_mouse_read(&l, m, 17) == 16); // the oldest may be written meanwhile
    for (unsigned i = 0; i < 16; i++) CHECK(m[i].sample == 40 - i && m[i].x == (int)(40 - i));
    put(&l, 41, 0, 0);
    CHECK(o2n_mouse_read(&l, m, 16) == 0); // unplugged
    put(&l, 42, 5, 2);
    CHECK(o2n_mouse_read(&l, m, 16) == 1 && m[0].sample == 42); // nothing from before the plug
    l.tail = 99;
    CHECK(o2n_mouse_read(&l, m, 16) == 0);

    const O2nMouse at = {.sample=7, .x=1279, .y=719, .dx=-4, .dy=2, .buttons=1, .attributes=2};
    O2nPointer p = o2n_mouse_pointer(&at, true);
    CHECK(p.sample == 7 && p.x == 1918 && p.y == 1078 && p.width == 1920 && p.height == 1080);
    CHECK(p.dx == -6 && p.dy == 3 && p.buttons == 1 && p.attributes == 2);
    CHECK(o2n_mouse_pointer(&at, false).attributes == 0);
    CHECK(o2n_mouse_clicks(0) == 0 && o2n_mouse_clicks(8) == 0);
    CHECK(o2n_mouse_clicks(1) == 1u << 7 && o2n_mouse_clicks(2) == 1u << 9 && o2n_mouse_clicks(4) == 1u << 5);
    return failures != 0;
}
