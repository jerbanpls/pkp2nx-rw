// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

/** The time left of a copy, and when to show it: at most twice a second. */
class Clock(private val now: () -> Long = System::currentTimeMillis) {
    private val began = now()
    private var first = -1L
    private var shown = 0L

    fun due(last: Boolean): Boolean {
        if (!last && now() - shown < 500) return false
        shown = now()
        return true
    }

    /** In the engine's words (engine_core.py, time_left_text); "" until there is something to go by. */
    fun left(done: Long, total: Long): String {
        if (first < 0) first = done // what was there before says nothing about the speed
        val gone = now() - began
        if (gone < 5000 || done <= first) return ""
        val minutes = ((total - done) * (gone / 1000.0) / (done - first) / 60).toLong()
        return if (minutes < 1) "less than a minute left" else "about $minutes min left"
    }
}
