package com.drouin.pic.engine

import kotlin.math.abs

/** Straight RGB colour, components 0..1, with HSV helpers for the picker. */
data class Rgb(val r: Float, val g: Float, val b: Float) {
    fun toArgb(): Int =
        (0xFF shl 24) or ((r * 255 + 0.5f).toInt() shl 16) or ((g * 255 + 0.5f).toInt() shl 8) or (b * 255 + 0.5f).toInt()

    fun hex(): String = String.format("#%06X", toArgb() and 0xFFFFFF)

    companion object {
        /** h in 0..360, s and v in 0..1 */
        fun fromHsv(h: Float, s: Float, v: Float): Rgb {
            val c = v * s
            val hp = ((h % 360f) + 360f) % 360f / 60f
            val x = c * (1 - abs(hp % 2 - 1))
            val (r1, g1, b1) = when (hp.toInt()) {
                0 -> Triple(c, x, 0f)
                1 -> Triple(x, c, 0f)
                2 -> Triple(0f, c, x)
                3 -> Triple(0f, x, c)
                4 -> Triple(x, 0f, c)
                else -> Triple(c, 0f, x)
            }
            val m = v - c
            return Rgb(r1 + m, g1 + m, b1 + m)
        }
    }
}

/**
 * The settings of the brush currently in use. In this first stage there is one
 * round brush whose every parameter here is wired to the engine; the brush library
 * and editor (later stage) will store many of these.
 */
data class BrushSettings(
    val size: Float = 18f,
    val opacity: Float = 1f,
    val flow: Float = 1f,
    val hardness: Float = 0.85f,
    val spacing: Float = 0.1f,
    val stabilization: Float = 0.2f,
    val pressureSize: Float = 1f,
    val pressureOpacity: Float = 0f,
    val angle: Float = 0f,            // degrees
    val roundness: Float = 1f,        // 1 = circle
    val tiltRoundness: Float = 0.5f,  // pen tilt flattens the tip (needs a tilt-capable pen)
    val velocitySize: Float = 0f,     // -1..1, >0 thins fast strokes
    val hue: Float = 220f,
    val saturation: Float = 0.25f,
    val value: Float = 0.12f,
) {
    val color: Rgb get() = Rgb.fromHsv(hue, saturation, value)
}
