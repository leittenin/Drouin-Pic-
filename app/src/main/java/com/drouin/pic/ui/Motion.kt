package com.drouin.pic.ui

import android.view.HapticFeedbackConstants
import android.view.View
import androidx.compose.animation.core.animateFloatAsState
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.composed
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalView

/** Light haptic ticks, used sparingly: taps on controls and "snap" moments. */
object Haptics {
    @Volatile var enabled = true  // user setting (view menu)
    fun tap(view: View) { if (enabled) view.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP) }
    fun tick(view: View) { if (enabled) view.performHapticFeedback(HapticFeedbackConstants.CLOCK_TICK) }
    fun confirm(view: View) { if (enabled) view.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY) }
}

/**
 * The app's tap behaviour: the element sinks slightly while pressed (spring), a light
 * haptic tick on release, then [onClick]. Disabled elements don't react at all.
 */
fun Modifier.pressable(
    enabled: Boolean = true,
    pressedScale: Float = 0.9f,
    haptic: Boolean = true,
    onLongPress: (() -> Unit)? = null,
    onClick: () -> Unit,
): Modifier = composed {
    val view = LocalView.current
    val click by rememberUpdatedState(onClick)
    val long by rememberUpdatedState(onLongPress)
    var pressed by remember { mutableStateOf(false) }
    val scale by animateFloatAsState(if (pressed) pressedScale else 1f, Dp.pressSpring, label = "press")
    this
        .graphicsLayer { scaleX = scale; scaleY = scale }
        .pointerInput(enabled) {
            if (!enabled) return@pointerInput
            detectTapGestures(
                onPress = {
                    pressed = true
                    tryAwaitRelease()
                    pressed = false
                },
                onLongPress = if (long != null) { _: Offset -> if (haptic) Haptics.confirm(view); long?.invoke() } else null,
                onTap = {
                    if (haptic) Haptics.tap(view)
                    click()
                },
            )
        }
}
