package com.drouin.pic.engine

import android.database.Cursor
import android.database.sqlite.SQLiteDatabase
import android.graphics.BitmapFactory
import java.io.File

/**
 * Clip Studio Paint brushes (.sut, "sub tool"). The file is an SQLite database:
 * - Node: the brush name (NodeName) and which Variant row holds its settings (NodeVariantID).
 * - Variant: the settings, one column each (BrushSize in px, Opacity 0–100, BrushHardness 0–100...).
 * - MaterialFile: the images the brush uses (tip shapes, sometimes a paper texture). Each
 *   FileData blob wraps a PNG after Clip Studio's own header; the last PNG in it is the image.
 *   Patterns are drawn in black: dark/opaque = paint.
 *
 * What comes across: name, size, opacity, hardness (round brushes) and every tip image.
 * Clip Studio's own dynamics (its pressure curves, ink mixing, multi-tip sequences, texture
 * blending) use a different engine and are not converted; the app's defaults are used instead.
 */
internal object ClipStudio {
    fun read(bytes: ByteArray, offset: Int, base: String): BrushImport.Result {
        val tmp = File.createTempFile("brush", ".sut")
        try {
            tmp.outputStream().use { it.write(bytes, offset, bytes.size - offset) }
            val db = try {
                SQLiteDatabase.openDatabase(tmp.path, null, SQLiteDatabase.OPEN_READONLY or SQLiteDatabase.NO_LOCALIZED_COLLATORS)
            } catch (e: Exception) {
                error("o arquivo do Clip Studio está danificado")
            }
            db.use { return parse(it, base) }
        } finally {
            tmp.delete()
            File(tmp.path + "-journal").delete()
        }
    }

    private fun tables(db: SQLiteDatabase): Set<String> =
        db.rawQuery("SELECT name FROM sqlite_master WHERE type='table'", null).use { c ->
            buildSet { while (c.moveToNext()) add(c.getString(0)) }
        }

    private fun parse(db: SQLiteDatabase, base: String): BrushImport.Result {
        val t = tables(db)
        if ("Variant" !in t && "MaterialFile" !in t) error("não é um pincel do Clip Studio (faltam as tabelas de pincel)")

        // Name: the first named node that points at settings (a .sut holds one brush).
        var name = base
        var variantId: Long? = null
        if ("Node" in t) runCatching {
            db.rawQuery("SELECT * FROM Node", null).use { c ->
                val iName = c.getColumnIndex("NodeName"); val iVar = c.getColumnIndex("NodeVariantID")
                while (c.moveToNext()) {
                    val n = if (iName >= 0 && !c.isNull(iName)) c.getString(iName) else null
                    val v = if (iVar >= 0 && !c.isNull(iVar)) c.getLong(iVar) else null
                    if (v != null && v != 0L && !n.isNullOrBlank()) { name = n.trim(); variantId = v; break }
                    if (!n.isNullOrBlank() && name == base) name = n.trim()
                }
            }
        }
        name = name.take(40)

        // Settings: the node's Variant row (or the first one).
        val p = HashMap<String, Double>()
        if ("Variant" in t) runCatching {
            val q = if (variantId != null) db.rawQuery("SELECT * FROM Variant WHERE VariantID = ?", arrayOf(variantId.toString())) else null
            val c = q?.takeIf { it.count > 0 } ?: run { q?.close(); db.rawQuery("SELECT * FROM Variant LIMIT 1", null) }
            c.use { if (it.moveToFirst()) readNumbers(it, p) }
        }
        val size = p["BrushSize"]?.toFloat()?.takeIf { it > 0f }?.coerceIn(1f, 300f)
        val opacity = p["Opacity"]?.toFloat()?.let { (it / 100f).coerceIn(0.05f, 1f) } ?: 1f
        val hardness = p["BrushHardness"]?.toFloat()?.let { (it / 100f).coerceIn(0f, 1f) }

        // Images.
        val tips = ArrayList<Triple<ByteArray, Int, Int>>()
        if ("MaterialFile" in t) runCatching {
            db.rawQuery("SELECT FileData FROM MaterialFile", null).use { c ->
                while (c.moveToNext()) {
                    if (c.isNull(0)) continue
                    val png = lastPng(c.getBlob(0)) ?: continue
                    val bmp = BitmapFactory.decodeByteArray(png, 0, png.size) ?: continue
                    if (bmp.width in 1..4096 && bmp.height in 1..4096) tips.add(Triple(shapeOf(bmp), bmp.width, bmp.height))
                    bmp.recycle()
                }
            }
        }

        val out = ArrayList<Pair<String, BrushSettings>>()
        tips.forEachIndexed { k, (gray, w, h) ->
            val id = BrushTips.save(gray, w, h)
            val s = BrushImport.stampFor(id, size ?: maxOf(w, h).toFloat().coerceAtMost(120f), 0.15f).copy(opacity = opacity)
            out.add((if (tips.size == 1) name else "$name ${k + 1}").take(40) to s)
        }
        if (out.isEmpty()) {
            // A round brush with no image: size, hardness and opacity are all it needs.
            if (p.isEmpty()) error("o pincel do Clip Studio não tem forma nem configurações que o app consiga ler")
            out.add(name to BrushSettings(size = size ?: 20f, opacity = opacity, hardness = hardness ?: 0.85f,
                spacing = 0.1f, pressureSize = 0.8f, pressureOpacity = 0.2f))
        }
        return BrushImport.Result(out, "Clip Studio")
    }

