package com.drouin.pic.engine

import org.json.JSONObject
import kotlin.math.abs
import kotlin.math.max
import kotlin.math.min

/** Straight RGB colour, components 0..1, with HSV helpers for the picker. */
data class Rgb(val r: Float, val g: Float, val b: Float) {
    fun toArgb(): Int =
        (0xFF shl 24) or ((r * 255 + 0.5f).toInt() shl 16) or ((g * 255 + 0.5f).toInt() shl 8) or (b * 255 + 0.5f).toInt()

    fun hex(): String = String.format("#%06X", toArgb() and 0xFFFFFF)

    /** Returns (hue 0..360, saturation 0..1, value 0..1). */
    fun toHsv(): Triple<Float, Float, Float> {
        val mx = max(r, max(g, b))
        val mn = min(r, min(g, b))
        val d = mx - mn
        val h = when {
            d == 0f -> 0f
            mx == r -> 60f * (((g - b) / d) % 6f)
            mx == g -> 60f * ((b - r) / d + 2f)
            else -> 60f * ((r - g) / d + 4f)
        }.let { if (it < 0) it + 360f else it }
        val s = if (mx == 0f) 0f else d / mx
        return Triple(h, s, mx)
    }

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

        fun fromArgb(argb: Int) = Rgb(
            ((argb shr 16) and 0xFF) / 255f, ((argb shr 8) and 0xFF) / 255f, (argb and 0xFF) / 255f,
        )

        /** Parses "#RRGGBB", "RRGGBB" or "#RGB"; null when invalid. */
        fun parseHex(text: String): Rgb? {
            var t = text.trim().removePrefix("#")
            if (t.length == 3) t = t.map { "$it$it" }.joinToString("")
            if (t.length != 6 || !t.all { it.isDigit() || it.lowercaseChar() in 'a'..'f' }) return null
            return fromArgb(t.toLong(16).toInt())
        }
    }
}

/**
 * All parameters of a brush. Every field here is wired to the engine; brushes in
 * the library are just named sets of these values, so new brushes never need code.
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
    val grain: Float = 0f,            // paper texture, 0..1
    val grainScale: Float = 1f,       // 0.25..4
    val scatter: Float = 0f,          // random offset in diameters, 0..10
    val sizeJitter: Float = 0f,
    val opacityJitter: Float = 0f,
    val angleJitter: Float = 0f,
    val dabsPerStep: Int = 1,
    val wetMix: Float = 0f,           // wet media: how much canvas colour the brush picks up
    val paintLoad: Float = 1f,        // 1 = never runs out
    val smudge: Boolean = false,      // drags existing colour, adds none
    val bristles: Float = 0f,         // streaks across the tip
    val angleFollowsStroke: Boolean = false,
    val hueJitter: Float = 0f,        // colour dynamics
    val satJitter: Float = 0f,
    val valJitter: Float = 0f,
    val colorJitterPerStroke: Boolean = false,
    val taperStart: Float = 0f,       // entry taper length, canvas px
    val taperEnd: Float = 0f,         // exit taper length, canvas px
    val taperMin: Float = 0.1f,       // tip size, fraction of full size
    val fingerPressure: Float = 0.6f, // finger: simulated pressure from speed (0 = off)
    val tipId: String = "",           // stamp shape stored by BrushTips ("" = round brush)
) {
    fun toJson(): JSONObject = JSONObject().apply {
        put("size", size.toDouble()); put("opacity", opacity.toDouble()); put("flow", flow.toDouble())
        put("hardness", hardness.toDouble()); put("spacing", spacing.toDouble())
        put("stabilization", stabilization.toDouble()); put("pressureSize", pressureSize.toDouble())
        put("pressureOpacity", pressureOpacity.toDouble()); put("angle", angle.toDouble())
        put("roundness", roundness.toDouble()); put("tiltRoundness", tiltRoundness.toDouble())
        put("velocitySize", velocitySize.toDouble()); put("grain", grain.toDouble())
        put("grainScale", grainScale.toDouble()); put("scatter", scatter.toDouble())
        put("sizeJitter", sizeJitter.toDouble()); put("opacityJitter", opacityJitter.toDouble())
        put("angleJitter", angleJitter.toDouble()); put("dabsPerStep", dabsPerStep)
        put("wetMix", wetMix.toDouble()); put("paintLoad", paintLoad.toDouble()); put("smudge", smudge)
        put("bristles", bristles.toDouble()); put("angleFollowsStroke", angleFollowsStroke)
        put("hueJitter", hueJitter.toDouble()); put("satJitter", satJitter.toDouble()); put("valJitter", valJitter.toDouble())
        put("colorJitterPerStroke", colorJitterPerStroke)
        put("taperStart", taperStart.toDouble()); put("taperEnd", taperEnd.toDouble())
        put("taperMin", taperMin.toDouble()); put("fingerPressure", fingerPressure.toDouble())
        if (tipId.isNotEmpty()) put("tipId", tipId)
    }

    companion object {
        fun fromJson(o: JSONObject): BrushSettings {
            val d = BrushSettings()
            fun f(k: String, def: Float) = if (o.has(k)) o.getDouble(k).toFloat() else def
            return BrushSettings(
                size = f("size", d.size), opacity = f("opacity", d.opacity), flow = f("flow", d.flow),
                hardness = f("hardness", d.hardness), spacing = f("spacing", d.spacing),
                stabilization = f("stabilization", d.stabilization), pressureSize = f("pressureSize", d.pressureSize),
                pressureOpacity = f("pressureOpacity", d.pressureOpacity), angle = f("angle", d.angle),
                roundness = f("roundness", d.roundness), tiltRoundness = f("tiltRoundness", d.tiltRoundness),
                velocitySize = f("velocitySize", d.velocitySize), grain = f("grain", d.grain),
                grainScale = f("grainScale", d.grainScale), scatter = f("scatter", d.scatter),
                sizeJitter = f("sizeJitter", d.sizeJitter), opacityJitter = f("opacityJitter", d.opacityJitter),
                angleJitter = f("angleJitter", d.angleJitter),
                dabsPerStep = if (o.has("dabsPerStep")) o.getInt("dabsPerStep") else d.dabsPerStep,
                wetMix = f("wetMix", d.wetMix), paintLoad = f("paintLoad", d.paintLoad),
                smudge = o.optBoolean("smudge", d.smudge), bristles = f("bristles", d.bristles),
                angleFollowsStroke = o.optBoolean("angleFollowsStroke", d.angleFollowsStroke),
                hueJitter = f("hueJitter", d.hueJitter), satJitter = f("satJitter", d.satJitter), valJitter = f("valJitter", d.valJitter),
                colorJitterPerStroke = o.optBoolean("colorJitterPerStroke", d.colorJitterPerStroke),
                taperStart = f("taperStart", d.taperStart), taperEnd = f("taperEnd", d.taperEnd),
                taperMin = f("taperMin", d.taperMin), fingerPressure = f("fingerPressure", d.fingerPressure),
                tipId = o.optString("tipId", ""),
            )
        }
    }
}
