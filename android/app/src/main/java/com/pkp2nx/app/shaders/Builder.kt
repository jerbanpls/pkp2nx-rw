// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.content.Context
import android.os.SystemClock
import com.pkp2nx.app.shaders.Said.Progress
import java.io.File
import java.io.IOException
import java.util.Date

class BuildFailed(val problem: Problem, message: String) : Exception(message)

/**
 * The build from the picked folder to the finished pack. Each step finds out itself what is there already, so [run] is also how
 * a build goes on. The hours are in the engine's job, which runs apart from the command that starts it.
 */
class Builder(private val context: Context, private val places: Places, private val memory: Memory) {
    @Volatile private var stopped = false
    /** What the build waits for by itself, as [watch] saw it last. */
    @Volatile private var waits: Wait? = null
    /** The number in [Places.jobs]; a file from an earlier run counts for nothing. */
    private var told = -1
    private val pace = Pace(Runtime.getRuntime().availableProcessors(), SystemClock.elapsedRealtime())
    private val engine = Engine(places, pace.most, ::log)
    @Volatile private var showing = Phase.Working(Step.TOOLS)

    fun log(text: String) = synchronized(places) {
        if (places.log.length() > LOG_SIZE) places.log.renameTo(File(places.files, "build.log.1"))
        places.log.appendText("${Date()} ${text.trimEnd()}\n")
    }

    private fun show(working: Phase.Working) {
        showing = working
        if (!stopped) memory.phase(working)
    }

    /** Called every few seconds, from another thread than [run]. */
    fun watch() {
        val condition = Condition.read(context)
        slowDown(condition)
        val next = condition.wait(waits)
        if (next == waits) return
        log("$condition: ${next?.let { "waits for $it" } ?: "goes on"}")
        waits = next
        if (next != null) endJob()
    }

    /** What runs is let finish, so no work is lost. */
    private fun slowDown(condition: Condition) {
        val before = pace.allowed
        val now = pace.look(condition.heat, SystemClock.elapsedRealtime())
        if (now == told) return
        told = now
        places.jobs.writeText("$now")
        log("$condition: $now programs at once")
        if (waits == null && (now == 0 || before == 0)) show(showing.copy(waits = resting(), left = ""))
    }

    private fun resting() = if (pace.allowed == 0) Wait.HEAT else null

    fun stop() {
        stopped = true
        endJob()
    }

    private fun endJob() {
        if (File(places.kit, "external/phone-programs").isFile) {
            try {
                Engine(places, pace.most, ::log).run("job-stop", GAME)
            } catch (e: Exception) {
                log("job-stop: $e")
            }
        }
        if (stopped) engine.interrupt()
    }

    /** The shaders that could not be made. InterruptedException after [stop], BuildFailed with what the player can do. */
    fun run(): Int {
        try {
            log("app ${context.packageManager.getPackageInfo(context.packageName, 0).versionName}")
            show(Phase.Working(Step.TOOLS))
            Kit(context, places).prepare { check() }
            if (!haveDump()) copyDump()
            return shaders()
        } catch (e: BuildFailed) {
            throw if (stopped) InterruptedException() else e
        } catch (e: EngineError) {
            throw if (stopped) InterruptedException() else BuildFailed(Problem.BUILD, e.message.orEmpty())
        } catch (e: IOException) {
            log("$e")
            if (stopped) throw InterruptedException()
            throw BuildFailed(if (places.files.usableSpace < LEAST_FREE) Problem.NO_ROOM else Problem.BUILD, e.message.orEmpty())
        }
    }

    private fun check() {
        if (stopped) throw InterruptedException()
    }

    // --- the dump ---

    private val copied = File(places.dump, "copied")

    private fun haveDump() = copied.isFile

