// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.os.PowerManager
import java.io.File

/**
 * How many of the build's programs may run at once, by the phone's heat, so that it works steadily instead of at full speed
 * and then not at all. None while the heat is severe, then one fewer than before; one more after a while without that.
 * "Moderate" is no reason to slow down: a phone of 8 cores measured there with 2 programs already (41.6 C), and with 3 just
 * below severe (42.5 C). It begins with that many, and tries one more later. The engine reads the number from a file
 * (tools/host/o2n_guard.py, O2N_JOBS_FILE).
 */
class Pace(cores: Int, private var changed: Long) {
    val most = (cores / 2).coerceAtLeast(1)
    var allowed = (cores * 3 / 8).coerceAtLeast(1)
        private set
    private var before = allowed
    private var told = -1 // what an earlier run left in the file counts for nothing

    /** [heat] is Android's thermal status, [now] a clock in milliseconds. */
    fun look(heat: Int, now: Long): Int {
        val patience = if (heat >= PowerManager.THERMAL_STATUS_MODERATE) WARM else COOL
        val next = when {
            heat >= PowerManager.THERMAL_STATUS_SEVERE -> 0
            allowed == 0 -> (before - 1).coerceAtLeast(1)
            now - changed >= patience -> (allowed + 1).coerceAtMost(most)
            else -> allowed
        }
        if (next != allowed) {
            before = allowed
            allowed = next
            changed = now
        }
        return allowed
    }

    /** Writes the number for the engine. False if it was told already. */
    fun tell(file: File): Boolean {
        if (told == allowed) return false
        file.writeText("$allowed")
        told = allowed
        return true
    }

    companion object {
        const val WARM = 4 * 60_000L
        const val COOL = 3 * 60_000L
    }
}
