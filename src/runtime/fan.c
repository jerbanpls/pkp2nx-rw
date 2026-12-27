// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Sets the console's fan by the temperature of the chip while the game runs in handheld mode (o2n/fan.h). It asks the console's
// own services (ts, fan), so what the console does by itself when it gets too hot stays as it is.
#include "o2n/fan.h"

#include <switch.h>

#include "o2n/config.h"
#include "o2n/ipc.h"
#include "o2n/log.h"

#define FAN_DEVICE 0x3D000001
#define BLIND_TICKS (3000u / O2N_FAN_TICK_MS) /* without a temperature so long, the fan goes to full speed */
#define REFUSED_TICKS (3000u / O2N_FAN_TICK_MS) /* so long without an answer of the fan: it is left to the console */
#define LOOK_TICKS (5000u / O2N_FAN_TICK_MS)  /* how often the temperature is read only for the log */

static struct {
    uint32_t choice;
    bool ready;       /* both services answer */
    FanController fan;
    TsSession sensor; /* system version 10 and later */
    bool sensing;
    uint32_t ticks, blind, refused;
    O2nFan now;
} g_fan;

/* Since the last line of the log, in thousandths; written by the tick, taken by the summary. */
static struct {
    uint32_t looks, celsius, hottest, level;
} g_seen;

static bool chip_temperature(float *celsius)
{
    if (hosversionBefore(10, 0, 0)) {
        s32 whole = 0;
        const bool ok = R_SUCCEEDED(tsGetTemperature(TsLocation_External, &whole));
        *celsius = (float)whole;
        return ok && whole > 0;
    }
    if (!g_fan.sensing)
        g_fan.sensing = R_SUCCEEDED(tsOpenSession(&g_fan.sensor, TsDeviceCode_LocationExternal));
    /* A chip that is on is never at 0 degrees. */
    if (g_fan.sensing && R_SUCCEEDED(tsSessionGetTemperature(&g_fan.sensor, celsius)))
        return *celsius > 0.0f;
    if (g_fan.sensing) tsSessionClose(&g_fan.sensor);
    g_fan.sensing = false;
    return false;
}

static void note(float celsius)
{
    const uint32_t t = (uint32_t)(celsius * 1000.0f);
    __atomic_fetch_add(&g_seen.celsius, t, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_seen.level, (uint32_t)(g_fan.now.level * 1000.0f), __ATOMIC_RELAXED);
    if (t > __atomic_load_n(&g_seen.hottest, __ATOMIC_RELAXED))
        __atomic_store_n(&g_seen.hottest, t, __ATOMIC_RELAXED);
    __atomic_fetch_add(&g_seen.looks, 1, __ATOMIC_RELAXED);
}

void o2n_fan_open(uint32_t choice)
{
    g_fan.choice = choice < O2N_FAN_CHOICES ? choice : O2N_FAN_CONSOLE;
    Result rc = tsInitialize();
    if (R_SUCCEEDED(rc)) rc = fanInitialize();
    if (R_SUCCEEDED(rc)) rc = fanOpenController(&g_fan.fan, FAN_DEVICE);
    if (R_SUCCEEDED(rc)) rc = fanControllerGetRotationSpeedLevel(&g_fan.fan, &g_fan.now.level);
    float celsius = 0.0f;
    g_fan.ready = R_SUCCEEDED(rc) && chip_temperature(&celsius);
    if (!g_fan.ready) {
        O2N_ERR("fan: left to the console, as its services do not answer (0x%x)", rc);
        return;
    }
    O2N_INFO("fan: %s; at boot the chip has %u C and the fan turns at %u %%",
             o2n_setting_word(O2N_WORDS_FAN, (int)g_fan.choice), (unsigned)celsius,
             (unsigned)(g_fan.now.level * 100.0f));
}

void o2n_fan_tick(void)
{
    const bool ours = g_fan.choice != O2N_FAN_CONSOLE && !o2n_ipc_docked();
    if (!g_fan.ready || (g_fan.ticks++ % LOOK_TICKS && !ours)) return;
    float celsius = 0.0f;
    const bool known = chip_temperature(&celsius);
    if (!ours) {
        if (known && R_SUCCEEDED(fanControllerGetRotationSpeedLevel(&g_fan.fan, &g_fan.now.level))) note(celsius);
        return;
    }
    if (known) {
        g_fan.blind = 0;
        o2n_fan_step(&g_fan.now, g_fan.choice, celsius);
        note(celsius);
    } else if (g_fan.blind < BLIND_TICKS && ++g_fan.blind == BLIND_TICKS) {
        O2N_ERR("fan: no temperature for %u ms: full speed until there is one", BLIND_TICKS * O2N_FAN_TICK_MS);
        g_fan.now.level = 1.0f;
    }
    g_fan.refused = R_SUCCEEDED(fanControllerSetRotationSpeedLevel(&g_fan.fan, g_fan.now.level)) ? 0 : g_fan.refused + 1;
    if (g_fan.refused == REFUSED_TICKS) {
        O2N_ERR("fan: it does not take our speeds: left to the console");
        fanControllerClose(&g_fan.fan);
        g_fan.ready = false;
    }
}

void o2n_fan_log(void)
{
    const uint32_t looks = __atomic_exchange_n(&g_seen.looks, 0, __ATOMIC_RELAXED);
    const uint32_t celsius = __atomic_exchange_n(&g_seen.celsius, 0, __ATOMIC_RELAXED);
    const uint32_t level = __atomic_exchange_n(&g_seen.level, 0, __ATOMIC_RELAXED);
    const uint32_t hottest = __atomic_exchange_n(&g_seen.hottest, 0, __ATOMIC_RELAXED);
    if (!looks) return;
    O2N_INFO("frame pacing: chip %u.%u C on average, %u.%u at most; fan %u %% on average (fan %s)",
             celsius / looks / 1000u, celsius / looks % 1000u / 100u, hottest / 1000u, hottest % 1000u / 100u,
             level / looks / 10u, o2n_setting_word(O2N_WORDS_FAN, (int)g_fan.choice));
}