    private fun copyDump() {
        show(Phase.Working(Step.COPY))
        val source = memory.source ?: throw BuildFailed(Problem.FOLDER_GONE, "")
        val folder: PickedFolder
        val parts: List<Dump.Part<PickedFolder.Entry>>
        try {
            folder = PickedFolder(context.contentResolver, source)
            parts = Dump.find(folder.reader(), folder.top)
        } catch (e: Exception) { // SecurityException, and what a file provider throws
            log("$e")
            throw BuildFailed(Problem.FOLDER_GONE, e.message.orEmpty())
        }
        if (parts.isEmpty()) throw BuildFailed(Problem.NO_DUMP, "")
        val reader = folder.reader()
        // The code first: by it the engine tells which part, if any, is a version that it knows.
        for (part in parts) {
            Dump.copy(Dump.items(reader, part.exefs, "exefs"), File(places.dump, part.path), folder::read, ::stopped, { _, _ -> })
            File(places.dump, part.path + "/romfs").mkdirs()
        }
        val exefs = try {
            File(engine.run("dump-root", GAME, places.dump.path).getString("exefs"))
        } catch (e: EngineError) {
            places.dump.deleteRecursively()
            throw BuildFailed(Problem.WRONG_DUMP, e.message.orEmpty().replace(places.dump.path, "The folder"))
        }
        val chosen = parts.first { File(places.dump, it.path + "/exefs").canonicalFile == exefs.canonicalFile }
        val items = Dump.items(reader, chosen.romfs, "romfs")
        val need = items.sumOf { it.size } + WORK_ROOM
        val have = places.files.usableSpace + size(places.dump) + size(places.work)
        if (have < need) throw BuildFailed(Problem.NO_ROOM, "${gigabytes(need - have)} GB")
        val clock = Clock()
        Dump.copy(items, File(places.dump, chosen.path), folder::read, ::stopped) { done, total ->
            if (clock.due(done == total)) show(Phase.Working(Step.COPY, done, total, clock.left(done, total)))
        }
        copied.writeText(chosen.path)
    }

    // --- the shaders ---

    /** Starts the engine's job, or follows one that is still there, until the pack is finished. */
    private fun shaders(): Int {
        var quick = 0
        while (true) {
            check()
            waitUntilGood()
            val began = System.currentTimeMillis()
            try {
                val job = engine.run("job-status", GAME).optJSONObject("job")
                if (job?.optString("state") != "running") engine.run("shaders", GAME)
                val ended = engine.run("job-watch", GAME, progress = ::tell)
                return ended.optJSONObject("job")?.optInt("failed") ?: 0
            } catch (e: EngineError) {
                check()
                if (waits != null) continue // watch() ended it
                // The phone ended a tool to get its memory back, or memory stayed short for long: again after a while.
                val again = e.code == "job_stopped" || e.code == "ended" || "memory" in e.message.orEmpty()
                quick = if (System.currentTimeMillis() - began > LONG_RUN) 0 else quick + 1
                if (!again || quick > MOST_TRIES) throw e
                log("tries again in ${TRY_AGAIN / 1000} s (${e.code})")
                show(showing.copy(short = true))
                Thread.sleep(TRY_AGAIN)
            }
        }
    }

    private fun waitUntilGood() {
        while (waits != null) {
            check()
            if (showing.waits != waits) show(showing.copy(waits = waits, left = "", short = false))
            Thread.sleep(2000)
        }
        if (showing.waits != resting()) show(showing.copy(waits = resting()))
    }

    private fun tell(said: Progress) {
        val step = STEPS[said.task] ?: return
        val short = said.left.startsWith("paused")
        show(Phase.Working(step, said.done, said.total, if (short) "" else said.left, waits ?: resting(), short))
    }

    private fun size(folder: File) = folder.walkBottomUp().filter { it.isFile }.sumOf { it.length() }

    private fun gigabytes(bytes: Long) = (bytes + (1L shl 30) - 1) shr 30

    companion object {
        const val GAME = "pokopia"
        /** What the shaders found, the work on them and the pack take together. */
        const val WORK_ROOM = 14L shl 30
        private const val LEAST_FREE = 2L shl 30
        private const val LOG_SIZE = 8L shl 20
        private const val TRY_AGAIN = 60_000L
        private const val LONG_RUN = 10 * 60_000L
        private const val MOST_TRIES = 8
        private val STEPS = mapOf("extract" to Step.EXTRACT, "translate" to Step.TRANSLATE, "carry" to Step.TRANSLATE,
            "compile" to Step.COMPILE, "pack" to Step.PACK)
    }
}

/** The dump's folder as [Dump] looks into it. */
fun PickedFolder.reader() = object : Dump.Reader<PickedFolder.Entry> {
    override fun list(folder: PickedFolder.Entry) = this@reader.list(folder)
    override fun name(entry: PickedFolder.Entry) = entry.name
    override fun isFolder(entry: PickedFolder.Entry) = entry.folder
    override fun size(entry: PickedFolder.Entry) = entry.size
}
