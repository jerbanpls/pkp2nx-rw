// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import java.io.File
import java.io.IOException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class KitTest {
    @get:Rule val temporary = TemporaryFolder()

    /** A file of a ustar archive, as tar writes it. */
    private fun entry(name: String, text: String, prefix: String = "", type: Char = '0'): ByteArray {
        val header = ByteArray(512)
        fun put(at: Int, value: String) = value.toByteArray().copyInto(header, at)
        put(0, name)
        put(124, "%011o".format(text.length))
        header[156] = type.code.toByte()
        put(257, "ustar")
        put(345, prefix)
        return header + text.toByteArray() + ByteArray((512 - text.length % 512) % 512)
    }

    private fun unpack(vararg entries: ByteArray, end: ByteArray = ByteArray(1024)) =
        Kit.untar((entries.fold(ByteArray(0)) { all, one -> all + one } + end).inputStream(), File(temporary.root, "kit"))

    @Test fun filesAndFolders() {
        unpack(entry("./", "", type = '5'), entry("a.txt", "one"), entry("b.txt", "x".repeat(512), prefix = "deep/er"), entry("empty", ""))
        assertEquals("one", File(temporary.root, "kit/a.txt").readText())
        assertEquals(512, File(temporary.root, "kit/deep/er/b.txt").length())
        assertEquals(0, File(temporary.root, "kit/empty").length())
    }

    @Test fun refusesWhatDoesNotBelong() {
        assertThrows(IOException::class.java) { unpack(entry("../out.txt", "no")) }
        assertFalse(File(temporary.root, "out.txt").exists())
        assertThrows(IOException::class.java) { unpack(entry("link", "", type = '2')) }
        assertThrows(IOException::class.java) { unpack(entry("cut", "text"), end = ByteArray(0)) }
    }

    @Test fun choicesStayWithANewerKit() {
        val old = temporary.newFolder("old", "games", "pokopia").apply { File(this, "local.ini").writeText("exefs = /dump") }
        val fresh = temporary.newFolder("fresh", "games", "pokopia")
        Kit.keepChoices(old.parentFile!!.parentFile!!, fresh.parentFile!!.parentFile!!)
        assertEquals("exefs = /dump", File(fresh, "local.ini").readText())
    }
}
