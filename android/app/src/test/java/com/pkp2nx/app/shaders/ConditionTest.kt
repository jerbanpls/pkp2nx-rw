// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import org.junit.Assert.assertEquals
import org.junit.Assert.assertNull
import org.junit.Test

class ConditionTest {
    private val fine = Condition(battery = 80, plugged = false, celsius = 30f, heat = 0)

    @Test fun goesOnWhenFine() {
        assertNull(fine.wait(null))
        assertNull(fine.wait(Wait.HEAT))
        assertNull(fine.wait(Wait.BATTERY))
    }

    @Test fun battery() {
        assertEquals(Wait.BATTERY, fine.copy(battery = 19).wait(null))
        assertNull(fine.copy(battery = 20).wait(null))
        assertEquals(Wait.BATTERY, fine.copy(battery = 24).wait(Wait.BATTERY))
        assertNull(fine.copy(battery = 25).wait(Wait.BATTERY))
        assertNull(fine.copy(battery = 15, plugged = true).wait(Wait.BATTERY))
        assertEquals(Wait.BATTERY, fine.copy(battery = 9, plugged = true).wait(null))
    }

    @Test fun heat() {
        assertNull(fine.copy(celsius = 43f).wait(null))
        assertEquals(Wait.HEAT, fine.copy(celsius = 44f).wait(null))
        assertEquals(Wait.HEAT, fine.copy(celsius = 41f).wait(Wait.HEAT))
        assertNull(fine.copy(celsius = 40f).wait(Wait.HEAT))
        assertEquals(Wait.HEAT, fine.copy(heat = 4).wait(null))
        assertNull(fine.copy(heat = 3).wait(null))
        assertEquals(Wait.HEAT, fine.copy(heat = 2).wait(Wait.HEAT))
    }
}
