// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
//
// Sets the console's fan by the temperature of the chip while the game runs in handheld mode (o2n/fan.h). With Console Default it does nothing at all. It asks the console's
// own services (i2c, fan), so what the console does by itself when it gets too hot stays as it is.
#include "o2n/fan.h"

#include <switch.h>

#include "o2n/config.h"
#include "o2n/ipc.h"
#include "o2n/log.h"

#define FAN_DEVICE 0x3D000001
#define BLIND_TICKS (3000u / O2N_FAN_TICK_MS) /* without a temperature so long, the fan goes to full speed */
#define REFUSED_TICKS (3000u / O2N_FAN_TICK_MS) /* so long without an answer of the fan: it is left to the console */

static struct {
    uint32_t choice;
    bool ready;       /* both services answer */
    FanController fan;
    I2cSession sensor;
    uint32_t blind, refused;
    O2nFan now;
} g_fan;

/* Since the last line of the log, in thousandths; written by the tick, taken by the summary. */
static struct {
    uint32_t looks, celsius, hottest, level;
} g_seen;

/* The sensor chip itself (TI TMP451), not the service ts: reading ts while the console goes to sleep can keep it from waking up
   (seen by others from system version 19 on; sys-clk issue 85). Register 1: the main chip in whole degrees; register 16: sixteenths,
   in the upper half. One list of commands, so that nobody else's read comes between. */
static bool chip_temperature(float *celsius)
{
    enum { SEND = 0 | I2cTransactionOption_Start << 6, RECEIVE = 1 | I2cTransactionOption_All << 6 };
    static const uint8_t reads[] = {SEND, 1, 0x01, RECEIVE, 1, SEND, 1, 0x10, RECEIVE, 1};
    uint8_t got[2] = {0};
    if (R_FAILED(i2csessionExecuteCommandList(&g_fan.sensor, got, sizeof got, reads, sizeof reads))) return false;
    *celsius = (float)got[0] + (float)(got[1] >> 4) / 16.0f;
    return got[0] > 0 && got[0] < 128; /* a chip that is on is never at 0 degrees; above 127 it is no answer */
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
    if (g_fan.choice == O2N_FAN_CONSOLE) return;
    Result rc = i2cInitialize();
    if (R_SUCCEEDED(rc)) rc = i2cOpenSession(&g_fan.sensor, I2cDevice_Tmp451);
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
    if (!g_fan.ready || o2n_ipc_docked()) return;
    float celsius = 0.0f;
    if (chip_temperature(&celsius)) {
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
