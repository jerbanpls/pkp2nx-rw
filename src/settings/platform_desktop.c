// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <o2n/util.h>
#include <stdlib.h>
#include <string.h>

/* The made-up console: each answer stands in an environment variable, and one
 * that is empty counts as not there. */
static const char *told(const char *name, const char *otherwise)
{
    const char *value = getenv(name);
    return value && value[0] ? value : otherwise;
}

static const char RUNNING[] = "O2N_UI_APP_TID"; /* title ID in hex */

const char *o2n_ui_root(void)
{
    return told("O2N_SD_ROOT", "./sd");
}

O2nUiApp o2n_ui_running_app(void)
{
    const char *title = told(RUNNING, NULL);
    if (!title)
        return (O2nUiApp){ .rc = 0x10f };
    return (O2nUiApp){ .pid = 81, .tid = strtoull(title, NULL, 16) };
}

/* Whoever is asked for: only one can run. */
uint32_t o2n_ui_end_app(const O2nUiApp *app)
{
    (void)app;
#ifdef _WIN32
    _putenv_s(RUNNING, "");
#else
    unsetenv(RUNNING);
#endif
    return 0;
}

/* All games have the same two icons. */
O2nUiIcon o2n_ui_icon_compare(uint64_t tid)
{
    (void)tid;
    O2nUiIcon icon = { .menu.bytes = 19498, .installed.bytes = 19498, .same = true };
    if (!strcmp(told("O2N_UI_ICON", ""), "different")) {
        icon.installed.bytes = 20864;
        icon.same = false;
    }
    return icon;
}

uint32_t o2n_ui_icon_cache_clear(void)
{
    return 0;
}

bool o2n_ui_address(uint8_t ip[4])
{
    return o2n_parse_ipv4(told("O2N_UI_ADDRESS", NULL), ip);
}

const char *o2n_ui_programs(void)
{
    return told("O2N_UI_PROGRAMS", "./sd/atmosphere/contents");
}

uint32_t o2n_ui_atmosphere(void)
{
    return (uint32_t)strtoul(told("O2N_UI_ATMOSPHERE", "0x010C03"), NULL, 16);
}

void o2n_ui_fan_stop(void)
{
}

/* In MB; without an answer there is plenty. */
uint64_t o2n_ui_memory_room(void)
{
    return strtoull(told("O2N_UI_MEMORY", "3000"), NULL, 10) << 20;
}

void o2n_ui_work_behind(void)
{
}
