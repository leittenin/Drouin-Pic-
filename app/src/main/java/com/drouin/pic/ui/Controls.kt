package com.drouin.pic.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.unit.dp

/**
 * A pill slider: the whole pill is the touch target, the fill shows the value,
 * label on the left and the readout on the right. Drag anywhere or tap to jump.
 * With [track] the pill shows a gradient (hue, saturation...) and a thumb line instead.
 */
@Composable
fun PillSlider(
    label: String,
    value: Float,
    readout: String,
    onChange: (Float) -> Unit,
    modifier: Modifier = Modifier,
    track: Brush? = null,
) {
    val current by rememberUpdatedState(onChange)
    val shape = RoundedCornerShape(14.dp)
    Box(
        modifier
            .fillMaxWidth()
            .height(44.dp)
            .clip(shape)
            .background(Dp.Track)
            .pointerInput(Unit) {
                detectTapGestures { current((it.x / size.width).coerceIn(0f, 1f)) }
            }
            .pointerInput(Unit) {
                detectHorizontalDragGestures { change, _ ->
                    change.consume()
                    current((change.position.x / size.width).coerceIn(0f, 1f))
                }
            },
    ) {
        Canvas(Modifier.fillMaxSize()) {
            val v = value.coerceIn(0f, 1f)
            if (track != null) {
                drawRect(track)
                val x = v * size.width
                drawRoundRect(Color.White, Offset(x - 2.dp.toPx(), 6.dp.toPx()), Size(4.dp.toPx(), size.height - 12.dp.toPx()),
                    CornerRadius(2.dp.toPx()))
            } else {
                // The filled part glows with the aurora gradient; a bright thumb line marks the value.
                drawRect(Dp.AccentGradientH, size = Size(v * size.width, size.height), alpha = 0.38f)
                drawRoundRect(Color.White, Offset(v * size.width - 1.5.dp.toPx(), 7.dp.toPx()), Size(3.dp.toPx(), size.height - 14.dp.toPx()),
                    CornerRadius(1.5.dp.toPx()))
            }
        }
        val textColor = if (track != null) Color.White else Dp.Text
        Row(Modifier.fillMaxSize().padding(horizontal = 14.dp), verticalAlignment = Alignment.CenterVertically) {
            BasicText(label, style = Dp.label.copy(color = textColor), modifier = Modifier.weight(1f))
            BasicText(readout, style = Dp.value.copy(color = textColor.copy(alpha = 0.8f)))
        }
    }
}

/** Round toolbar button. Active = aurora-filled circle (animated); disabled = dimmed and inert. */
@Composable
fun ToolButton(
    glyph: Glyph,
    onClick: () -> Unit,
    active: Boolean = false,
    enabled: Boolean = true,
) {
    val click by rememberUpdatedState(onClick)
    val on by androidx.compose.animation.core.animateFloatAsState(if (active) 1f else 0f, Dp.panelSpring, label = "tool")
    val tint = when {
        !enabled -> Dp.TextDisabled
        active -> Dp.OnAccent
        else -> Dp.Text
    }
    Box(
        Modifier
            .size(44.dp)
            .pressable(enabled) { click() },
        contentAlignment = Alignment.Center,
    ) {
        if (on > 0.01f) {
            Canvas(Modifier.size(44.dp)) {
                val r = size.minDimension / 2f * (0.6f + 0.4f * on)
                drawCircle(Dp.AccentGlow, radius = size.minDimension * 0.75f * on, alpha = on)
                drawCircle(Dp.AccentGradient, radius = r, alpha = on)
            }
        }
        GlyphIcon(glyph, tint)
    }
}

@Composable
fun ColorButton(color: Color, active: Boolean, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    val on by androidx.compose.animation.core.animateFloatAsState(if (active) 1f else 0f, Dp.panelSpring, label = "color")
    Box(
        Modifier.size(44.dp).pressable { click() },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.size(44.dp)) {
            val c = Offset(size.width / 2, size.height / 2)
            // Current colour with a soft halo of itself; an aurora ring when its panel is open.
            drawCircle(color.copy(alpha = 0.28f), radius = 18.dp.toPx(), center = c)
            drawCircle(color, radius = 13.dp.toPx(), center = c)
            drawCircle(Color.White.copy(alpha = 0.35f), radius = 13.dp.toPx(), center = c, style = androidx.compose.ui.graphics.drawscope.Stroke(1.dp.toPx()))
            if (on > 0.01f) drawCircle(Dp.AccentGradient, radius = 17.5.dp.toPx(), center = c, alpha = on,
                style = androidx.compose.ui.graphics.drawscope.Stroke(2.5.dp.toPx()))
        }
    }
}

