// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include <switch.h>

/*
 * The last step of both console apps, once libnx has closed every service.
 *
 * The console allows an application one connection to its service manager, and gives the place
 * free a moment after the connection was closed (Atmosphere's pm:dmnt, command 65001: sessions 1
 * of 1). A HOME menu icon made by sphaira ends in a loader that connects again at once. When it
 * is too early it gets 2001-0132, and the console shows an error in place of the HOME menu.
 */

#define PLACE_FREE_NS 250000000ull

void NX_NORETURN __real___nx_exit(Result rc, LoaderReturnFn back);
void NX_NORETURN __wrap___nx_exit(Result rc, LoaderReturnFn back);

void NX_NORETURN __wrap___nx_exit(Result rc, LoaderReturnFn back)
{
    svcSleepThread(PLACE_FREE_NS);
    __real___nx_exit(rc, back);
}