    private fun readNumbers(c: Cursor, into: MutableMap<String, Double>) {
        for (i in 0 until c.columnCount) {
            when (c.getType(i)) {
                Cursor.FIELD_TYPE_INTEGER -> into[c.getColumnName(i)] = c.getLong(i).toDouble()
                Cursor.FIELD_TYPE_FLOAT -> into[c.getColumnName(i)] = c.getDouble(i)
            }
        }
    }

    /** The last complete PNG inside a blob (from its signature to the end of its IEND chunk). */
    internal fun lastPng(b: ByteArray): ByteArray? {
        val sig = byteArrayOf(0x89.toByte(), 'P'.code.toByte(), 'N'.code.toByte(), 'G'.code.toByte(), 0x0D, 0x0A, 0x1A, 0x0A)
        val iend = "IEND".toByteArray(Charsets.ISO_8859_1)
        val start = lastIndexOf(b, sig, b.size - sig.size)
        if (start < 0) return null
        var end = -1
        var from = start
        while (true) { val e = indexOf(b, iend, from); if (e < 0) break; end = e; from = e + 1 }
        if (end < 0 || end + 8 > b.size) return null
        return b.copyOfRange(start, end + 8)  // "IEND" + 4-byte CRC
    }

    private fun indexOf(b: ByteArray, pat: ByteArray, from: Int): Int {
        var i = maxOf(0, from)
        while (i <= b.size - pat.size) {
            var k = 0
            while (k < pat.size && b[i + k] == pat[k]) k++
            if (k == pat.size) return i
            i++
        }
        return -1
    }

    private fun lastIndexOf(b: ByteArray, pat: ByteArray, from: Int): Int {
        var i = minOf(from, b.size - pat.size)
        while (i >= 0) {
            var k = 0
            while (k < pat.size && b[i + k] == pat[k]) k++
            if (k == pat.size) return i
            i--
        }
        return -1
    }

    /** Clip Studio patterns: black (and opaque) is paint. Both alpha and darkness count. */
    private fun shapeOf(bmp: android.graphics.Bitmap): ByteArray {
        val w = bmp.width; val h = bmp.height
        val px = IntArray(w * h)
        bmp.getPixels(px, 0, w, 0, 0, w, h)
        val out = ByteArray(w * h) { i ->
            val c = px[i]
            val a = c ushr 24
            val lum = ((c shr 16 and 255) * 299 + (c shr 8 and 255) * 587 + (c and 255) * 114) / 1000
            (a * (255 - lum) / 255).toByte()
        }
        // A light pattern on transparency would come out empty: then the alpha alone is the shape.
        if (out.all { (it.toInt() and 255) < 8 } && px.any { (it ushr 24) > 8 && (it ushr 24) < 255 || (it ushr 24) == 0 }) {
            for (i in px.indices) out[i] = (px[i] ushr 24).toByte()
        }
        return out
    }
}
