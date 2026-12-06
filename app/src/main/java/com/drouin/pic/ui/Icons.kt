package com.drouin.pic.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.unit.dp

/** Original line icons drawn in code on a 24-unit grid (no icon font, no third-party set). */
enum class Glyph { Undo, Redo, Brush, Eraser, Sliders, Hide, Show }

@Composable
fun GlyphIcon(glyph: Glyph, tint: Color, modifier: Modifier = Modifier) {
    Canvas(modifier.size(24.dp)) { drawGlyph(glyph, tint) }
}

private fun DrawScope.drawGlyph(g: Glyph, tint: Color) {
    val u = size.minDimension / 24f
    val stroke = Stroke(width = 1.8f * u, cap = StrokeCap.Round, join = StrokeJoin.Round)
    fun p(x: Float, y: Float) = Offset(x * u, y * u)
    when (g) {
        Glyph.Undo, Glyph.Redo -> {
            val path = Path().apply {
                moveTo(5f * u, 10f * u)
                lineTo(14f * u, 10f * u)
                cubicTo(18f * u, 10f * u, 20f * u, 12.5f * u, 20f * u, 15f * u)
                cubicTo(20f * u, 17.5f * u, 18f * u, 19f * u, 14.5f * u, 19f * u)
                lineTo(10f * u, 19f * u)
                moveTo(9f * u, 6f * u)
                lineTo(5f * u, 10f * u)
                lineTo(9f * u, 14f * u)
            }
            if (g == Glyph.Redo) {
                // mirror horizontally
                val m = androidx.compose.ui.graphics.Matrix().apply { translate(24f * u, 0f); scale(-1f, 1f) }
                path.transform(m)
            }
            drawPath(path, tint, style = stroke)
        }
        Glyph.Brush -> {
            // a nib: slanted body with a soft tip and a mark under it
            rotate(-40f, p(12f, 12f)) {
                drawRoundRect(tint, topLeft = p(9.5f, 2.5f), size = Size(5f * u, 11f * u),
                    cornerRadius = androidx.compose.ui.geometry.CornerRadius(1.5f * u), style = stroke)
                val tip = Path().apply {
                    moveTo(9.5f * u, 13.5f * u)
                    lineTo(12f * u, 19f * u)
                    lineTo(14.5f * u, 13.5f * u)
                }
                drawPath(tip, tint, style = stroke)
            }
            drawLine(tint, p(4f, 21f), p(11f, 21f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.Eraser -> {
            rotate(-35f, p(12f, 12f)) {
                drawRoundRect(tint, topLeft = p(5f, 8f), size = Size(14f * u, 8f * u),
                    cornerRadius = androidx.compose.ui.geometry.CornerRadius(2f * u), style = stroke)
                drawLine(tint, p(11f, 8f), p(11f, 16f), strokeWidth = 1.8f * u)
            }
            drawLine(tint, p(13f, 21f), p(20f, 21f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.Sliders -> {
            for ((y, x) in listOf(7f to 15f, 12f to 8f, 17f to 13f)) {
                drawLine(tint, p(4f, y), p(20f, y), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
                drawCircle(Color(0xFF232429), radius = 2.6f * u, center = p(x, y))
                drawCircle(tint, radius = 2.6f * u, center = p(x, y), style = stroke)
            }
        }
        Glyph.Hide, Glyph.Show -> {
            // four corner brackets (fullscreen) or a filled frame (show panels)
            val c = 4.5f
            val corners = listOf(
                listOf(p(4f, 4f + c), p(4f, 4f), p(4f + c, 4f)),
                listOf(p(20f - c, 4f), p(20f, 4f), p(20f, 4f + c)),
                listOf(p(20f, 20f - c), p(20f, 20f), p(20f - c, 20f)),
                listOf(p(4f + c, 20f), p(4f, 20f), p(4f, 20f - c)),
            )
            for (pts in corners) {
                val path = Path().apply { moveTo(pts[0].x, pts[0].y); lineTo(pts[1].x, pts[1].y); lineTo(pts[2].x, pts[2].y) }
                drawPath(path, tint, style = stroke)
            }
            if (g == Glyph.Show) drawRoundRect(tint, topLeft = p(8f, 8f), size = Size(8f * u, 8f * u),
                cornerRadius = androidx.compose.ui.geometry.CornerRadius(1.5f * u))
        }
    }
}
