// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// PKP2NX Fan: a small program in the background that sets the speed of the console's fan by the temperature of its chip. It is only
// there when the player chose a fan speed in the PKP2NX app (Extras, Fan), which puts it on the SD card, starts it and takes it away.
// It asks the console's own services for the temperature and the fan (ts, fan), so what the console does by itself when it gets too
// hot stays as it is. The choice is read once, at the start: the app starts the program again after a change.
#include "curve.h"

#include <stdio.h>
#include <switch.h>

#define SETTINGS "sdmc:/atmosphere/contents/00FF0000504B4650/fan.ini"
#define TICK_NS 500000000ll
#define BLIND_TICKS 6 /* 3 seconds without a temperature */

u32 __nx_applet_type = AppletType_None;
u32 __nx_fs_num_sessions = 1;

static int g_choice = 1;

void __libnx_initheap(void)
{
    extern void *fake_heap_start, *fake_heap_end;
    static u8 heap[0x8000];
    fake_heap_start = heap;
    fake_heap_end = heap + sizeof heap;
}

static void read_choice(void)
{
    if (R_FAILED(fsInitialize())) return;
    if (R_SUCCEEDED(fsdevMountSdmc())) {
        char text[128] = "";
        FILE *f = fopen(SETTINGS, "r");
        if (f) {
            text[fread(text, 1, sizeof text - 1, f)] = '\0';
            fclose(f);
        }
        g_choice = fan_choice(text);
        fsdevUnmountAll();
    }
    fsExit();
}

/* Nothing here stops the console with an error: without a service the program ends, and the fan stays the console's. */
void __appInit(void)
{
    if (R_FAILED(smInitialize())) svcExitProcess();
    if (R_SUCCEEDED(setsysInitialize())) {
        SetSysFirmwareVersion v;
        if (R_SUCCEEDED(setsysGetFirmwareVersion(&v))) hosversionSet(MAKEHOSVERSION(v.major, v.minor, v.micro));
        setsysExit();
    }
    read_choice();
    const bool ready = R_SUCCEEDED(tsInitialize()) && R_SUCCEEDED(fanInitialize());
    smExit();
    if (!ready) svcExitProcess();
}

void __appExit(void)
{
    fanExit();
    tsExit();
}

/* The chip's temperature. From system version 10 on it comes from a session of its own. */
static bool chip_temperature(TsSession *session, bool *open, float *celsius)
{
    if (hosversionBefore(10, 0, 0)) {
        s32 whole = 0;
        const bool ok = R_SUCCEEDED(tsGetTemperature(TsLocation_External, &whole));
        *celsius = (float)whole;
        return ok;
    }
    if (!*open) *open = R_SUCCEEDED(tsOpenSession(session, TsDeviceCode_LocationExternal));
    if (*open && R_SUCCEEDED(tsSessionGetTemperature(session, celsius))) return true;
    if (*open) tsSessionClose(session);
    *open = false;
    return false;
}

int main(void)
{
    FanController fan;
    if (R_FAILED(fanOpenController(&fan, 0x3D000001))) return 0;
    TsSession session;
    bool open = false;
    float level = 0.0f;
    fanControllerGetRotationSpeedLevel(&fan, &level);
    for (int blind = 0;; svcSleepThread(TICK_NS)) {
        float celsius = 0.0f;
        /* A chip that is on is never at 0 degrees. */
        if (chip_temperature(&session, &open, &celsius) && celsius > 0.0f) {
            blind = 0;
            level = fan_next(level, fan_level(g_choice, celsius));
        } else if (blind < BLIND_TICKS) {
            ++blind;
        } else {
            level = 1.0f;
        }
        fanControllerSetRotationSpeedLevel(&fan, level);
    }
}
