// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import java.io.File
import java.io.InputStream

/** The player's own dump: finding it in the picked folder, and the copy of it that the tools read. */
object Dump {
    /** Not read by the build: the movies, which would only take room. */
    private val LEFT_OUT = Regex(""".*\.webm""", RegexOption.IGNORE_CASE)

    /** A folder with an exefs and a romfs in it. [path] is its place below the dump's own folder: "", "base" or "updates/<number>". */
    data class Part<E>(val path: String, val exefs: E, val romfs: E)

    /** A file of the dump; [path] is its place in the copy. */
    data class Item<E>(val path: String, val entry: E, val size: Long)

    /** How [find] and [items] look into folders, so that tests need no phone. */
    interface Reader<E> {
        fun list(folder: E): List<E>
        fun name(entry: E): String
        fun isFolder(entry: E): Boolean
        fun size(entry: E): Long
    }

    private fun <E> Reader<E>.folder(parent: E, name: String): E? = list(parent).firstOrNull { isFolder(it) && name(it).equals(name, true) }

    private fun <E> part(reader: Reader<E>, folder: E, path: String): Part<E>? {
        val inside = reader.list(folder).filter(reader::isFolder)
        fun named(name: String) = inside.firstOrNull { reader.name(it).equals(name, true) }
        return Part(path, named("exefs") ?: return null, named("romfs") ?: return null)
    }

    private fun <E> partsOf(reader: Reader<E>, root: E): List<Part<E>> {
        part(reader, root, "")?.let { return listOf(it) }
        val base = reader.folder(root, "base")?.let { part(reader, it, "base") }
        val updates = reader.folder(root, "updates")?.let(reader::list).orEmpty()
            .filter { reader.isFolder(it) && reader.name(it).all(Char::isDigit) }
            .mapNotNull { part(reader, it, "updates/${reader.name(it)}") }
        return listOfNotNull(base) + updates
    }

    /** The parts of the dump in the picked folder, or in a folder up to two levels below it. */
    fun <E> find(reader: Reader<E>, picked: E): List<Part<E>> {
        var level = listOf(picked)
        repeat(3) {
            level.forEach { folder -> partsOf(reader, folder).ifEmpty { null }?.let { return it } }
            level = level.flatMap { reader.list(it).filter(reader::isFolder) }
        }
        return emptyList()
    }

    /** Every file below [folder] that the build reads. */
    fun <E> items(reader: Reader<E>, folder: E, path: String): List<Item<E>> = reader.list(folder).flatMap { entry ->
        val place = "$path/${reader.name(entry)}"
        when {
            reader.isFolder(entry) -> items(reader, entry, place)
            LEFT_OUT.matches(place) -> emptyList()
            else -> listOf(Item(place, entry, reader.size(entry)))
        }
    }

    /** Copies what is not there yet. A file is there under its name only when all of it is. */
    fun <E> copy(items: List<Item<E>>, into: File, open: (E) -> InputStream, stopped: () -> Boolean, progress: (Long, Long) -> Unit) {
        val total = items.sumOf { it.size }
        var done = 0L
        val buffer = ByteArray(1 shl 20)
        for (item in items) {
            val target = File(into, item.path)
            if (target.isFile && target.length() == item.size) {
                done += item.size
                continue
            }
            target.parentFile?.mkdirs()
            val part = File(target.path + ".part")
            open(item.entry).use { input ->
                part.outputStream().use { output ->
                    while (true) {
                        if (stopped()) throw InterruptedException()
                        val count = input.read(buffer)
                        if (count < 0) break
                        output.write(buffer, 0, count)
                        done += count
                        progress(done, total)
                    }
                }
            }
            if (part.length() != item.size || !part.renameTo(target)) throw java.io.IOException("${item.path} was not copied whole")
        }
        progress(total, total)
    }
}
