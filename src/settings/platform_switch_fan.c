// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
#include "platform.h"
#include <switch.h>

#define FAN_PROGRAM 0x00FF0000504B4650ull /* src/fan/fan.json */

static Result chip_temperature(float *celsius)
{
    Result rc = tsInitialize();
    if (R_FAILED(rc))
        return rc;
    if (hosversionBefore(10, 0, 0)) {
        s32 whole = 0;
        rc = tsGetTemperature(TsLocation_External, &whole);
        *celsius = (float)whole;
    } else {
        TsSession session;
        rc = tsOpenSession(&session, TsDeviceCode_LocationExternal);
        if (R_SUCCEEDED(rc)) {
            rc = tsSessionGetTemperature(&session, celsius);
            tsSessionClose(&session);
        }
    }
    tsExit();
    return rc;
}

static Result fan_level(float *level)
{
    Result rc = fanInitialize();
    if (R_FAILED(rc))
        return rc;
    FanController fan;
    rc = fanOpenController(&fan, 0x3D000001);
    if (R_SUCCEEDED(rc)) {
        rc = fanControllerGetRotationSpeedLevel(&fan, level);
        fanControllerClose(&fan);
    }
    fanExit();
    return rc;
}

O2nUiFan o2n_ui_fan_now(void)
{
    O2nUiFan now = { .rc = 0 };
    now.rc = chip_temperature(&now.celsius);
    if (!now.rc)
        now.rc = fan_level(&now.level);
    return now;
}

const char *o2n_ui_fan_programs(void)
{
    return "/atmosphere/contents";
}

uint32_t o2n_ui_fan_start(void)
{
    Result rc = pmshellInitialize();
    if (R_FAILED(rc))
        return rc;
    const NcmProgramLocation at = { .program_id = FAN_PROGRAM, .storageID = NcmStorageId_None };
    u64 process;
    rc = pmshellLaunchProgram(0, &at, &process);
    pmshellExit();
    return rc;
}

void o2n_ui_fan_stop(void)
{
    if (R_FAILED(pmshellInitialize()))
        return;
    pmshellTerminateProgram(FAN_PROGRAM);
    pmshellExit();
}
