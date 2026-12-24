package com.drouin.pic.engine

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.util.Base64
import org.json.JSONObject
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.util.zip.ZipInputStream

/**
 * Brushes from outside the app. Recognised by content, not by file name:
 * - Photoshop .abr (v1/v2 and CS+): every sampled tip, with its name, size,
 *   spacing, angle and roundness when the file has them; computed round brushes too.
 * - Procreate .brush / .brushset (zip): the shape image of each brush.
 * - Clip Studio Paint .sut (SQLite): name, size, opacity and every tip image it carries.
 * - Drouin Pic .dpbrush (JSON), with its stamp image embedded.
 * - Any image (PNG, JPEG, WebP): becomes the stamp of a new brush.
 */
object BrushImport {
    class Result(val brushes: List<Pair<String, BrushSettings>>, val kind: String)

    fun import(bytes: ByteArray, fileName: String): Result {
        val base = fileName.substringBeforeLast('.').ifBlank { "Pincel" }.take(32)
        return when {
            isZip(bytes) -> procreate(bytes, base)
            isJson(bytes) -> drouin(bytes)
            sqliteOffset(bytes) >= 0 -> ClipStudio.read(bytes, sqliteOffset(bytes), base)
            isAbr(bytes, fileName) -> abr(bytes, base)
            fileName.endsWith(".sut", ignoreCase = true) || fileName.endsWith(".sutg", ignoreCase = true) ->
                error("este arquivo .sut não é um banco de pincéis do Clip Studio que o app reconheça (pode estar danificado ou ser de uma versão que guarda os dados de outro jeito)")
            else -> image(bytes, base) ?: error("formato não reconhecido (use .abr, .sut, .brushset, .brush, .dpbrush ou uma imagem)")
        }
    }

    private fun isZip(b: ByteArray) = b.size > 4 && b[0] == 'P'.code.toByte() && b[1] == 'K'.code.toByte()
    /** Where the SQLite database starts (Clip Studio .sut), or -1. */
    private fun sqliteOffset(b: ByteArray): Int {
        val sig = "SQLite format 3\u0000".toByteArray(Charsets.ISO_8859_1)
        val limit = minOf(b.size - sig.size, 4096)
        for (o in 0..limit) {
            var ok = true
            for (k in sig.indices) if (b[o + k] != sig[k]) { ok = false; break }
            if (ok) return o
        }
        return -1
    }

    internal fun stampFor(tipId: String, diameter: Float, spacing: Float) = stamp(tipId, diameter, spacing, 0f, 1f)

    private fun isJson(b: ByteArray) = b.firstOrNull { it > ' '.code.toByte() } == '{'.code.toByte()
    private fun isAbr(b: ByteArray, name: String): Boolean {
        if (b.size < 4) return false
        val v = ((b[0].toInt() and 255) shl 8) or (b[1].toInt() and 255)
        return name.endsWith(".abr", ignoreCase = true) || v in listOf(1, 2, 6, 7, 10) && b[2].toInt() == 0
    }

    /** Defaults for a stamp brush: pressure changes size and opacity, no tapering. */
    private fun stamp(tipId: String, diameter: Float, spacing: Float, angle: Float, roundness: Float) = BrushSettings(
        size = diameter.coerceIn(2f, 300f), hardness = 1f, spacing = spacing.coerceIn(0.02f, 2f),
        angle = angle, roundness = roundness.coerceIn(0.05f, 1f), pressureSize = 0.4f, pressureOpacity = 0.5f,
        tiltRoundness = 0f, stabilization = 0.1f, tipId = tipId,
    )

    private fun abr(bytes: ByteArray, base: String): Result {
        val packed = NativeEngine.nativeReadAbr(bytes) ?: error("não é um arquivo de pincéis do Photoshop que o app consiga ler")
        val bb = ByteBuffer.wrap(packed).order(ByteOrder.LITTLE_ENDIAN)
        val n = bb.int
        val out = ArrayList<Pair<String, BrushSettings>>()
        repeat(n) { k ->
            val nameBytes = ByteArray(bb.int).also { bb.get(it) }
            val w = bb.int; val h = bb.int
            val dia = bb.float; val sp = bb.float; val ang = bb.float; val rnd = bb.float; val hard = bb.float
            val gray = ByteArray(w * h).also { bb.get(it) }
            val name = String(nameBytes, Charsets.UTF_8).ifBlank { "$base ${k + 1}" }.take(40)
            val settings = if (w > 0 && h > 0) {
                stamp(BrushTips.save(gray, w, h), if (dia > 0) dia else maxOf(w, h).toFloat(), if (sp > 0) sp else 0.25f, ang, rnd)
            } else {
                BrushSettings(size = (if (dia > 0) dia else 20f).coerceIn(1f, 300f), hardness = if (hard >= 0) hard else 1f,
                    spacing = if (sp > 0) sp.coerceIn(0.02f, 2f) else 0.1f, angle = ang, roundness = rnd.coerceIn(0.05f, 1f),
                    pressureSize = 0.5f, pressureOpacity = 0.4f, tiltRoundness = 0f)
            }
            out.add(name to settings)
        }
        return Result(out, "Photoshop")
    }

