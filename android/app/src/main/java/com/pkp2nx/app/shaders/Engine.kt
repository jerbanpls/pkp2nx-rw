// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import org.json.JSONException
import org.json.JSONObject
import java.io.File

/** A line of the engine (tools/engine/engine_core.py, emit). */
sealed interface Said {
    data class Progress(val task: String, val done: Long, val total: Long, val left: String) : Said
    data class Log(val text: String) : Said
    data class Result(val data: JSONObject) : Said
    data class Failed(val code: String, val text: String) : Said

    companion object {
        fun of(line: String): Said? {
            val said = try { JSONObject(line) } catch (_: JSONException) { return Log(line) }
            return when (said.optString("t")) {
                "progress" -> Progress(said.optString("task"), said.optLong("done"), said.optLong("total"), said.optString("left"))
                "log" -> Log(said.optString("text"))
                "result" -> Result(said.optJSONObject("data") ?: JSONObject())
                "error" -> Failed(said.optString("code"), said.optString("text"))
                else -> null
            }
        }
    }
}

class EngineError(val code: String, message: String) : Exception(message)

/** Runs commands of the same engine that the desktop app uses, with the Python this app brings. It starts [programs] at once, at most. */
class Engine(private val places: Places, private val programs: Int, private val log: (String) -> Unit) {
    @Volatile private var running: Process? = null

    /** The command's result. Its progress goes to [progress] meanwhile. */
    fun run(vararg command: String, progress: (Said.Progress) -> Unit = {}): JSONObject {
        val python = File(places.programs, "libpython_exec.so").path
        val engine = File(places.kit, "tools/engine/o2n_engine.py").path
        val builder = ProcessBuilder(listOf(python, "-I", "-X", "utf8", engine) + command).redirectErrorStream(true)
        val home = File(places.kit, "python")
        builder.environment() += mapOf(
            "PYTHONHOME" to home.path, "LD_LIBRARY_PATH" to File(home, "lib").path, "PYTHONDONTWRITEBYTECODE" to "1",
            "HOME" to places.files.path, "TMPDIR" to places.scratch.path,
            "O2N_WORK" to places.work.path, "O2N_OUTPUT" to places.output.path,
            "O2N_SHADER_JOBS" to "$programs", "O2N_JOBS_FILE" to places.jobs.path,
        )
        log("> " + command.joinToString(" "))
        var result = JSONObject()
        var error: Said.Failed? = null
        val process = builder.start().also { running = it }
        try {
            process.outputStream.close()
            process.inputStream.bufferedReader().forEachLine { line ->
                when (val said = Said.of(line)) {
                    is Said.Progress -> progress(said)
                    is Said.Log -> log(said.text)
                    is Said.Result -> result = said.data
                    is Said.Failed -> error = said
                    null -> {}
                }
            }
        } finally {
            running = null
        }
        val status = process.waitFor()
        error?.let { log("error ${it.code}: ${it.text}"); throw EngineError(it.code, it.text) }
        if (status != 0) throw EngineError("ended", "the engine ended with $status")
        return result
    }

    /** Ends the command that runs now. A build it started goes on by itself: "job-stop" ends that. */
    fun interrupt() = running?.destroy()
}
