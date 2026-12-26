/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* A USB mouse on the console, given to the game as the pointer it knows: a
   Joy-Con 2 that lies on its side (nn::hid Nmouse, declared in s2only.h). */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The console's mouse as the controllers' memory has it. */
typedef struct {
    uint64_t sample;
    int32_t x, y, dx, dy, wheel_x, wheel_y; /* the position on 1280x720 */
    uint32_t buttons, attributes;
} O2nMouse;

typedef struct {
    uint64_t sample; /* the same before and after a read: it was whole */
    O2nMouse state;
} O2nMouseEntry;

#define O2N_MOUSE_ENTRIES 17
typedef struct {
    uint64_t unused, capacity, tail, count;
    O2nMouseEntry entry[O2N_MOUSE_ENTRIES];
} O2nMouseLifo;
#define O2N_MOUSE_LIFO_AT 0x3400 /* in the controllers' memory */

/* What the game reads of its pointer. */
typedef struct {
    int64_t time;
    int64_t sample;
    int32_t x, y;          /* within width and height */
    int32_t width, height;
    int32_t dx, dy;
    uint32_t buttons, attributes;
} O2nPointer;

/* The newest states first; returns how many. 0: no mouse is connected. */
int o2n_mouse_read(const O2nMouseLifo *from, O2nMouse *out, int n);
/* The same state as the game's pointer has it, in use or not. */
O2nPointer o2n_mouse_pointer(const O2nMouse *m, bool in_use);
/* The controller's buttons that the clicks stand for. */
uint64_t o2n_mouse_clicks(uint32_t buttons);

/* Once, before the game runs: the SDK's own functions, 0 for one it lacks. */
void o2n_usb_mouse_start(uint64_t activate, uint64_t joy_dual_states);
bool o2n_usb_mouse_possible(void);