    /** Procreate: each brush folder has Shape.png (white = paint). */
    private fun procreate(bytes: ByteArray, base: String): Result {
        val out = ArrayList<Pair<String, BrushSettings>>()
        ZipInputStream(bytes.inputStream()).use { zip ->
            var e = zip.nextEntry
            while (e != null) {
                val name = e.name
                if (!e.isDirectory && name.substringAfterLast('/').equals("Shape.png", ignoreCase = true)) {
                    val img = zip.readBytes()
                    BitmapFactory.decodeByteArray(img, 0, img.size)?.let { bmp ->
                        val gray = grayOf(bmp, darkIsPaint = false)
                        val id = BrushTips.save(gray, bmp.width, bmp.height)
                        out.add("$base ${out.size + 1}" to stamp(id, 40f, 0.15f, 0f, 1f).copy(angleFollowsStroke = false))
                        bmp.recycle()
                    }
                }
                e = zip.nextEntry
            }
        }
        if (out.isEmpty()) error("nenhuma forma de pincel encontrada no arquivo do Procreate")
        return Result(out, "Procreate")
    }

    private fun drouin(bytes: ByteArray): Result {
        val o = JSONObject(bytes.decodeToString())
        if (o.optString("format") != "drouin-brush") error("não é um pincel do Drouin Pic")
        var settings = BrushSettings.fromJson(o.getJSONObject("settings"))
        o.optJSONObject("tip")?.let { t ->
            val g = Base64.decode(t.getString("data"), Base64.DEFAULT)
            val w = t.getInt("w"); val h = t.getInt("h")
            require(g.size == w * h)
            settings = settings.copy(tipId = BrushTips.save(g, w, h))
        } ?: run { if (settings.tipId.isNotEmpty() && BrushTips.load(settings.tipId) == null) settings = settings.copy(tipId = "") }
        return Result(listOf(o.optString("name", "Pincel importado").take(40) to settings), "Drouin Pic")
    }

    private fun image(bytes: ByteArray, base: String): Result? {
        val bmp = BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: return null
        val gray = grayOf(bmp, darkIsPaint = true)
        val id = BrushTips.save(gray, bmp.width, bmp.height)
        bmp.recycle()
        return Result(listOf(base to stamp(id, 60f, 0.2f, 0f, 1f)), "imagem")
    }

    /**
     * Image -> tip. With transparency, the alpha is the shape. Without it, dark is paint
     * (a drawing on white paper) or, for Procreate shapes, white is paint.
     */
    fun grayOf(bmp: Bitmap, darkIsPaint: Boolean): ByteArray {
        val w = bmp.width; val h = bmp.height
        val px = IntArray(w * h)
        bmp.getPixels(px, 0, w, 0, 0, w, h)
        val hasAlpha = bmp.hasAlpha() && px.any { (it ushr 24) < 250 }
        return ByteArray(w * h) { i ->
            val c = px[i]
            val a = c ushr 24
            val lum = ((c shr 16 and 255) * 299 + (c shr 8 and 255) * 587 + (c and 255) * 114) / 1000
            val v = when {
                hasAlpha && darkIsPaint -> a
                hasAlpha -> a * lum / 255
                darkIsPaint -> 255 - lum
                else -> lum
            }
            v.toByte()
        }
    }

    /** .dpbrush with the stamp image inside, so it works on another phone. */
    fun export(name: String, settings: BrushSettings): String {
        val o = JSONObject().put("format", "drouin-brush").put("version", 2).put("name", name).put("settings", settings.toJson())
        BrushTips.load(settings.tipId)?.let { (w, h, g) ->
            o.put("tip", JSONObject().put("w", w).put("h", h).put("data", Base64.encodeToString(g, Base64.NO_WRAP)))
        }
        return o.toString()
    }
}
