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
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.rotate
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.unit.dp

/** Original line icons drawn in code on a 24-unit grid (no icon font, no third-party set). */
enum class Glyph {
    Undo, Redo, Brush, Eraser, Sliders, Hide, Show, Select, Transform, Layers, Eye, EyeOff, Plus, More,
    Lock, Mask, Picker, Trash, Up, Down, Copy, Merge, Check, Close, FlipH, FlipV, Image, Clip,
    Folder, ChevronRight, ChevronDown, Swirl, Group,
}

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
        Glyph.Select -> {
            drawRoundRect(tint, topLeft = p(4f, 5f), size = Size(16f * u, 14f * u), cornerRadius = CornerRadius(2f * u),
                style = Stroke(width = 1.8f * u, pathEffect = PathEffect.dashPathEffect(floatArrayOf(3f * u, 2.5f * u))))
        }
        Glyph.Transform -> {
            drawRect(tint, topLeft = p(6f, 6f), size = Size(12f * u, 12f * u), style = stroke)
            for ((x, y) in listOf(6f to 6f, 18f to 6f, 6f to 18f, 18f to 18f)) drawCircle(tint, 2.2f * u, p(x, y))
        }
        Glyph.Layers -> {
            fun diamond(y: Float) = Path().apply {
                moveTo(12f * u, (y - 4f) * u); lineTo(20f * u, y * u); lineTo(12f * u, (y + 4f) * u); lineTo(4f * u, y * u); close()
            }
            drawPath(diamond(9f), tint, style = stroke)
            val lower = Path().apply { moveTo(4f * u, 13.5f * u); lineTo(12f * u, 17.5f * u); lineTo(20f * u, 13.5f * u) }
            drawPath(lower, tint, style = stroke)
        }
        Glyph.Eye, Glyph.EyeOff -> {
            val eye = Path().apply {
                moveTo(3f * u, 12f * u)
                quadraticBezierTo(12f * u, 4f * u, 21f * u, 12f * u)
                quadraticBezierTo(12f * u, 20f * u, 3f * u, 12f * u)
            }
            drawPath(eye, tint, style = stroke)
            drawCircle(tint, 2.6f * u, p(12f, 12f), style = stroke)
            if (g == Glyph.EyeOff) drawLine(tint, p(5f, 19f), p(19f, 5f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.Plus -> {
            drawLine(tint, p(12f, 5f), p(12f, 19f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            drawLine(tint, p(5f, 12f), p(19f, 12f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.More -> for (x in listOf(6f, 12f, 18f)) drawCircle(tint, 1.7f * u, p(x, 12f))
        Glyph.Lock -> {
            drawRoundRect(tint, topLeft = p(6f, 11f), size = Size(12f * u, 9f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
            val shackle = Path().apply { moveTo(8.5f * u, 11f * u); lineTo(8.5f * u, 8f * u); cubicTo(8.5f * u, 3.5f * u, 15.5f * u, 3.5f * u, 15.5f * u, 8f * u); lineTo(15.5f * u, 11f * u) }
            drawPath(shackle, tint, style = stroke)
        }
        Glyph.Mask -> {
            drawRoundRect(tint, topLeft = p(4f, 5f), size = Size(16f * u, 14f * u), cornerRadius = CornerRadius(2.5f * u), style = stroke)
            drawCircle(tint, 4f * u, p(12f, 12f))
        }
        Glyph.Picker -> {
            rotate(45f, p(12f, 12f)) {
                drawRoundRect(tint, topLeft = p(10f, 2.5f), size = Size(4f * u, 6f * u), cornerRadius = CornerRadius(1.5f * u))
                drawRect(tint, topLeft = p(10.8f, 8.5f), size = Size(2.4f * u, 9f * u), style = stroke)
                drawLine(tint, p(12f, 17.5f), p(12f, 21f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            }
        }
        Glyph.Trash -> {
            drawLine(tint, p(5f, 7f), p(19f, 7f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            drawLine(tint, p(10f, 4.5f), p(14f, 4.5f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            val bin = Path().apply { moveTo(7f * u, 7f * u); lineTo(8f * u, 20f * u); lineTo(16f * u, 20f * u); lineTo(17f * u, 7f * u) }
            drawPath(bin, tint, style = stroke)
        }
        Glyph.Up, Glyph.Down -> {
            val path = Path().apply { moveTo(6f * u, 14.5f * u); lineTo(12f * u, 8.5f * u); lineTo(18f * u, 14.5f * u) }
            if (g == Glyph.Down) rotate(180f, p(12f, 12f)) { drawPath(path, tint, style = stroke) }
            else drawPath(path, tint, style = stroke)
        }
        Glyph.Copy -> {
            drawRoundRect(tint, topLeft = p(8f, 8f), size = Size(12f * u, 12f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
            val back = Path().apply { moveTo(5f * u, 15f * u); lineTo(5f * u, 6f * u); quadraticBezierTo(5f * u, 4f * u, 7f * u, 4f * u); lineTo(15f * u, 4f * u) }
            drawPath(back, tint, style = stroke)
        }
        Glyph.Merge -> {
            val path = Path().apply { moveTo(7f * u, 5f * u); lineTo(12f * u, 11f * u); lineTo(17f * u, 5f * u); moveTo(12f * u, 11f * u); lineTo(12f * u, 16f * u) }
            drawPath(path, tint, style = stroke)
            drawLine(tint, p(6f, 19.5f), p(18f, 19.5f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.Check -> {
            val path = Path().apply { moveTo(5f * u, 12.5f * u); lineTo(10f * u, 17.5f * u); lineTo(19f * u, 7f * u) }
            drawPath(path, tint, style = stroke)
        }
        Glyph.Close -> {
            drawLine(tint, p(6f, 6f), p(18f, 18f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            drawLine(tint, p(18f, 6f), p(6f, 18f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.FlipH, Glyph.FlipV -> rotate(if (g == Glyph.FlipV) 90f else 0f, p(12f, 12f)) {
            drawLine(tint, p(12f, 3f), p(12f, 21f), strokeWidth = 1.4f * u, cap = StrokeCap.Round,
                pathEffect = PathEffect.dashPathEffect(floatArrayOf(2f * u, 2f * u)))
            val l = Path().apply { moveTo(9.5f * u, 6f * u); lineTo(3.5f * u, 17f * u); lineTo(9.5f * u, 17f * u); close() }
            val r = Path().apply { moveTo(14.5f * u, 6f * u); lineTo(20.5f * u, 17f * u); lineTo(14.5f * u, 17f * u); close() }
            drawPath(l, tint, style = stroke)
            drawPath(r, tint)
        }
        Glyph.Image -> {
            drawRoundRect(tint, topLeft = p(3.5f, 5f), size = Size(17f * u, 14f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
            val m = Path().apply { moveTo(5f * u, 17f * u); lineTo(10f * u, 11f * u); lineTo(13f * u, 14.5f * u); lineTo(15f * u, 12.5f * u); lineTo(19f * u, 17f * u) }
            drawPath(m, tint, style = stroke)
            drawCircle(tint, 1.6f * u, p(15.5f, 8.5f))
        }
        Glyph.Clip -> {
            val path = Path().apply { moveTo(8f * u, 5f * u); lineTo(8f * u, 13f * u); quadraticBezierTo(8f * u, 17f * u, 12f * u, 17f * u); lineTo(18f * u, 17f * u) }
            drawPath(path, tint, style = stroke)
            val arrow = Path().apply { moveTo(15f * u, 14f * u); lineTo(18f * u, 17f * u); lineTo(15f * u, 20f * u) }
            drawPath(arrow, tint, style = stroke)
        }
        Glyph.Folder, Glyph.Group -> {
            val path = Path().apply {
                moveTo(3.5f * u, 7f * u); lineTo(3.5f * u, 18f * u); lineTo(20.5f * u, 18f * u); lineTo(20.5f * u, 8.5f * u)
                lineTo(12f * u, 8.5f * u); lineTo(10f * u, 6f * u); lineTo(4.5f * u, 6f * u); close()
            }
            drawPath(path, tint, style = stroke)
            if (g == Glyph.Group) {
                drawLine(tint, p(12f, 10.5f), p(12f, 16f), strokeWidth = 1.6f * u, cap = StrokeCap.Round)
                drawLine(tint, p(9.25f, 13.25f), p(14.75f, 13.25f), strokeWidth = 1.6f * u, cap = StrokeCap.Round)
            }
        }
        Glyph.ChevronRight, Glyph.ChevronDown -> {
            val path = Path().apply { moveTo(9.5f * u, 6f * u); lineTo(15.5f * u, 12f * u); lineTo(9.5f * u, 18f * u) }
            if (g == Glyph.ChevronDown) rotate(90f, p(12f, 12f)) { drawPath(path, tint, style = stroke) }
            else drawPath(path, tint, style = stroke)
        }
        Glyph.Swirl -> {
            val path = Path().apply {
                moveTo(12f * u, 12f * u)
                cubicTo(13.5f * u, 10.5f * u, 15.5f * u, 12f * u, 14.5f * u, 14f * u)
                cubicTo(13f * u, 17f * u, 8f * u, 16f * u, 7.5f * u, 12.5f * u)
                cubicTo(7f * u, 8f * u, 12.5f * u, 5f * u, 16.5f * u, 7.5f * u)
                cubicTo(20.5f * u, 10f * u, 20f * u, 16.5f * u, 16f * u, 19f * u)
            }
            drawPath(path, tint, style = stroke)
        }
    }
}
