package com.drouin.pic.ui

import androidx.compose.animation.core.Spring
import androidx.compose.animation.core.spring
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp

/**
 * Drouin Pic visual language — "Grafite & Brasa".
 *
 * Principles
 * - The artwork is the only colourful thing on screen. Interface surfaces are warm
 *   graphite glass that recedes; nothing frames the canvas.
 * - One accent, "brasa" (ember), means "active / now". It is never decoration.
 * - Soft geometry: generous radii, pill controls where the whole surface is the touch
 *   target, line icons drawn in code on a 24-unit grid with round caps.
 * - Motion is physical and short: springs, no linear fades longer than 200 ms.
 * - Every control answers the finger: a slight press scale and a light haptic tick.
 */
object Dp {
    // Surfaces
    val Workspace = Color(0xFF17181C)
    val Surface = Color(0xF2212227)
    val SurfaceRaised = Color(0xFF2B2C32)
    val SurfaceSunken = Color(0xFF1C1D21)
    val Hairline = Color(0x22FFFFFF)
    val Track = Color(0x1AFFFFFF)
    val Scrim = Color(0x66000000)

    // Content
    val Text = Color(0xFFEFEDE8)        // slightly warm white, like paper under lamp light
    val TextMuted = Color(0x99EFEDE8)
    val TextDisabled = Color(0x3DEFEDE8)

    // Accent: brasa
    val Accent = Color(0xFFFF6B3D)
    val AccentDeep = Color(0xFFE2502A)
    val AccentSoft = Color(0x2EFF6B3D)
    val OnAccent = Color(0xFF1A1310)  // text/icons on the accent colour
    val AccentGlow = Brush.radialGradient(listOf(Color(0x55FF6B3D), Color(0x00FF6B3D)))
    val Danger = Color(0xFFFF5A5A)
    val Positive = Color(0xFF7FD6A0)

    // Type scale (system sans; numbers in readouts use tabular figures via monospace)
    val display = TextStyle(color = Text, fontSize = 22.sp, fontWeight = FontWeight.SemiBold, letterSpacing = (-0.3).sp)
    val title = TextStyle(color = Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    val label = TextStyle(color = Text, fontSize = 13.sp, fontWeight = FontWeight.Medium)
    val value = TextStyle(color = TextMuted, fontSize = 13.sp, fontWeight = FontWeight.Normal)
    val small = TextStyle(color = TextMuted, fontSize = 11.sp, fontWeight = FontWeight.Medium, letterSpacing = 0.1.sp)
    val mono = TextStyle(color = Text, fontSize = 11.sp, fontFamily = FontFamily.Monospace)

    // Geometry
    object R { val sm = 10.dp; val md = 14.dp; val lg = 22.dp; val xl = 28.dp }
    object S { val xs = 4.dp; val sm = 8.dp; val md = 12.dp; val lg = 16.dp; val xl = 24.dp }
    val touch = 44.dp  // minimum touch target

    // Motion
    val pressSpring = spring<Float>(dampingRatio = 0.55f, stiffness = Spring.StiffnessMedium)
    val panelSpring = spring<Float>(dampingRatio = 0.82f, stiffness = Spring.StiffnessMediumLow)
}
