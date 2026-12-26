/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The game asks for the pointer of a Joy-Con 2 once a frame, and takes it while
   two detached Joy-Cons are connected and the pointer is marked as in use. Its
   clicks it reads as buttons of that Joy-Con. All of that comes from a USB
   mouse here; without one the game is told that there is no pointer. */

#include <stddef.h>

#include "o2n/gate.h"
#include "o2n/log.h"
#include "o2n/s2only.h"
#include "o2n/usb_mouse.h"
#include "o2n/util.h"

#define KIND_RIGHT 4u         /* a pointer from the right Joy-Con */
#define THE_MOUSE 1ull        /* our one handle */
#define REST_TICKS (15ull * 19200000ull) /* this long after its last move it is in use */

typedef struct {
    uint64_t sample, buttons;
    int32_t left_x, left_y, right_x, right_y;
    uint32_t attributes, unused;
} JoyDual;
_Static_assert(sizeof(JoyDual) == 0x28, "as the SDK has it");

static uint32_t (*g_activate)(void);
static int (*g_joy_dual)(JoyDual *out, int n, const uint32_t *id);
static bool g_on;
static uint64_t g_last_use; /* a tick; 0: not used yet */
static uint64_t g_last_sample;

/* ---- the mouse ---- */

static int read_now(O2nMouse *out, int n) {
    const uint64_t at = __atomic_load_n(&g_o2n_hid_shmem, __ATOMIC_ACQUIRE);
    if (!at || !__atomic_load_n(&g_on, __ATOMIC_ACQUIRE)) return 0;
    return o2n_mouse_read((const O2nMouseLifo *)(uintptr_t)(at + O2N_MOUSE_LIFO_AT), out, n);
}

/* A mouse that rests gives the game back to the controller. */
static bool in_use(const O2nMouse *m, int n) {
    const uint64_t now = o2n_system_tick(), seen = __atomic_load_n(&g_last_sample, __ATOMIC_RELAXED);
    for (int i = 0; i < n && m[i].sample > seen; i++) {
        if (m[i].dx || m[i].dy || m[i].buttons) {
            __atomic_store_n(&g_last_use, now, __ATOMIC_RELAXED);
            break;
        }
    }
    __atomic_store_n(&g_last_sample, m[0].sample, __ATOMIC_RELAXED);
    const uint64_t last = __atomic_load_n(&g_last_use, __ATOMIC_RELAXED);
    return last && now - last < REST_TICKS;
}

/* ---- for the game ---- */

void o2n_usb_mouse_start(uint64_t activate, uint64_t joy_dual_states) {
    g_activate = (uint32_t(*)(void))(uintptr_t)activate;
    g_joy_dual = (int (*)(JoyDual *, int, const uint32_t *))(uintptr_t)joy_dual_states;
}

bool o2n_usb_mouse_possible(void) { return g_activate && g_joy_dual; }

void o2n_s2_nmouse_initialize(void *work, size_t size, int w, int h) {
    if (!o2n_usb_mouse_possible()) {
        O2N_INFO("mouse: this game's SDK lacks a function for it, so there is none");
        return;
    }
    const uint32_t rc = g_activate();
    __atomic_store_n(&g_on, rc == 0u, __ATOMIC_RELEASE);
    O2N_INFO("mouse: the game wants a pointer on %dx%d; the console's USB mouse is %s (0x%x)", w, h,
             rc ? "not available" : "asked for", rc);
}

void o2n_s2_nmouse_finalize(void) { __atomic_store_n(&g_on, false, __ATOMIC_RELEASE); }

void o2n_s2_nmouse_sources(uint32_t types) {
    O2N_INFO("mouse: the game takes pointers of the kinds 0x%x", types);
}

int o2n_s2_nmouse_handles(void *out, int n, uint32_t id) {
    static bool s_there;
    O2nMouse m;
    const bool there = out && n > 0 && read_now(&m, 1) > 0;
    if (there != __atomic_exchange_n(&s_there, there, __ATOMIC_RELAXED))
        O2N_INFO("mouse: a USB mouse is %s (player %u)", there ? "connected" : "gone", id);
    if (there) *(uint64_t *)out = THE_MOUSE;
    return there;
}

/* Without a mouse these answer as well, with nothing in it: handle 0, no states. */
bool o2n_s2_nmouse_merged(uint64_t *out) {
    if (out && !o2n_s2_nmouse_handles(out, 1, 0u)) *out = 0ull;
    return true;
}

bool o2n_s2_nmouse_types(uint32_t *out, uint64_t handle) {
    if (out) *out = handle == THE_MOUSE ? KIND_RIGHT : 0u;
    return true;
}

bool o2n_s2_nmouse_states(int *count, void *out, int n, uint64_t handle) {
    O2nMouse m[O2N_MOUSE_ENTRIES];
    if (n > O2N_MOUSE_ENTRIES) n = O2N_MOUSE_ENTRIES;
    const int got = handle == THE_MOUSE && out ? read_now(m, n) : 0;
    if (count) *count = got;
    if (!got) return true;
    const bool used = in_use(m, got);
    static bool s_used;
    if (used && !__atomic_exchange_n(&s_used, true, __ATOMIC_RELAXED))
        O2N_INFO("mouse: first used at %d, %d of 1280x720", m[0].x, m[0].y);
    for (int i = 0; i < got; i++) ((O2nPointer *)out)[i] = o2n_mouse_pointer(&m[i], used);
    return true;
}

void o2n_s2_nmouse_config(const void *config) { (void)config; }

void o2n_s2_npad_joy_dual(void *out, const uint32_t *id) {
    JoyDual *const pad = out;
    if (g_joy_dual(pad, 1, id) < 1) o2n_memset(pad, 0, sizeof(*pad));
    O2nMouse m;
    if (id && *id == 0u && read_now(&m, 1) > 0) pad->buttons |= o2n_mouse_clicks(m.buttons);
}
