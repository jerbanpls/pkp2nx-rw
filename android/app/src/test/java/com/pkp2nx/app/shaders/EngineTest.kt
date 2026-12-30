// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Assert.assertTrue
import org.junit.Test

class EngineTest {
    @Test fun lines() {
        assertEquals(Said.Progress("compile", 5, 20, "about 1 h left"),
            Said.of("""{"t": "progress", "task": "compile", "done": 5, "total": 20, "unit": "sources", "text": "Part 3", "left": "about 1 h left"}"""))
        assertEquals(Said.Failed("running", "It runs."), Said.of("""{"t": "error", "code": "running", "text": "It runs.", "fix": ""}"""))
        assertEquals(7, (Said.of("""{"t": "result", "data": {"failed": 7}}""") as Said.Result).data.getInt("failed"))
        assertNull(Said.of("""{"t": "end", "ok": true}"""))
        assertTrue(Said.of("Traceback") is Said.Log)
    }

    @Test fun timeLeft() {
        var now = 0L
        val clock = Clock { now }
        assertEquals("", clock.left(100, 1100)) // 100 were there before
        now = 10_000
        assertEquals("about 1 min left", clock.left(200, 1100))
        now = 60_000
        assertEquals("less than a minute left", clock.left(900, 1100))
    }
}
