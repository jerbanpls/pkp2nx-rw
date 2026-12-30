// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 PKP2NX contributors
package com.pkp2nx.app.ui

import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.darkColorScheme
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

private val dark = darkColorScheme(
    primary = Color(0xFF6CC4F7), onPrimary = Color(0xFF00344D),
    background = Color(0xFF12171F), onBackground = Color(0xFFE6EAF0),
    surface = Color(0xFF12171F), onSurface = Color(0xFFE6EAF0),
    surfaceContainerHighest = Color(0xFF1D2530), onSurfaceVariant = Color(0xFFB4BECB),
    secondaryContainer = Color(0xFF243447), onSecondaryContainer = Color(0xFFD5E8F8),
    error = Color(0xFFFFB4A9),
)

private val light = lightColorScheme(
    primary = Color(0xFF006591), onPrimary = Color.White,
    background = Color(0xFFF6F8FB), onBackground = Color(0xFF171C22),
    surface = Color(0xFFF6F8FB), onSurface = Color(0xFF171C22),
    surfaceContainerHighest = Color.White, onSurfaceVariant = Color(0xFF48525E),
    secondaryContainer = Color(0xFFD3E7F6), onSecondaryContainer = Color(0xFF0A2A3C),
)

@Composable
fun AppTheme(content: @Composable () -> Unit) =
    MaterialTheme(colorScheme = if (isSystemInDarkTheme()) dark else light, content = content)
