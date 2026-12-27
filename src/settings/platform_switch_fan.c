// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <switch.h>

#define FAN_PROGRAM 0x00FF0000504B4650ull

const char *o2n_ui_fan_programs(void)
{
    return "/atmosphere/contents";
}

void o2n_ui_fan_stop(void)
{
    if (R_FAILED(pmshellInitialize()))
        return;
    pmshellTerminateProgram(FAN_PROGRAM);
    pmshellExit();
}
