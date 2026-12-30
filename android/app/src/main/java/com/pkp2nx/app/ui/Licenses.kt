// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.ui

import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.pkp2nx.app.R

private const val FOLDER = "licenses"

/** The licenses of all parts, as scripts/collect-licenses.py put them together: the list, and each text at a tap. */
@Composable
fun Licenses(close: () -> Unit) {
    val assets = LocalContext.current.assets
    val names = remember {
        fun below(path: String): List<String> = assets.list(path).orEmpty().map { "$path/$it" }.flatMap { below(it).ifEmpty { listOf(it) } }
        below(FOLDER).map { it.removePrefix("$FOLDER/") }.sortedBy { it != "README.txt" }
    }
    var open by rememberSaveable { mutableStateOf<String?>(null) }
    val paragraphs = remember(open) { open?.let { name -> assets.open("$FOLDER/$name").bufferedReader().use { it.readText() }.split("\n\n") } }
    AlertDialog(
        onDismissRequest = { if (open == null) close() else open = null },
        title = { Text(open ?: stringResource(R.string.licenses)) },
        text = {
            LazyColumn {
                if (paragraphs != null) items(paragraphs) { Text(it, Modifier.padding(bottom = 8.dp), style = MaterialTheme.typography.bodySmall) }
                else items(names) { Text(it, Modifier.fillMaxWidth().clickable { open = it }.padding(vertical = 10.dp)) }
            }
        },
        confirmButton = { TextButton({ if (open == null) close() else open = null }) { Text(stringResource(R.string.close)) } },
    )
}
