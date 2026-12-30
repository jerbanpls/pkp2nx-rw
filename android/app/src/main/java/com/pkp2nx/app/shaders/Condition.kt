// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.content.Context
import android.content.Intent
import android.content.IntentFilter
import android.os.BatteryManager
import android.os.PowerManager

enum class Wait { HEAT, BATTERY }

/** What the phone says of itself. heat is Android's thermal status, 0 (none) to 6 (shutdown). */
data class Condition(val battery: Int, val plugged: Boolean, val celsius: Float, val heat: Int) {

    /**
     * Whether the build has to end for now; [Pace] looks after heat short of that. [now] is what it waits for already: it goes
     * on only when things are clearly better than where it stopped, so that it does not start and stop all the time.
     */
    fun wait(now: Wait?): Wait? {
        val least = if (plugged) 10 else 20
        return when {
            celsius >= 44f || heat >= CRITICAL -> Wait.HEAT
            now == Wait.HEAT && (celsius > 40f || heat >= MODERATE) -> Wait.HEAT
            battery < least -> Wait.BATTERY
            now == Wait.BATTERY && battery < least + 5 -> Wait.BATTERY
            else -> null
        }
    }

    companion object {
        private const val MODERATE = PowerManager.THERMAL_STATUS_MODERATE
        private const val CRITICAL = PowerManager.THERMAL_STATUS_CRITICAL

        fun read(context: Context): Condition {
            val said = context.registerReceiver(null, IntentFilter(Intent.ACTION_BATTERY_CHANGED))
            fun number(name: String, other: Int) = said?.getIntExtra(name, other) ?: other
            return Condition(
                battery = 100 * number(BatteryManager.EXTRA_LEVEL, 100) / number(BatteryManager.EXTRA_SCALE, 100).coerceAtLeast(1),
                plugged = number(BatteryManager.EXTRA_PLUGGED, 0) != 0,
                celsius = number(BatteryManager.EXTRA_TEMPERATURE, 250) / 10f,
                heat = context.getSystemService(PowerManager::class.java).currentThermalStatus,
            )
        }
    }
}
