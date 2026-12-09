package com.drouin.pic.canvas

import com.drouin.pic.engine.NativeEngine
import kotlin.math.PI
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.sin

/** Shape correction: a hand-drawn stroke turned into a clean line, ellipse or circle. */
class QuickShape private constructor(
    val kind: Int,              // 1 line, 2 ellipse, 3 circle
    val params: FloatArray,
) {
    val closed: Boolean get() = kind != LINE

    /** The shape as a polyline in screen coordinates, starting where the stroke began. */
    fun points(): FloatArray {
        if (kind == LINE) return floatArrayOf(params[0], params[1], params[2], params[3])
        val cx = params[0]; val cy = params[1]; val rx = params[2]; val ry = params[3]
        val rot = params[4]; val start = params[5]; val dir = if (params[6] < 0) -1.0 else 1.0
        // Roughly one point every 5 px of outline.
        val perimeter = PI * (3 * (rx + ry) - kotlin.math.sqrt(((3 * rx + ry) * (rx + 3 * ry)).toDouble()))
        val n = (perimeter / 5).toInt().coerceIn(48, 720)
        val cr = cos(rot.toDouble()); val sr = sin(rot.toDouble())
        return FloatArray(n * 2) { k ->
            val t = start + dir * 2 * PI * (k / 2) / n
            val u = rx * cos(t); val v = ry * sin(t)
            if (k % 2 == 0) (cx + u * cr - v * sr).toFloat() else (cy + u * sr + v * cr).toFloat()
        }
    }

    /** Ellipse -> perfect circle with the same centre (second finger tap). */
    fun asCircle(): QuickShape? {
        if (kind != ELLIPSE) return null
        val p = params.copyOf()
        val r = (p[2] + p[3]) / 2
        // keep the start point's direction from the centre
        val start = p[5].toDouble()
        val u = p[2] * cos(start); val v = p[3] * sin(start)
        val ang = kotlin.math.atan2(v, u)
        p[2] = r; p[3] = r; p[5] = ang.toFloat()
        return QuickShape(CIRCLE, p)
    }

    companion object {
        const val LINE = 1
        const val ELLIPSE = 2
        const val CIRCLE = 3

        /** points = x,y pairs. strict = automatic mode (only clearly intended shapes). */
        fun fit(points: FloatArray, strict: Boolean): QuickShape? {
            if (points.size < 8) return null
            val r = NativeEngine.nativeFitShape(points, strict) ?: return null
            val kind = r[0].toInt()
            return QuickShape(kind, r.copyOfRange(1, r.size)).takeIf { kind in 1..3 }
        }

        fun length(points: FloatArray): Float {
            var l = 0f
            var i = 2
            while (i + 1 < points.size) { l += hypot(points[i] - points[i - 2], points[i + 1] - points[i - 1]); i += 2 }
            return l
        }
    }
}
