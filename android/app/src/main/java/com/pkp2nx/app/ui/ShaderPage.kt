// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import com.pkp2nx.app.R
import com.pkp2nx.app.shaders.Phase
import com.pkp2nx.app.shaders.Problem
import com.pkp2nx.app.shaders.Status
import com.pkp2nx.app.shaders.Step

/** The whole way from the dump to the SD card on one page. */
@Composable
fun ShaderPage(status: Status, choose: () -> Unit, build: () -> Unit, stop: () -> Unit, save: () -> Unit, delete: () -> Unit) {
    val busy = status.phase is Phase.Working || status.phase == Phase.Stopping
    val saving = (status.phase as? Phase.Working)?.step == Step.SAVE || (status.phase as? Phase.Failed)?.problem == Problem.SAVE
    var licenses by rememberSaveable { mutableStateOf(false) }
    Surface(color = MaterialTheme.colorScheme.background) {
        Column(Modifier.fillMaxWidth().verticalScroll(rememberScrollState()).safeDrawingPadding().padding(16.dp),
            horizontalAlignment = Alignment.CenterHorizontally) {
            Column(Modifier.widthIn(max = 600.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                Heading()
                if (!status.begun && !status.pack) Needs()
                Choose(status, busy, choose)
                Part(R.string.build_title) {
                    if (!saving && (busy || status.phase is Phase.Failed)) Now(status.phase, stop)
                    if (!busy) Ready(status, build)
                }
                Part(R.string.save_title) {
                    if (saving) Now(status.phase, stop)
                    if (!busy || !saving) Save(status, busy, save)
                }
                if (status.picked || status.pack) CleanUp(busy, delete)
                Column {
                    Quiet(R.string.privacy)
                    TextButton(onClick = { licenses = true }) { Text(stringResource(R.string.licenses)) }
                }
            }
        }
    }
    if (licenses) Licenses(close = { licenses = false })
}

@Composable
private fun Heading() = Column {
    Text(stringResource(R.string.app_name) + "  ·  " + stringResource(R.string.beta), color = MaterialTheme.colorScheme.primary,
        style = MaterialTheme.typography.titleMedium)
    Text(stringResource(R.string.title), style = MaterialTheme.typography.headlineMedium, fontWeight = FontWeight.SemiBold)
    Text(stringResource(R.string.intro), Modifier.padding(top = 8.dp), style = MaterialTheme.typography.bodyLarge)
}

@Composable
private fun Needs() = Part(R.string.need_title) {
    listOf(R.string.need_game, R.string.need_time, R.string.need_room, R.string.need_rest).forEach { Text("•  " + stringResource(it)) }
}

@Composable
private fun Choose(status: Status, busy: Boolean, choose: () -> Unit) = Part(R.string.choose_title) {
    Text(stringResource(R.string.choose_text))
    if (status.picked) Text(stringResource(R.string.picked), color = MaterialTheme.colorScheme.primary)
    // Once the copy is there, another dump would need everything deleted first.
    if (!status.picked) Button(choose, enabled = !busy) { Text(stringResource(R.string.choose)) }
    else if (!busy && status.phase is Phase.Failed && (status.phase.problem in listOf(Problem.FOLDER_GONE, Problem.NO_DUMP, Problem.WRONG_DUMP)) ||
        !busy && !status.begun && !status.pack) FilledTonalButton(choose) { Text(stringResource(R.string.choose_other)) }
}

/** What can be started: the build, going on with it, or adding to a finished pack. */
@Composable
private fun Ready(status: Status, build: () -> Unit) {
    if (status.phase is Phase.Idle) when {
        status.begun -> Text(stringResource(R.string.begun))
        status.older -> Text(stringResource(R.string.older))
        status.pack && status.lacking > 0 -> Text(stringResource(R.string.done_lacking, status.lacking))
        status.pack -> Text(stringResource(R.string.done), color = MaterialTheme.colorScheme.primary)
    }
    if (!status.pack || status.begun || status.older) Button(build, enabled = status.picked) {
        Text(stringResource(if (status.begun) R.string.go_on else if (status.older) R.string.add else R.string.build))
    }
}

/** What the app does now, or what went wrong. */
@Composable
private fun Now(phase: Phase, stop: () -> Unit) {
    when (phase) {
        is Phase.Working -> {
            val number = Step.entries.indexOf(phase.step)
            if (number in 1..5) Quiet(R.string.of_five, number)
            Text(stringResource(Words.step(phase.step)), style = MaterialTheme.typography.titleMedium)
            if (phase.total > 0) LinearProgressIndicator({ Words.portion(phase) / 1000f }, Modifier.fillMaxWidth())
            else LinearProgressIndicator(Modifier.fillMaxWidth())
            Text(Words.state(LocalContext.current, phase))
            if (phase.total > 0 && phase.step in Step.TRANSLATE..Step.PACK) Quiet(R.string.count, phase.done, phase.total)
            OutlinedButton(stop) { Text(stringResource(R.string.stop)) }
        }
        is Phase.Stopping -> {
            Text(stringResource(R.string.stopping))
            LinearProgressIndicator(Modifier.fillMaxWidth())
        }
        is Phase.Failed -> {
            Text(stringResource(Words.problem(phase.problem)), color = MaterialTheme.colorScheme.error)
            if (phase.detail.isNotEmpty()) Quiet(R.string.details, phase.detail)
        }
        is Phase.Idle -> {}
    }
}

@Composable
private fun Save(status: Status, busy: Boolean, save: () -> Unit) {
    if (!status.pack) return Quiet(R.string.save_first)
    Text(stringResource(R.string.save_text))
    Text(stringResource(R.string.save_path), fontFamily = FontFamily.Monospace, color = MaterialTheme.colorScheme.primary)
    Text(stringResource(R.string.save_other))
    Text(stringResource(R.string.save_version), fontWeight = FontWeight.SemiBold)
    if (status.saved && !busy) Text(stringResource(R.string.saved), color = MaterialTheme.colorScheme.primary)
    Button(save, enabled = !busy && !status.begun) { Text(stringResource(R.string.save)) }
}

@Composable
private fun CleanUp(busy: Boolean, delete: () -> Unit) = Part(R.string.delete_title) {
    var ask by rememberSaveable { mutableStateOf(false) }
    Text(stringResource(R.string.delete_text))
    OutlinedButton({ ask = true }, enabled = !busy) { Text(stringResource(R.string.delete)) }
    if (ask) AlertDialog(
        onDismissRequest = { ask = false },
        text = { Text(stringResource(R.string.delete_ask)) },
        confirmButton = { TextButton({ ask = false; delete() }) { Text(stringResource(R.string.delete)) } },
        dismissButton = { TextButton({ ask = false }) { Text(stringResource(R.string.cancel)) } },
    )
}

@Composable
private fun Part(title: Int, content: @Composable ColumnScope.() -> Unit) = Card(Modifier.fillMaxWidth()) {
    Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Text(stringResource(title), style = MaterialTheme.typography.titleLarge)
        content()
    }
}

@Composable
private fun Quiet(text: Int, vararg values: Any) =
    Text(stringResource(text, *values), style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
