// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import java.io.File
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class PackTest {
    @get:Rule val temporary = TemporaryFolder()

    @Test fun placeBelowThePickedFolder() {
        assertEquals(listOf("switch", "pkp2nx", "games", "pokopia"), Pack.below("SDCARD"))
        assertEquals(listOf("pkp2nx", "games", "pokopia"), Pack.below("Switch"))
        assertEquals(listOf("pokopia"), Pack.below("games"))
        assertEquals(emptyList<String>(), Pack.below("pokopia"))
    }

    @Test fun onlyThePacksOwnFiles() {
        val folder = temporary.newFolder("packs", "pokopia", "720896")
        for (name in listOf("shaders.pack", "shaders.1.pack", "shaders.fix.pack", "shaders.gsfold", "shaders.uam.json", "shaders.pack.tmp")) {
            File(folder, name).writeText(name)
        }
        assertEquals(listOf("shaders.1.pack", "shaders.fix.pack", "shaders.gsfold", "shaders.pack"), Pack.files(temporary.root).map { it.name })
        assertTrue(Pack.files(temporary.newFolder("none")).isEmpty())
    }

    @Test fun same() {
        val whole = ByteArray((1 shl 20) + 7) { (it * 31).toByte() }
        val file = temporary.newFile().apply { writeBytes(whole) }
        assertTrue(Pack.same(whole.inputStream(), file))
        assertFalse(Pack.same(whole.copyOf(whole.size - 1).inputStream(), file))
        whole[whole.size - 1]++
        assertFalse(Pack.same(whole.inputStream(), file))
        assertTrue(Pack.same(ByteArray(0).inputStream(), temporary.newFile()))
    }
}
