// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.shaders

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.Uri
import android.os.IBinder
import android.os.PowerManager
import androidx.core.app.NotificationCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import com.pkp2nx.app.MainActivity
import com.pkp2nx.app.R
import com.pkp2nx.app.ui.Words
import java.util.concurrent.Executors
import java.util.concurrent.TimeUnit
import kotlin.concurrent.thread

/** Keeps the phone at work while the build or the copy of the pack runs, also with the app closed or the screen off. */
class BuildService : Service() {
    private val memory by lazy { Memory.of(this) }
    private val places by lazy { Places(this) }
    private val builder by lazy { Builder(this, places, memory) }
    private val watcher = Executors.newSingleThreadScheduledExecutor()
    private val wake by lazy {
        getSystemService(PowerManager::class.java).newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "pkp2nx:build").apply { setReferenceCounted(false) }
    }
    private var worker: Thread? = null
    @Volatile private var stopped = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        if (intent?.action == STOP) {
            stop()
            return START_STICKY
        }
        if (worker != null) return START_STICKY
        // No intent: Android ended the app and starts the service again.
        if (intent == null && !memory.wanted) {
            stopSelf()
            return START_NOT_STICKY
        }
        try {
            ServiceCompat.startForeground(this, RUNNING, notification(memory.status.value.phase), ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE)
        } catch (e: IllegalStateException) { // not allowed from the background just now: the player opens the app
            builder.log("$e")
            tell(getString(R.string.notify_open))
            stopSelf()
            return START_NOT_STICKY
        }
        val save = intent?.takeIf { it.action == SAVE }?.data
        worker = thread(name = "work") {
            if (save != null) save(save) else build()
            ServiceCompat.stopForeground(this, ServiceCompat.STOP_FOREGROUND_REMOVE)
            stopSelf()
        }
        watcher.scheduleWithFixedDelay(::look, 1, 5, TimeUnit.SECONDS)
        return START_STICKY
    }

    /** Every few seconds: the notification, and whether the build has to wait. */
    private fun look() {
        try {
            val phase = memory.status.value.phase
            // Awake only while there is work: waiting for a charger must not cost the rest of the battery.
            if (phase is Phase.Working && phase.waits == Wait.BATTERY) wake.release() else wake.acquire(TimeUnit.MINUTES.toMillis(10))
            if (phase is Phase.Working) manager.notify(RUNNING, notification(phase))
            if (memory.wanted) builder.watch()
        } catch (e: Exception) {
            builder.log("$e")
        }
    }

    private fun build() {
        memory.begin()
        try {
            val lacking = builder.run()
            memory.finish(lacking)
            memory.phase(Phase.Idle)
            tell(getString(R.string.notify_done))
        } catch (_: InterruptedException) {
            memory.phase(Phase.Idle)
        } catch (e: BuildFailed) {
            memory.wanted = false
            memory.phase(Phase.Failed(e.problem, e.message.orEmpty()))
            tell(getString(Words.problem(e.problem)))
        }
    }

    private fun save(target: Uri) {
        memory.phase(Phase.Working(Step.SAVE))
        val clock = Clock()
        try {
            Pack.save(Pack.files(places.output), PickedFolder(contentResolver, target), { stopped }) { done, total ->
                if (clock.due(done == total)) memory.phase(Phase.Working(Step.SAVE, done, total, clock.left(done, total)))
            }
            memory.markSaved()
            memory.phase(Phase.Idle)
        } catch (_: InterruptedException) {
            memory.phase(Phase.Idle)
        } catch (e: Exception) { // whatever the card's file provider throws
            builder.log("$e")
            memory.phase(Phase.Failed(Problem.SAVE, e.message.orEmpty()))
        }
    }

    private fun stop() {
        if (worker == null) return stopSelf()
        stopped = true
        memory.wanted = false
        memory.phase(Phase.Stopping) // before the worker can say that it ended
        thread(name = "stop") { builder.stop() }
    }

    override fun onDestroy() {
        watcher.shutdownNow()
        wake.release()
        if (memory.status.value.phase == Phase.Stopping) memory.phase(Phase.Idle)
        super.onDestroy()
    }

    // --- notifications ---

    private val manager by lazy {
        getSystemService(NotificationManager::class.java).apply {
            createNotificationChannel(NotificationChannel(CHANNEL, getString(R.string.channel), NotificationManager.IMPORTANCE_LOW))
        }
    }

    private fun plain(): NotificationCompat.Builder {
        manager
        val open = PendingIntent.getActivity(this, 0, Intent(this, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE)
        return NotificationCompat.Builder(this, CHANNEL).setSmallIcon(R.drawable.ic_notify).setContentIntent(open)
    }

    private fun notification(phase: Phase): Notification {
        val working = phase as? Phase.Working ?: Phase.Working(Step.TOOLS)
        val stop = PendingIntent.getService(this, 1, Intent(this, BuildService::class.java).setAction(STOP), PendingIntent.FLAG_IMMUTABLE)
        return plain().setContentTitle(getString(Words.step(working.step)))
            .setContentText(Words.state(this, working))
            .setProgress(1000, Words.portion(working), working.total == 0L)
            .setOngoing(true).setOnlyAlertOnce(true)
            .setForegroundServiceBehavior(NotificationCompat.FOREGROUND_SERVICE_IMMEDIATE)
            .addAction(0, getString(R.string.stop), stop)
            .build()
    }

    private fun tell(text: String) =
        manager.notify(ENDED, plain().setContentTitle(getString(R.string.app_name)).setContentText(text).setAutoCancel(true).build())

    companion object {
        private const val CHANNEL = "build"
        private const val RUNNING = 1
        private const val ENDED = 2
        private const val STOP = "stop"
        private const val SAVE = "save"

        private fun start(context: Context, change: Intent.() -> Unit = {}) =
            ContextCompat.startForegroundService(context, Intent(context, BuildService::class.java).apply(change))

        fun build(context: Context) = start(context)
        fun save(context: Context, target: Uri) = start(context) { action = SAVE; data = target }
        fun stop(context: Context) { context.startService(Intent(context, BuildService::class.java).setAction(STOP)) }
    }
}
