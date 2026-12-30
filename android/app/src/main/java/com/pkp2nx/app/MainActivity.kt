// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app

import android.Manifest
import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts.OpenDocumentTree
import androidx.activity.result.contract.ActivityResultContracts.RequestPermission
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import com.pkp2nx.app.shaders.BuildService
import com.pkp2nx.app.shaders.Memory
import com.pkp2nx.app.shaders.Phase
import com.pkp2nx.app.shaders.Places
import com.pkp2nx.app.ui.AppTheme
import com.pkp2nx.app.ui.ShaderPage
import kotlin.concurrent.thread

class MainActivity : ComponentActivity() {
    private val memory by lazy { Memory.of(this) }

    private val dump = registerForActivityResult(OpenDocumentTree()) { picked -> picked?.let(::choose) }

    private val card = registerForActivityResult(OpenDocumentTree()) { picked -> picked?.let { BuildService.save(this, it) } }

    // Without this permission the build runs all the same, only without its line in the notifications.
    private val notify = registerForActivityResult(RequestPermission()) { BuildService.build(this) }

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        setContent {
            val status = memory.status.collectAsStateWithLifecycle().value
            AppTheme {
                ShaderPage(status, choose = { dump.launch(null) }, build = ::build, stop = { BuildService.stop(this) },
                    save = { card.launch(null) }, delete = ::delete)
            }
        }
    }

    override fun onStart() {
        super.onStart()
        // Closed by Android in the middle of the build, and not started again by it.
        if (memory.wanted && memory.status.value.phase == Phase.Idle) BuildService.build(this)
    }

    private fun choose(picked: Uri) {
        contentResolver.takePersistableUriPermission(picked, Intent.FLAG_GRANT_READ_URI_PERMISSION)
        memory.source?.takeIf { it != picked }?.let { contentResolver.releasePersistableUriPermission(it, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        memory.source = picked
        memory.phase(Phase.Idle)
    }

    private fun build() {
        if (Build.VERSION.SDK_INT >= 33) notify.launch(Manifest.permission.POST_NOTIFICATIONS) else BuildService.build(this)
    }

    private fun delete() {
        val places = Places(this)
        contentResolver.persistedUriPermissions.forEach { contentResolver.releasePersistableUriPermission(it.uri, Intent.FLAG_GRANT_READ_URI_PERMISSION) }
        memory.forget()
        memory.phase(Phase.Stopping)
        thread {
            places.everything.forEach { it.deleteRecursively() }
            memory.phase(Phase.Idle)
        }
    }
}
