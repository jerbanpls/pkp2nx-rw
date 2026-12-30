// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import java.io.File
import java.io.IOException
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.rules.TemporaryFolder

class DumpTest {
    @get:Rule val temporary = TemporaryFolder()

    private val reader = object : Dump.Reader<File> {
        override fun list(folder: File) = folder.listFiles()!!.sortedBy { it.name }
        override fun name(entry: File) = entry.name
        override fun isFolder(entry: File) = entry.isDirectory
        override fun size(entry: File) = entry.length()
    }

    private fun write(path: String, text: String = path) = File(temporary.root, path).apply { parentFile!!.mkdirs(); writeText(text) }

    private fun paths(from: String = "") = Dump.find(reader, File(temporary.root, from)).map { it.path }

    private fun copy(items: List<Dump.Item<File>>, into: File, stopped: () -> Boolean = { false }) =
        Dump.copy(items, into, { it.inputStream() }, stopped, { _, _ -> })

    @Test fun oneDump() {
        write("exefs/main")
        write("romfs/a")
        assertEquals(listOf(""), paths())
    }

    @Test fun baseAndUpdates() {
        for (part in listOf("base", "updates/655360", "updates/720896", "updates/notes")) {
            write("$part/exefs/main")
            write("$part/romfs/a")
        }
        assertEquals(listOf("base", "updates/655360", "updates/720896"), paths())
    }

    @Test fun belowThePickedFolder() {
        write("games/Pokopia/ExeFS/main")
        write("games/Pokopia/RomFS/a")
        assertEquals(listOf(""), paths())
        assertEquals("Pokopia", Dump.find(reader, temporary.root).single().exefs.parentFile!!.name)
    }

    @Test fun noDump() {
        write("exefs/main")
        write("game.nup")
        assertTrue(paths().isEmpty())
    }

    @Test fun copyLeavesMoviesOutAndGoesOn() {
        write("romfs/sub/data.bin", "shaders")
        write("romfs/movie_asset/MV01.webm")
        val items = Dump.items(reader, File(temporary.root, "romfs"), "romfs")
        assertEquals(listOf("romfs/sub/data.bin"), items.map { it.path })
        val into = File(temporary.root, "copy")
        assertThrows(InterruptedException::class.java) { copy(items, into) { true } }
        assertFalse(File(into, "romfs/sub/data.bin").exists())
        copy(items, into)
        assertEquals("shaders", File(into, "romfs/sub/data.bin").readText())
        // What is there whole is not read again.
        Dump.copy(items, into, { throw IOException("read") }, { false }, { _, _ -> })
    }

    @Test fun shortFileIsRefused() {
        val file = write("romfs/data.bin", "short")
        val into = File(temporary.root, "copy")
        assertThrows(IOException::class.java) { copy(listOf(Dump.Item("romfs/data.bin", file, 99)), into) }
        assertFalse(File(into, "romfs/data.bin").exists())
    }
}
