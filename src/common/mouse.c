/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* A USB mouse's states as the game's pointer has them: see usb_mouse.h. */

#include "o2n/usb_mouse.h"
#include "o2n/util.h"

#define CONNECTED 2u /* attribute of a mouse, and of a pointer: in use */
#define PAD_STICK_R (1ull << 5)
#define PAD_R (1ull << 7)
#define PAD_ZR (1ull << 9)

_Static_assert(sizeof(O2nMouseEntry) == 0x30 && sizeof(O2nPointer) == 0x30, "as the console has them");

int o2n_mouse_read(const O2nMouseLifo *from, O2nMouse *out, int n) {
    const uint64_t tail = __atomic_load_n(&from->tail, __ATOMIC_ACQUIRE);
    uint64_t count = __atomic_load_n(&from->count, __ATOMIC_ACQUIRE);
    if (tail >= O2N_MOUSE_ENTRIES) return 0;
    if (count > O2N_MOUSE_ENTRIES - 1u) count = O2N_MOUSE_ENTRIES - 1u; /* the oldest may be written now */
    int got = 0;
    for (uint64_t back = 0; back < count && got < n; back++) {
        const O2nMouseEntry *e = &from->entry[(tail + O2N_MOUSE_ENTRIES - back) % O2N_MOUSE_ENTRIES];
        const uint64_t before = __atomic_load_n(&e->sample, __ATOMIC_ACQUIRE);
        O2nMouse m;
        o2n_memcpy(&m, &e->state, sizeof(m));
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (before != __atomic_load_n(&e->sample, __ATOMIC_RELAXED)) continue;
        if (!(m.attributes & CONNECTED)) break;
        if (got && m.sample >= out[got - 1].sample) break; /* the list went on meanwhile */
        out[got++] = m;
    }
    return got;
}

static int32_t larger(int32_t v) { return v * 3 / 2; } /* 1280x720 to 1920x1080 */

O2nPointer o2n_mouse_pointer(const O2nMouse *m, bool in_use) {
    return (O2nPointer){.time = (int64_t)m->sample,
                        .sample = (int64_t)m->sample,
                        .x = larger(m->x),
                        .y = larger(m->y),
                        .width = 1920,
                        .height = 1080,
                        .dx = larger(m->dx),
                        .dy = larger(m->dy),
                        .buttons = m->buttons,
                        .attributes = in_use ? CONNECTED : 0u};
}

/* As a Joy-Con 2 on its side has them: R is the left button, ZR the right one. */
uint64_t o2n_mouse_clicks(uint32_t buttons) {
    return (buttons & 1u ? PAD_R : 0ull) | (buttons & 2u ? PAD_ZR : 0ull) |
           (buttons & 4u ? PAD_STICK_R : 0ull);
}
