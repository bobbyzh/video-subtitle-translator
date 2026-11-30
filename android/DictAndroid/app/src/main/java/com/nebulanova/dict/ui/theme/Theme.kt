package com.nebulanova.dict.ui.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.lightColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color

val Bg = Color(0xFFF2F4F7)
val Card = Color(0xFFFFFFFF)
val Border = Color(0xFFE3E7EE)
val TextMain = Color(0xFF111827)
val Muted = Color(0xFF6B7280)
val Faint = Color(0xFF9AA3AF)
val Accent = Color(0xFF2563EB)
val AccentDark = Color(0xFF1D4ED8)
val Soft = Color(0xFFEEF4FF)
val Green = Color(0xFF15803D)
val Warn = Color(0xFFB45309)
val Red = Color(0xFFB91C1C)

private val scheme = lightColorScheme(
    primary = Accent,
    onPrimary = Color.White,
    primaryContainer = Soft,
    onPrimaryContainer = AccentDark,
    background = Bg,
    onBackground = TextMain,
    surface = Card,
    onSurface = TextMain,
    surfaceVariant = Bg,
    onSurfaceVariant = Muted,
    outline = Border,
    error = Red
)

@Composable
fun DictTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = scheme,
        typography = Typography(),
        content = content
    )
}
