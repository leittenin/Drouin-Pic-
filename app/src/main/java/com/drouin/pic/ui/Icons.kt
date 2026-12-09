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
    CatSketch, CatInk, CatPaint, CatOil, CatTexture, CatMine,
    Fill, Shapes, Text, Symmetry, Export, Grid, Tools, Gallery, Record, Play, Pause, Film, Perspective, Comic, Comfort,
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
        Glyph.CatSketch -> rotate(-35f, p(12f, 12f)) {
            // pencil: hexagonal body, sharpened cone, graphite point
            drawRoundRect(tint, topLeft = p(9.5f, 3f), size = Size(5f * u, 12f * u), cornerRadius = CornerRadius(1f * u), style = stroke)
            val cone = Path().apply { moveTo(9.5f * u, 15f * u); lineTo(12f * u, 20.5f * u); lineTo(14.5f * u, 15f * u) }
            drawPath(cone, tint, style = stroke)
            drawCircle(tint, 1.1f * u, p(12f, 19.6f))
        }
        Glyph.CatInk -> {
            // ink drop with a highlight
            val drop = Path().apply {
                moveTo(12f * u, 3.5f * u)
                cubicTo(15f * u, 8f * u, 18.5f * u, 11.5f * u, 18.5f * u, 14.5f * u)
                cubicTo(18.5f * u, 18.2f * u, 15.6f * u, 20.5f * u, 12f * u, 20.5f * u)
                cubicTo(8.4f * u, 20.5f * u, 5.5f * u, 18.2f * u, 5.5f * u, 14.5f * u)
                cubicTo(5.5f * u, 11.5f * u, 9f * u, 8f * u, 12f * u, 3.5f * u)
                close()
            }
            drawPath(drop, tint, style = stroke)
            drawLine(tint, p(9f, 14.5f), p(9.8f, 17f), strokeWidth = 1.6f * u, cap = StrokeCap.Round)
        }
        Glyph.CatPaint -> rotate(-35f, p(12f, 12f)) {
            // round brush: handle, ferrule, soft tip
            drawLine(tint, p(12f, 2.5f), p(12f, 10f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            drawRect(tint, topLeft = p(10f, 10f), size = Size(4f * u, 3f * u), style = stroke)
            val tip = Path().apply {
                moveTo(10f * u, 13f * u)
                cubicTo(9f * u, 17f * u, 11f * u, 20f * u, 12f * u, 21.5f * u)
                cubicTo(13f * u, 20f * u, 15f * u, 17f * u, 14f * u, 13f * u)
            }
            drawPath(tip, tint, style = stroke)
        }
        Glyph.CatOil -> rotate(-35f, p(12f, 12f)) {
            // flat brush: wide ferrule and bristle lines
            drawLine(tint, p(12f, 2.5f), p(12f, 9f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            drawRoundRect(tint, topLeft = p(8f, 9f), size = Size(8f * u, 4f * u), cornerRadius = CornerRadius(1f * u), style = stroke)
            for (x in listOf(9f, 11f, 13f, 15f)) drawLine(tint, p(x, 13.5f), p(x, 20f), strokeWidth = 1.3f * u, cap = StrokeCap.Round)
        }
        Glyph.CatTexture -> {
            // grain: scattered dots of varied size
            val dots = listOf(6f to 7f to 1.6f, 11f to 5f to 1.1f, 16f to 7.5f to 2f, 8f to 12f to 1.2f, 13f to 11f to 1.8f,
                18f to 13f to 1.1f, 6f to 17f to 1.9f, 11.5f to 17f to 1.2f, 16.5f to 18f to 1.6f)
            for ((xy, r) in dots) drawCircle(tint, r * u, p(xy.first, xy.second))
        }
        Glyph.CatMine -> {
            // a small star: brushes you made
            val star = Path()
            for (i in 0 until 10) {
                val a = Math.toRadians((-90 + i * 36).toDouble())
                val rr = if (i % 2 == 0) 8f else 3.6f
                val x = (12f + kotlin.math.cos(a).toFloat() * rr) * u
                val y = (12.5f + kotlin.math.sin(a).toFloat() * rr) * u
                if (i == 0) star.moveTo(x, y) else star.lineTo(x, y)
            }
            star.close()
            drawPath(star, tint, style = stroke)
        }
        Glyph.Fill -> {
            // tilted bucket with a drop
            rotate(-20f, p(11f, 13f)) {
                drawRoundRect(tint, topLeft = p(5f, 8f), size = Size(11f * u, 11f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
                drawLine(tint, p(7f, 8f), p(10.5f, 3.5f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
                drawLine(tint, p(14f, 8f), p(10.5f, 3.5f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            }
            val drop = Path().apply { moveTo(19f * u, 13f * u); cubicTo(21.5f * u, 16.5f * u, 21.5f * u, 19.5f * u, 19f * u, 19.5f * u); cubicTo(16.5f * u, 19.5f * u, 16.5f * u, 16.5f * u, 19f * u, 13f * u) }
            drawPath(drop, tint)
        }
        Glyph.Shapes -> {
            drawCircle(tint, 4.5f * u, p(8.5f, 8.5f), style = stroke)
            drawRoundRect(tint, topLeft = p(11f, 11f), size = Size(9f * u, 9f * u), cornerRadius = CornerRadius(1.5f * u), style = stroke)
        }
        Glyph.Text -> {
            drawLine(tint, p(5.5f, 5.5f), p(18.5f, 5.5f), strokeWidth = 2f * u, cap = StrokeCap.Round)
            drawLine(tint, p(12f, 5.5f), p(12f, 19f), strokeWidth = 2f * u, cap = StrokeCap.Round)
            drawLine(tint, p(9f, 19f), p(15f, 19f), strokeWidth = 1.6f * u, cap = StrokeCap.Round)
        }
        Glyph.Symmetry -> {
            drawLine(tint, p(12f, 3f), p(12f, 21f), strokeWidth = 1.4f * u, cap = StrokeCap.Round,
                pathEffect = PathEffect.dashPathEffect(floatArrayOf(2f * u, 2f * u)))
            val wing = Path().apply { moveTo(10f * u, 12f * u); cubicTo(4f * u, 4f * u, 2.5f * u, 12f * u, 5f * u, 15f * u); cubicTo(6.5f * u, 17f * u, 9f * u, 16f * u, 10f * u, 12f * u) }
            drawPath(wing, tint, style = stroke)
            val m = androidx.compose.ui.graphics.Matrix().apply { translate(24f * u, 0f); scale(-1f, 1f) }
            wing.transform(m)
            drawPath(wing, tint, style = stroke)
        }
        Glyph.Export -> {
            val box = Path().apply { moveTo(8f * u, 9f * u); lineTo(5f * u, 9f * u); lineTo(5f * u, 20f * u); lineTo(19f * u, 20f * u); lineTo(19f * u, 9f * u); lineTo(16f * u, 9f * u) }
            drawPath(box, tint, style = stroke)
            drawLine(tint, p(12f, 3.5f), p(12f, 14f), strokeWidth = 1.8f * u, cap = StrokeCap.Round)
            val arrow = Path().apply { moveTo(8.5f * u, 7f * u); lineTo(12f * u, 3.5f * u); lineTo(15.5f * u, 7f * u) }
            drawPath(arrow, tint, style = stroke)
        }
        Glyph.Grid -> {
            drawRoundRect(tint, topLeft = p(4f, 4f), size = Size(16f * u, 16f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
            for (k in listOf(9.33f, 14.66f)) {
                drawLine(tint, p(k, 4f), p(k, 20f), strokeWidth = 1.3f * u)
                drawLine(tint, p(4f, k), p(20f, k), strokeWidth = 1.3f * u)
            }
        }
        Glyph.Tools -> {
            // compass-like: a circle with four ticks (the "other tools" drawer)
            drawCircle(tint, 7f * u, p(12f, 12f), style = stroke)
            drawCircle(tint, 1.8f * u, p(12f, 12f))
            for ((a, b) in listOf(p(12f, 2.5f) to p(12f, 5f), p(12f, 19f) to p(12f, 21.5f), p(2.5f, 12f) to p(5f, 12f), p(19f, 12f) to p(21.5f, 12f)))
                drawLine(tint, a, b, strokeWidth = 1.8f * u, cap = StrokeCap.Round)
        }
        Glyph.Gallery -> {
            for ((x, y) in listOf(4f to 4f, 13f to 4f, 4f to 13f, 13f to 13f))
                drawRoundRect(tint, topLeft = p(x, y), size = Size(7f * u, 7f * u), cornerRadius = CornerRadius(1.5f * u), style = stroke)
        }
        Glyph.Record -> {
            drawRoundRect(tint, topLeft = p(3f, 6f), size = Size(13f * u, 12f * u), cornerRadius = CornerRadius(2.5f * u), style = stroke)
            val lens = Path().apply { moveTo(16f * u, 10.5f * u); lineTo(21f * u, 7.5f * u); lineTo(21f * u, 16.5f * u); lineTo(16f * u, 13.5f * u); close() }
            drawPath(lens, tint, style = stroke)
            drawCircle(tint, 2f * u, p(9.5f, 12f))
        }
        Glyph.Play -> {
            val tri = Path().apply { moveTo(8f * u, 5f * u); lineTo(19f * u, 12f * u); lineTo(8f * u, 19f * u); close() }
            drawPath(tri, tint)
        }
        Glyph.Pause -> {
            drawRoundRect(tint, topLeft = p(6.5f, 5f), size = Size(3.8f * u, 14f * u), cornerRadius = CornerRadius(1f * u))
            drawRoundRect(tint, topLeft = p(13.7f, 5f), size = Size(3.8f * u, 14f * u), cornerRadius = CornerRadius(1f * u))
        }
        Glyph.Film -> {
            // three frames of a bouncing ball, the middle one solid
            drawRoundRect(tint, topLeft = p(3f, 5f), size = Size(18f * u, 14f * u), cornerRadius = CornerRadius(2f * u), style = stroke)
            drawLine(tint, p(9f, 5f), p(9f, 19f), strokeWidth = 1.2f * u)
            drawLine(tint, p(15f, 5f), p(15f, 19f), strokeWidth = 1.2f * u)
            drawCircle(tint.copy(alpha = 0.45f), 1.6f * u, p(6f, 15f))
            drawCircle(tint, 1.9f * u, p(12f, 10f))
            drawCircle(tint.copy(alpha = 0.45f), 1.6f * u, p(18f, 15f))
        }
        Glyph.Perspective -> {
            // a box receding to a vanishing point on the horizon
            drawLine(tint, p(2f, 9f), p(22f, 9f), strokeWidth = 1.2f * u, cap = StrokeCap.Round)
            drawCircle(tint, 1.6f * u, p(12f, 9f))
            val box = Path().apply { moveTo(4f * u, 21f * u); lineTo(10f * u, 13f * u); lineTo(14f * u, 13f * u); lineTo(20f * u, 21f * u); close() }
            drawPath(box, tint, style = stroke)
        }
        Glyph.Comic -> {
            drawRoundRect(tint, topLeft = p(3f, 3f), size = Size(8f * u, 10f * u), cornerRadius = CornerRadius(1.2f * u), style = stroke)
            drawRoundRect(tint, topLeft = p(13f, 3f), size = Size(8f * u, 6f * u), cornerRadius = CornerRadius(1.2f * u), style = stroke)
            drawRoundRect(tint, topLeft = p(13f, 11f), size = Size(8f * u, 10f * u), cornerRadius = CornerRadius(1.2f * u), style = stroke)
            drawRoundRect(tint, topLeft = p(3f, 15f), size = Size(8f * u, 6f * u), cornerRadius = CornerRadius(1.2f * u), style = stroke)
        }
        Glyph.Comfort -> {
            val eye = Path().apply { moveTo(2.5f * u, 12f * u); quadraticTo(12f * u, 3f * u, 21.5f * u, 12f * u); quadraticTo(12f * u, 21f * u, 2.5f * u, 12f * u); close() }
            drawPath(eye, tint, style = stroke)
            drawCircle(tint, 3.2f * u, p(12f, 12f))
        }
    }
}
