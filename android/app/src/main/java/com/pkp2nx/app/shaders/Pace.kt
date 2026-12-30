// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.os.PowerManager

/**
 * How many of the build's programs may run at once, by the phone's heat, so that it works steadily instead of at full speed
 * and then not at all: one fewer while it gets hot, none when it is too hot, one more after a while without heat.
 * The engine reads the number from a file (tools/host/o2n_guard.py, O2N_JOBS_FILE).
 */
class Pace(cores: Int, private var changed: Long) {
    private val most = (cores / 2).coerceAtLeast(1)
    private var before = most
    var allowed = most
        private set

    /** [heat] is Android's thermal status, [now] a clock in milliseconds. */
    fun look(heat: Int, now: Long): Int {
        val gone = now - changed
        val next = when {
            allowed == 0 -> if (heat <= PowerManager.THERMAL_STATUS_LIGHT) (before - 1).coerceAtLeast(1) else 0
            heat >= PowerManager.THERMAL_STATUS_SEVERE -> 0
            heat == PowerManager.THERMAL_STATUS_MODERATE && gone >= SLOWER_AFTER -> (allowed - 1).coerceAtLeast(1)
            heat == PowerManager.THERMAL_STATUS_NONE && gone >= FASTER_AFTER -> (allowed + 1).coerceAtMost(most)
            else -> allowed
        }
        if (next != allowed) {
            before = allowed
            allowed = next
            changed = now
        }
        return allowed
    }

    companion object {
        const val SLOWER_AFTER = 2 * 60_000L
        const val FASTER_AFTER = 3 * 60_000L
    }
}
