// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class PaceTest {
    @get:Rule val folder = TemporaryFolder()
    private val pace = Pace(cores = 8, changed = 0)

    @Test fun anEarlierRunsNumberIsReplacedAtOnce() {
        val file = folder.newFile().apply { writeText("0") }
        pace.look(2, 0)
        assertTrue(pace.tell(file))
        assertEquals("3", file.readText())
        assertFalse(pace.tell(file))
        pace.look(3, 1000)
        assertTrue(pace.tell(file))
        assertEquals("0", file.readText())
    }

    @Test fun oneMoreAtMostThanItBeginsWith() {
        assertEquals(3, pace.allowed)
        assertEquals(3, pace.look(2, Pace.WARM - 1))
        assertEquals(4, pace.look(2, Pace.WARM))
        assertEquals(4, pace.look(2, 10 * Pace.WARM))
        assertEquals(4, pace.most)
        assertEquals(1, Pace(cores = 2, changed = 0).look(0, 10 * Pace.WARM))
    }

    @Test fun noneWhenTooHotAndOneFewerAfterwards() {
        assertEquals(0, pace.look(3, 1000))
        assertEquals(0, pace.look(3, 10 * Pace.WARM))
        assertEquals(2, pace.look(2, 11 * Pace.WARM))
        assertEquals(0, pace.look(3, 12 * Pace.WARM))
        assertEquals(1, pace.look(2, 12 * Pace.WARM))
        assertEquals(0, pace.look(3, 13 * Pace.WARM))
        assertEquals(1, pace.look(2, 13 * Pace.WARM))
    }

    @Test fun oneMoreAfterAWhile() {
        pace.look(3, 0)
        assertEquals(2, pace.look(2, 0))
        assertEquals(2, pace.look(2, Pace.WARM - 1))
        assertEquals(3, pace.look(2, Pace.WARM))
    }

    @Test fun soonerWhenCool() {
        pace.look(3, 0)
        pace.look(0, 0)
        assertEquals(2, pace.look(1, Pace.COOL - 1))
        assertEquals(3, pace.look(1, Pace.COOL))
    }
}
