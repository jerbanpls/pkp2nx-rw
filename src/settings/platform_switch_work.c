// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <malloc.h>
#include <switch.h>
#include <unistd.h>

extern char *fake_heap_end; /* libnx: where the C library's heap may grow to */

uint64_t o2n_ui_memory_room(void)
{
    /* The app has taken all the memory it may have; the system would say that none is left. */
    const char *const top = sbrk(0);
    const uint64_t unused = fake_heap_end > top ? (uint64_t)(fake_heap_end - top) : 0;
    return unused + (uint64_t)mallinfo().fordblks;
}

void o2n_ui_work_behind(void)
{
    /* A new thread has the core and the priority of the one that draws, which would then wait for
       it: threads of one priority do not interrupt each other. */
    svcSetThreadPriority(CUR_THREAD_HANDLE, 0x3B);
    svcSetThreadCoreMask(CUR_THREAD_HANDLE, 1, 1u << 1);
}
