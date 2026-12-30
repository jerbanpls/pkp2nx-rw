// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import org.junit.Assert.assertEquals
import org.junit.Test

class PaceTest {
    private val minute = 60_000L
    private val pace = Pace(cores = 8, changed = 0)

    @Test fun startsWithHalfTheCoresAndNeverRunsMore() {
        assertEquals(4, pace.allowed)
        assertEquals(4, pace.look(0, 60 * minute))
        assertEquals(1, Pace(cores = 1, changed = 0).allowed)
    }

    @Test fun oneFewerAtATimeWhileItIsHot() {
        assertEquals(4, pace.look(2, minute))
        assertEquals(3, pace.look(2, 2 * minute))
        assertEquals(3, pace.look(2, 3 * minute))
        assertEquals(2, pace.look(2, 4 * minute))
        assertEquals(1, pace.look(2, 6 * minute))
        assertEquals(1, pace.look(2, 60 * minute))
    }

    @Test fun staysWhereItIsJustWarm() = assertEquals(4, pace.look(1, 60 * minute))

    @Test fun noneWhenTooHotAndOneFewerAfterwards() {
        assertEquals(0, pace.look(3, 1000))
        assertEquals(0, pace.look(2, 2000))
        assertEquals(3, pace.look(1, 3000))
    }

    @Test fun oneMoreAfterAWhileWithoutHeat() {
        pace.look(3, 0)
        pace.look(0, 0)
        assertEquals(3, pace.look(0, 2 * minute))
        assertEquals(4, pace.look(0, 3 * minute))
    }
}
