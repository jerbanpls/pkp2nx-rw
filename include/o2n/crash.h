/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Copyright (C) 2026 PKP2NX contributors */

/* The launcher's main thread, as crash reports (crash.c) know it. */

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* The calling thread is the launcher's main thread: first thing in main(). */
void o2n_launcher_thread_note(void);
/* Whether the kernel's thread id is that one's. False before the note. */
bool o2n_launcher_thread_is(uint64_t id);

/* That thread faulted and the process is about to end: writes what is known
   (boot.c). */
void o2n_on_launcher_crash(void);
