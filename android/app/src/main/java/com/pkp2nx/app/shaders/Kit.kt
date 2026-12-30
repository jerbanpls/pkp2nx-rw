// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.content.Context
import java.io.File
import java.io.FilterInputStream
import java.io.IOException
import java.io.InputStream
import java.nio.file.Files

/** What this app makes and keeps, all in its own storage. "Delete Everything" empties it. */
class Places(context: Context) {
    val files: File = context.filesDir
    val scratch: File = context.cacheDir
    val programs = File(context.applicationInfo.nativeLibraryDir)
    val kit = File(files, "kit")
    val dump = File(files, "dump")
    val work = File(files, "work")
    val output = File(files, "out")
    val log = File(files, "build.log")
    /** The number of programs that may run at once now (Pace). */
    val jobs = File(files, "jobs")
    val everything get() = listOf(kit, File(files, "kit.new"), dump, work, output, log, jobs, File(files, "build.log.1"))
}

/**
 * The engine and Python, as scripts/build-phone-tools.sh packs them (assets/kit.tar, and its SHA-256 in kit.version). They are
 * unpacked once for each version of the app.
 */
class Kit(private val context: Context, private val places: Places) {
    val version: String by lazy { context.assets.open("kit.version").bufferedReader().use { it.readLine().trim() } }
    private val stamp = File(places.kit, ".version")

    fun prepare(progress: (Long) -> Unit) {
        if (!stamp.isFile || stamp.readText() != version) {
            val fresh = File(places.files, "kit.new")
            fresh.deleteRecursively()
            context.assets.open("kit.tar").use { untar(it, fresh, progress) }
            keepChoices(places.kit, fresh)
            File(fresh, stamp.name).writeText(version)
            places.kit.deleteRecursively()
            if (!fresh.renameTo(places.kit)) throw IOException("the tools could not be put in place")
        }
        link()
    }

    /** Android gives an app's programs another folder with every update, so their links are made at each start. */
    private fun link() {
        File(places.kit, "external/phone-programs").readLines().filter { it.isNotBlank() }.forEach { row ->
            val (place, program) = row.split(' ')
            val link = File(places.kit, place).toPath()
            Files.createDirectories(link.parent)
            Files.deleteIfExists(link)
            Files.createSymbolicLink(link, File(places.programs, program).toPath())
        }
    }

    companion object {
        /** The chosen dump and the finished pack, which each game's local.ini names, stay when a newer kit comes. */
        fun keepChoices(old: File, fresh: File) {
            File(old, "games").listFiles().orEmpty().forEach { game ->
                val choices = File(game, "local.ini")
                val target = File(fresh, "games/${game.name}")
                if (choices.isFile && target.isDirectory) choices.copyTo(File(target, choices.name), overwrite = true)
            }
        }

        /** Files and folders of a ustar archive, which is all that the kit has. */
        fun untar(input: InputStream, into: File, progress: (Long) -> Unit = {}) {
            into.mkdirs()
            val root = into.canonicalFile
            val header = ByteArray(BLOCK)
            var total = 0L
            fun text(at: Int, size: Int) = String(header, at, size, Charsets.UTF_8).substringBefore('\u0000')
            while (true) {
                readWhole(input, header)
                if (header.all { it.toInt() == 0 }) return
                val prefix = text(345, 155)
                val name = if (prefix.isEmpty()) text(0, 100) else "$prefix/${text(0, 100)}"
                val size = text(124, 12).trim().toLong(8)
                val target = File(root, name).canonicalFile
                if (!target.startsWith(root)) throw IOException("a file of the kit is outside its folder")
                when (header[156].toInt().toChar()) {
                    '5' -> target.mkdirs()
                    '0', '\u0000' -> {
                        target.parentFile?.mkdirs()
                        val content = Part(input, size)
                        target.outputStream().use { content.copyTo(it) }
                        if (content.left > 0) throw IOException("the kit ends too early")
                        readWhole(input, ByteArray(((BLOCK - size % BLOCK) % BLOCK).toInt()))
                    }
                    else -> throw IOException("the kit has something other than files and folders")
                }
                total += size
                progress(total)
            }
        }

        private const val BLOCK = 512

        private fun readWhole(input: InputStream, into: ByteArray) {
            var at = 0
            while (at < into.size) {
                val count = input.read(into, at, into.size - at)
                if (count < 0) throw IOException("the kit ends too early")
                at += count
            }
        }

        /** The next [left] bytes of a stream. */
        private class Part(input: InputStream, var left: Long) : FilterInputStream(input) {
            override fun read(): Int = throw UnsupportedOperationException()
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                if (left == 0L) return -1
                return super.read(b, off, minOf(len.toLong(), left).toInt()).also { if (it > 0) left -= it }
            }
        }
    }
}
