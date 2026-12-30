// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import java.io.File
import java.io.IOException
import java.io.InputStream

/** The finished pack, and its way to the SD card or another folder. */
object Pack {
    /** Where the console looks for it, from the top of the SD card. */
    val PLACE = listOf("switch", "pkp2nx", "games", "pokopia")
    const val MAIN = "shaders.pack"
    private val OURS = Regex("""shaders\.(\d+\.|fix\.)?pack|shaders\.(gsfold|sbuf)""")

    /** The files of the pack in the output folder, the way the desktop app copies them. */
    fun files(output: File): List<File> {
        val main = output.walkTopDown().filter { it.name == MAIN }.maxByOrNull { it.lastModified() } ?: return emptyList()
        return main.parentFile!!.listFiles { file -> OURS.matches(file.name) }!!.sortedBy { it.name }
    }

    /**
     * The folders still to open or make below the picked one. The card's top is what one would pick, but Android may refuse that
     * and allow only a folder on it, so one of the path's own folders counts from there.
     */
    fun below(picked: String): List<String> {
        val at = PLACE.indexOf(picked.lowercase())
        return if (at < 0) PLACE else PLACE.drop(at + 1)
    }

    fun save(files: List<File>, folder: PickedFolder, stopped: () -> Boolean, progress: (Long, Long) -> Unit) {
        val target = below(folder.top.name).fold(folder.top) { at, name -> folder.child(at, name) ?: folder.makeFolder(at, name) }
        val total = files.sumOf { it.length() }
        var done = 0L
        val there = folder.list(target).filterNot { it.folder }
        // What a stopped copy left, and parts and fixes of an older pack, which the console would still read.
        there.filter { old -> old.name.endsWith(PART) || OURS.matches(old.name) && files.none { it.name == old.name } }.forEach(folder::delete)
        val buffer = ByteArray(1 shl 20)
        for (file in files) {
            val old = there.firstOrNull { it.name == file.name }
            if (old != null && old.size == file.length() && folder.read(old).use { same(it, file) }) {
                done += file.length()
                progress(done, total)
                continue
            }
            val fresh = folder.makeFile(target, file.name + PART)
            file.inputStream().use { input ->
                folder.write(fresh).use { output ->
                    while (true) {
                        if (stopped()) {
                            folder.delete(fresh)
                            throw InterruptedException()
                        }
                        val count = input.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                        done += count
                        progress(done, total)
                    }
                }
            }
            if (folder.size(fresh) != file.length()) throw IOException("${file.name} was not written whole")
            old?.let(folder::delete)
            folder.rename(fresh, file.name)
        }
    }

    private const val PART = ".part"

    /** Whether the stream has just what the file has. Reading a card is much faster than writing it. */
    fun same(there: InputStream, file: File): Boolean = file.inputStream().use { ours ->
        val a = ByteArray(1 shl 20)
        val b = ByteArray(1 shl 20)
        var equal = true
        do {
            val count = fill(ours, a)
            // The rest of both buffers is from the round before, and was equal then.
            equal = equal && fill(there, b) == count && a.contentEquals(b)
        } while (equal && count == a.size)
        equal
    }

    private fun fill(input: InputStream, into: ByteArray): Int {
        var at = 0
        while (at < into.size) {
            val count = input.read(into, at, into.size - at)
            if (count < 0) break
            at += count
        }
        return at
    }
}
