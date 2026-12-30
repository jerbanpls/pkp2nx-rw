// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.content.Context
import android.net.Uri
import androidx.core.content.edit
import androidx.core.net.toUri
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update

enum class Step { TOOLS, COPY, EXTRACT, TRANSLATE, COMPILE, PACK, SAVE }

enum class Problem { FOLDER_GONE, NO_DUMP, WRONG_DUMP, NO_ROOM, BUILD, SAVE }

sealed interface Phase {
    data object Idle : Phase
    /** [waits]: paused by itself, for that reason. [short]: the tools wait for memory. */
    data class Working(val step: Step, val done: Long = 0, val total: Long = 0, val left: String = "", val waits: Wait? = null,
                       val short: Boolean = false) : Phase
    data object Stopping : Phase
    data class Failed(val problem: Problem, val detail: String) : Phase
}

data class Status(
    val phase: Phase = Phase.Idle,
    /** The dump's folder was picked. */
    val picked: Boolean = false,
    /** A build was begun and not finished. */
    val begun: Boolean = false,
    /** There is a finished pack; [older]: this version of the app can add to it. */
    val pack: Boolean = false,
    val older: Boolean = false,
    /** Shaders that could not be made, of the finished pack. */
    val lacking: Int = 0,
    val saved: Boolean = false,
)

/** What the screens show, and what has to be known again after the app was closed. */
class Memory private constructor(context: Context) {
    private val places = Places(context)
    private val kept = context.getSharedPreferences("shaders", Context.MODE_PRIVATE)
    private val kit = Kit(context, places).version
    private val shown = MutableStateFlow(fromKept(Phase.Idle))
    val status = shown.asStateFlow()

    var source: Uri?
        get() = kept.getString(SOURCE, null)?.toUri()
        set(value) = keep { putString(SOURCE, value?.toString()) }

    /** The player wants the build to go on: after a crash or a restart it does so by itself. */
    var wanted: Boolean
        get() = kept.getBoolean(WANTED, false)
        set(value) = keep { putBoolean(WANTED, value) }

    fun begin() = keep { putBoolean(BEGUN, true).putBoolean(WANTED, true) }

    fun finish(lacking: Int) = keep {
        putBoolean(BEGUN, false).putBoolean(WANTED, false).putString(MADE_BY, kit).putInt(LACKING, lacking).putBoolean(SAVED, false)
    }

    fun markSaved() = keep { putBoolean(SAVED, true) }

    fun forget() {
        kept.edit(commit = true) { clear() }
        phase(Phase.Idle)
    }

    fun phase(phase: Phase) = shown.update { fromKept(phase) }

    private fun keep(change: android.content.SharedPreferences.Editor.() -> Unit) {
        kept.edit(commit = true) { change() }
        shown.update { fromKept(it.phase) }
    }

    private fun fromKept(phase: Phase): Status {
        val maker = kept.getString(MADE_BY, null)
        return Status(phase, picked = kept.contains(SOURCE), begun = kept.getBoolean(BEGUN, false), pack = maker != null,
            older = maker != null && maker != kit, lacking = kept.getInt(LACKING, 0), saved = kept.getBoolean(SAVED, false))
    }

    companion object {
        private const val SOURCE = "source"
        private const val WANTED = "wanted"
        private const val BEGUN = "begun"
        private const val MADE_BY = "made_by"
        private const val LACKING = "lacking"
        private const val SAVED = "saved"
        @Volatile private var only: Memory? = null

        fun of(context: Context): Memory = only ?: synchronized(this) { only ?: Memory(context.applicationContext).also { only = it } }
    }
}
