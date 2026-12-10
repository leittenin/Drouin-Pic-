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
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Shape

/** A floating glass panel: night-blue body, light top edge. */
fun Modifier.glass(shape: Shape): Modifier = this.clip(shape).background(Dp.Surface).border(1.dp, Dp.GlassEdge, shape)

/**
 * Drouin Pic visual language — "Aurora".
 *
 * Principles
 * - The artwork stays the star: interface surfaces are deep night-blue glass that
 *   recedes, with a faint light edge on top so panels read as floating layers.
 * - One accent, the aurora gradient (coral → pink → violet), means "active / now"
 *   and "the main action". It is never decoration.
 * - Soft geometry: generous radii, pill controls where the whole surface is the touch
 *   target, line icons drawn in code on a 24-unit grid with round caps.
 * - Motion is physical and short: springs, sliding indicators, staggered entrances.
 * - Every control answers the finger: a slight press scale and a light haptic tick.
 */
object Dp {
    // Surfaces
    val Workspace = Color(0xFF0E0F16)
    val Surface = Color(0xFA181A26)  // nearly opaque: strokes behind a panel don't show through
    val SurfaceRaised = Color(0xFF2A2C3F)
    val SurfaceSunken = Color(0xFF12131C)
    val Hairline = Color(0x24FFFFFF)
    val Track = Color(0x17FFFFFF)
    val Scrim = Color(0x8C05060C)

    // Content
    val Text = Color(0xFFF3F1FA)        // cool paper white
    val TextMuted = Color(0xA3F3F1FA)
    val TextDisabled = Color(0x3DF3F1FA)

    // Accent: aurora
    val Coral = Color(0xFFFF7A59)
    val Accent = Color(0xFFFF4F8B)       // pink: the solid form of the accent
    val Violet = Color(0xFF8B5CFF)
    val AccentDeep = Color(0xFFE23D78)
    val AccentSoft = Color(0x2EFF4F8B)
    val OnAccent = Color(0xFFFFFFFF)     // text/icons on the accent
    val AccentGradient = Brush.linearGradient(listOf(Coral, Accent, Violet))
    val AccentGradientH = Brush.horizontalGradient(listOf(Coral, Accent, Violet))
    val AccentGlow = Brush.radialGradient(listOf(Color(0x66FF4F8B), Color(0x00FF4F8B)))
    val GlassEdge = Brush.verticalGradient(listOf(Color(0x33FFFFFF), Color(0x0AFFFFFF)))
    val Backdrop = Brush.radialGradient(
        listOf(Color(0xFF1D1733), Color(0xFF0E0F16)), center = androidx.compose.ui.geometry.Offset(200f, 0f), radius = 1600f,
    )
    val Danger = Color(0xFFFF5A6E)
    val Positive = Color(0xFF6EE7B7)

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
    val dpSpring = spring<androidx.compose.ui.unit.Dp>(dampingRatio = 0.8f, stiffness = Spring.StiffnessMediumLow)
}
