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
                drawRect(Dp.AccentSoft, size = Size(v * size.width, size.height))
                drawRect(Dp.Accent, Offset(v * size.width - 2.dp.toPx(), 0f), Size(2.dp.toPx(), size.height))
            }
        }
        val textColor = if (track != null) Color.White else Dp.Text
        Row(Modifier.fillMaxSize().padding(horizontal = 14.dp), verticalAlignment = Alignment.CenterVertically) {
            BasicText(label, style = Dp.label.copy(color = textColor), modifier = Modifier.weight(1f))
            BasicText(readout, style = Dp.value.copy(color = textColor.copy(alpha = 0.8f)))
        }
    }
}

/** Round toolbar button. Active = accent ring; disabled = dimmed and inert. */
@Composable
fun ToolButton(
    glyph: Glyph,
    onClick: () -> Unit,
    active: Boolean = false,
    enabled: Boolean = true,
) {
    val click by rememberUpdatedState(onClick)
    val tint = when {
        !enabled -> Dp.TextDisabled
        active -> Dp.Accent
        else -> Dp.Text
    }
    Box(
        Modifier
            .size(42.dp)
            .clip(CircleShape)
            .background(if (active) Dp.AccentSoft else Color.Transparent)
            .pointerInput(enabled) { if (enabled) detectTapGestures { click() } },
        contentAlignment = Alignment.Center,
    ) {
        GlyphIcon(glyph, tint)
    }
}

@Composable
fun ColorButton(color: Color, active: Boolean, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    Box(
        Modifier.size(42.dp).clip(CircleShape).pointerInput(Unit) { detectTapGestures { click() } },
        contentAlignment = Alignment.Center,
    ) {
        Box(
            Modifier
                .size(26.dp)
                .clip(CircleShape)
                .background(color)
                .border(2.dp, if (active) Dp.Accent else Dp.Hairline, CircleShape),
        )
    }
}

@Composable
fun Divider() {
    Box(Modifier.padding(horizontal = 4.dp).size(1.dp, 22.dp).background(Dp.Hairline))
}

/** Full-width menu row that runs an action. */
@Composable
fun ActionRow(label: String, enabled: Boolean = true, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    Box(
        Modifier.fillMaxWidth().height(46.dp).clip(RoundedCornerShape(14.dp))
            .pointerInput(enabled) { if (enabled) detectTapGestures { click() } }
            .padding(horizontal = 14.dp),
        contentAlignment = Alignment.CenterStart,
    ) {
        BasicText(label, style = Dp.label.copy(color = if (enabled) Dp.Text else Dp.TextDisabled))
    }
}

/** Menu row with an on/off switch drawn in the app's own style. */
@Composable
fun ToggleRow(label: String, checked: Boolean, onToggle: (Boolean) -> Unit) {
    val toggle by rememberUpdatedState(onToggle)
    val on by rememberUpdatedState(checked)
    Row(
        Modifier.fillMaxWidth().height(46.dp).clip(RoundedCornerShape(14.dp))
            .pointerInput(Unit) { detectTapGestures { toggle(!on) } }
            .padding(horizontal = 14.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        BasicText(label, style = Dp.label, modifier = Modifier.weight(1f))
        Box(
            Modifier.size(40.dp, 24.dp).clip(RoundedCornerShape(12.dp))
                .background(if (checked) Dp.Accent else Dp.Track),
            contentAlignment = if (checked) Alignment.CenterEnd else Alignment.CenterStart,
        ) {
            Box(Modifier.padding(3.dp).size(18.dp).clip(CircleShape).background(Color.White))
        }
    }
}