@Composable
fun Divider(vertical: Boolean = false) {
    if (vertical) Box(Modifier.padding(vertical = 4.dp).size(22.dp, 1.dp).background(Dp.Hairline))
    else Box(Modifier.padding(horizontal = 4.dp).size(1.dp, 22.dp).background(Dp.Hairline))
}

/** The Drouin Pic mark (same drawing as the launcher icon) with the wordmark. */
@Composable
fun Logo(modifier: Modifier = Modifier) {
    androidx.compose.foundation.layout.Column(modifier, horizontalAlignment = Alignment.CenterHorizontally) {
        Canvas(Modifier.size(84.dp)) {
            val u = size.minDimension / 108f
            fun p(x: Float, y: Float) = Offset(x * u, y * u)
            drawRoundRect(Color(0xFF1A1B29), size = size, cornerRadius = CornerRadius(26f * u))
            drawRoundRect(Dp.GlassEdge, size = size, cornerRadius = CornerRadius(26f * u), style = androidx.compose.ui.graphics.drawscope.Stroke(1.5f * u))
            val d = androidx.compose.ui.graphics.Path().apply {
                moveTo(44f * u, 37f * u); lineTo(44f * u, 71f * u)
                moveTo(44f * u, 37f * u); lineTo(56f * u, 37f * u)
                cubicTo(67f * u, 37f * u, 73f * u, 45f * u, 73f * u, 54f * u)
                cubicTo(73f * u, 63f * u, 67f * u, 71f * u, 56f * u, 71f * u)
                lineTo(44f * u, 71f * u)
            }
            drawPath(d, Dp.Text, style = androidx.compose.ui.graphics.drawscope.Stroke(
                width = 7.5f * u, cap = androidx.compose.ui.graphics.StrokeCap.Round, join = androidx.compose.ui.graphics.StrokeJoin.Round))
            drawCircle(Dp.AccentGradient, 5.5f * u, p(35f, 32f))
        }
        androidx.compose.foundation.layout.Spacer(Modifier.size(14.dp))
        Row(verticalAlignment = Alignment.Bottom) {
            BasicText("Drouin", style = Dp.display)
            BasicText(" Pic", style = Dp.display.copy(brush = Dp.AccentGradientH))
        }
    }
}

/** Full-width menu row that runs an action. */
@Composable
fun ActionRow(label: String, enabled: Boolean = true, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    Box(
        Modifier.fillMaxWidth().height(46.dp).pressable(enabled, pressedScale = 0.97f) { click() }
            .clip(RoundedCornerShape(14.dp))
            .padding(horizontal = 14.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        BasicText(label, style = Dp.label.copy(color = if (enabled) Dp.Text else Dp.TextDisabled))
    }
}

/** Menu row with an on/off switch drawn in the app's own style. */
@Composable
fun ToggleRow(label: String, checked: Boolean, modifier: Modifier = Modifier.fillMaxWidth(), onToggle: (Boolean) -> Unit) {
    val toggle by rememberUpdatedState(onToggle)
    val on by rememberUpdatedState(checked)
    Row(
        modifier.height(46.dp).pressable(pressedScale = 0.97f) { toggle(!on) }
            .clip(RoundedCornerShape(14.dp))
            .padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        BasicText(label, style = Dp.label, modifier = Modifier.weight(1f))
        // Switch: the knob slides with a spring, the track warms up to the accent.
        val knob by androidx.compose.animation.core.animateDpAsState(if (checked) 16.dp else 0.dp, label = "knob")
        val glow by androidx.compose.animation.core.animateFloatAsState(if (checked) 1f else 0f, label = "track")
        Box(
            Modifier.size(40.dp, 24.dp).clip(RoundedCornerShape(12.dp)).background(Dp.Track)
                .background(Dp.AccentGradientH, alpha = glow),
            contentAlignment = Alignment.CenterStart,
        ) {
            Box(Modifier.padding(start = 3.dp + knob).size(18.dp).clip(CircleShape).background(Color.White))
        }
    }
}
