// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.ui

import android.content.Context
import com.pkp2nx.app.R
import com.pkp2nx.app.shaders.Phase
import com.pkp2nx.app.shaders.Problem
import com.pkp2nx.app.shaders.Step
import com.pkp2nx.app.shaders.Wait

/** The build's state in words, for the screen and the notification alike. */
object Words {
    fun step(step: Step): Int = when (step) {
        Step.TOOLS -> R.string.step_tools
        Step.COPY -> R.string.step_copy
        Step.EXTRACT -> R.string.step_extract
        Step.TRANSLATE -> R.string.step_translate
        Step.COMPILE -> R.string.step_compile
        Step.PACK -> R.string.step_pack
        Step.SAVE -> R.string.step_save
    }

    fun problem(problem: Problem): Int = when (problem) {
        Problem.FOLDER_GONE -> R.string.problem_folder_gone
        Problem.NO_DUMP -> R.string.problem_no_dump
        Problem.WRONG_DUMP -> R.string.problem_wrong_dump
        Problem.NO_ROOM -> R.string.problem_no_room
        Problem.BUILD -> R.string.problem_build
        Problem.SAVE -> R.string.problem_save
    }

    /** Thousandths of the step that are done. */
    fun portion(working: Phase.Working): Int = if (working.total > 0) (1000 * working.done / working.total).toInt() else 0

    /** Why it waits, or how far it is and how long the step still takes. */
    fun state(context: Context, working: Phase.Working): String = when {
        working.waits == Wait.HEAT -> context.getString(R.string.waits_heat)
        working.waits == Wait.BATTERY -> context.getString(R.string.waits_battery)
        working.short -> context.getString(R.string.waits_memory)
        working.total > 0 -> listOf(context.getString(R.string.percent, portion(working) / 10f), working.left.replaceFirstChar(Char::uppercase))
            .filter(String::isNotEmpty).joinToString(", ")
        else -> ""
    }
}
