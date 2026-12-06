package com.drouin.pic.ui

import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.sp

/**
 * Drouin Pic visual language (first pass).
 * Graphite surfaces that recede behind the artwork, one warm accent ("brasa")
 * used only for the active state, generous rounded shapes, no chrome around the canvas.
 */
object Dp {
    val Workspace = Color(0xFF1B1C20)
    val Surface = Color(0xF0232429)
    val SurfaceRaised = Color(0xFF2C2D33)
    val Hairline = Color(0x26FFFFFF)
    val Track = Color(0x1FFFFFFF)
    val Text = Color(0xFFEDEDF0)
    val TextMuted = Color(0x99EDEDF0)
    val TextDisabled = Color(0x40EDEDF0)
    val Accent = Color(0xFFFF6B3D)
    val AccentSoft = Color(0x33FF6B3D)
    val Danger = Color(0xFFFF5A5A)

    val label = TextStyle(color = Text, fontSize = 13.sp, fontWeight = FontWeight.Medium)
    val value = TextStyle(color = TextMuted, fontSize = 13.sp, fontWeight = FontWeight.Normal)
    val title = TextStyle(color = Text, fontSize = 15.sp, fontWeight = FontWeight.SemiBold)
    val small = TextStyle(color = TextMuted, fontSize = 11.sp, fontWeight = FontWeight.Medium)
}
