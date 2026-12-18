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
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.text.font.Font
import androidx.compose.ui.text.font.FontVariation
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Shape

/** A floating glass panel: night-blue body, light top edge. */
fun Modifier.glass(shape: Shape): Modifier = this.clip(shape).background(Dp.Surface).border(1.dp, Dp.GlassEdge, shape)

/**
 * Drouin Pic visual language — "Grafite".
 *
 * Drawn from the most basic tool of the trade, the pencil.
 * - Surfaces are graphite in pencil grades (8B darkest → HB lightest): a workbench
 *   that frames the drawing without competing with it. Mid-dark, never pure black.
 * - One accent, the yellow of a pencil's body, marks what is active or the main action.
 *   Used solid, never as a gradient or decoration. Eraser pink means delete/record.
 * - Type: Bitter (a sturdy slab, like the stamp on a pencil) for titles; DM Sans for
 *   everything you read while working. Sentence case, no all-caps labels.
 * - Radii follow hierarchy: sheets 20, controls 12, small marks 8.
 * - Motion answers the finger (press, slide, open); nothing moves on its own.
 */
@OptIn(androidx.compose.ui.text.ExperimentalTextApi::class)
object Dp {
    // Graphite grades
    val Workspace = Color(0xFF26282C)      // 8B: around the canvas
    val Surface = Color(0xFC303338)        // 4B: sheets and bars
    val SurfaceRaised = Color(0xFF3C4046)  // 2B: controls, selected segment
    val SurfaceSunken = Color(0xFF212327)  // 9B: wells (thumbnails, inputs)
    val Hairline = Color(0x1FEEEAE2)
    val Track = Color(0x14EEEAE2)
    val Scrim = Color(0x99131416)

    // Content
    val Text = Color(0xFFEEEAE2)           // paper
    val TextMuted = Color(0xFFA6A9AF)      // HB pencil grey
    val TextDisabled = Color(0x59EEEAE2)

    // Pencil yellow (the one accent) and eraser pink
    val Accent = Color(0xFFF2B705)
    val AccentDeep = Color(0xFFD9A300)
    val AccentSoft = Color(0x33F2B705)
    val OnAccent = Color(0xFF26282C)       // graphite on yellow
    val Eraser = Color(0xFFE8857A)
    // Kept names: solid fills now (the accent is never a gradient).
    val AccentGradient: Brush = SolidColor(Accent)
    val AccentGradientH: Brush = SolidColor(Accent)
    val AccentGlow: Brush = SolidColor(Color.Transparent)
    val GlassEdge: Brush = Brush.verticalGradient(listOf(Color(0x24EEEAE2), Color(0x0AEEEAE2)))
    val Backdrop: Brush = SolidColor(Workspace)
    val Coral = Accent
    val Violet = Accent
    val Danger = Eraser
    val Positive = Color(0xFF8FD3A5)

    // Type
    val Slab = FontFamily(
        Font(com.drouin.pic.R.font.bitter, FontWeight.Medium, variationSettings = FontVariation.Settings(FontVariation.weight(500))),
        Font(com.drouin.pic.R.font.bitter, FontWeight.SemiBold, variationSettings = FontVariation.Settings(FontVariation.weight(620))),
    )
    val Sans = FontFamily(
        Font(com.drouin.pic.R.font.dm_sans, FontWeight.Normal, variationSettings = FontVariation.Settings(FontVariation.weight(400))),
        Font(com.drouin.pic.R.font.dm_sans, FontWeight.Medium, variationSettings = FontVariation.Settings(FontVariation.weight(520))),
        Font(com.drouin.pic.R.font.dm_sans, FontWeight.SemiBold, variationSettings = FontVariation.Settings(FontVariation.weight(620))),
    )
    // Scale (1.2 ratio around a 13 sp working size)
    val display = TextStyle(color = Text, fontFamily = Slab, fontSize = 26.sp, fontWeight = FontWeight.SemiBold, letterSpacing = (-0.2).sp, lineHeight = 30.sp)
    val title = TextStyle(color = Text, fontFamily = Slab, fontSize = 17.sp, fontWeight = FontWeight.Medium, lineHeight = 22.sp)
    val label = TextStyle(color = Text, fontFamily = Sans, fontSize = 13.5.sp, fontWeight = FontWeight.Medium, lineHeight = 18.sp)
    val value = TextStyle(color = TextMuted, fontFamily = Sans, fontSize = 13.sp, fontWeight = FontWeight.Normal)
    val small = TextStyle(color = TextMuted, fontFamily = Sans, fontSize = 11.5.sp, fontWeight = FontWeight.Normal, lineHeight = 16.sp)
    val mono = TextStyle(color = Text, fontSize = 11.sp, fontFamily = FontFamily.Monospace)

    // Geometry
    object R { val sm = 8.dp; val md = 12.dp; val lg = 20.dp; val xl = 26.dp }
    object S { val xs = 4.dp; val sm = 8.dp; val md = 12.dp; val lg = 16.dp; val xl = 24.dp }
    val touch = 44.dp  // minimum touch target

    // Motion
    val pressSpring = spring<Float>(dampingRatio = 0.55f, stiffness = Spring.StiffnessMedium)
    val panelSpring = spring<Float>(dampingRatio = 0.82f, stiffness = Spring.StiffnessMediumLow)
    val dpSpring = spring<androidx.compose.ui.unit.Dp>(dampingRatio = 0.8f, stiffness = Spring.StiffnessMediumLow)
}
