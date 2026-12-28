// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <switch.h>

#define FAN_PROGRAM 0x00FF0000504B4650ull

const char *o2n_ui_programs(void)
{
    return "/atmosphere/contents";
}

uint32_t o2n_ui_atmosphere(void)
{
    u64 version = 0;
    if (R_FAILED(splInitialize()))
        return 0;
    const Result rc = splGetConfig((SplConfigItem)65000, &version); /* Atmosphere's own item */
    splExit();
    return R_SUCCEEDED(rc) ? (uint32_t)(version >> 40) : 0;
}

void o2n_ui_fan_stop(void)
{
    if (R_FAILED(pmshellInitialize()))
        return;
    pmshellTerminateProgram(FAN_PROGRAM);
    pmshellExit();
}
