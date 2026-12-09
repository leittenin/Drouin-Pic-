package com.drouin.pic.engine

import java.io.DataInputStream
import java.io.DataOutputStream
import java.io.File
import java.security.MessageDigest

/**
 * Stamp tips (grayscale images, 255 = paint) stored as files, one per distinct image,
 * and loaded into the engine on demand. Brush settings refer to a tip by its id
 * (a content hash), so the library JSON stays small and identical tips are shared.
 */
object BrushTips {
    private var dir: File? = null
    private val handles = HashMap<String, Long>()

    fun init(folder: File) { dir = folder.also { it.mkdirs() } }

    /** Stores a tip (if new) and returns its id. Large images are reduced to 512 px. */
    fun save(gray: ByteArray, w: Int, h: Int): String {
        val (g, ww, hh) = shrink(gray, w, h, 512)
        val md = MessageDigest.getInstance("SHA-1")
        md.update(byteArrayOf((ww shr 8).toByte(), ww.toByte(), (hh shr 8).toByte(), hh.toByte()))
        md.update(g)
        val id = md.digest().take(10).joinToString("") { "%02x".format(it) }
        val f = File(dir ?: error("tips"), "$id.tip")
        if (!f.exists()) {
            val tmp = File(f.parentFile, "$id.tmp")
            DataOutputStream(tmp.outputStream().buffered()).use { o -> o.writeInt(ww); o.writeInt(hh); o.write(g) }
            tmp.renameTo(f)
        }
        return id
    }

    fun load(id: String): Triple<Int, Int, ByteArray>? {
        if (id.isEmpty()) return null
        val f = File(dir ?: return null, "$id.tip")
        if (!f.exists()) return null
        return runCatching {
            DataInputStream(f.inputStream().buffered()).use { i ->
                val w = i.readInt(); val h = i.readInt()
                require(w in 1..4096 && h in 1..4096)
                val b = ByteArray(w * h); i.readFully(b)
                Triple(w, h, b)
            }
        }.getOrNull()
    }

    /** Native handle for the engine (0 = round brush / missing file). Kept for the app's lifetime. */
    @Synchronized
    fun handle(id: String): Long {
        if (id.isEmpty()) return 0L
        handles[id]?.let { return it }
        val (w, h, g) = load(id) ?: return 0L
        val hnd = NativeEngine.nativeTipCreate(g, w, h)
        if (hnd != 0L) handles[id] = hnd
        return hnd
    }

    /** Removes tip files no brush uses any more. */
    @Synchronized
    fun prune(used: Set<String>) {
        dir?.listFiles { f -> f.name.endsWith(".tip") }?.forEach { f ->
            val id = f.name.removeSuffix(".tip")
            if (id !in used && id !in handles) f.delete()
        }
    }

    private fun shrink(g: ByteArray, w: Int, h: Int, max: Int): Triple<ByteArray, Int, Int> {
        if (w <= max && h <= max) return Triple(g, w, h)
        val k = maxOf(w, h).toFloat() / max
        val nw = maxOf(1, (w / k).toInt()); val nh = maxOf(1, (h / k).toInt())
        val out = ByteArray(nw * nh)
        for (y in 0 until nh) for (x in 0 until nw) {
            // box average over the source area
            val x0 = (x * k).toInt(); val x1 = minOf(w, ((x + 1) * k).toInt().coerceAtLeast(x0 + 1))
            val y0 = (y * k).toInt(); val y1 = minOf(h, ((y + 1) * k).toInt().coerceAtLeast(y0 + 1))
            var acc = 0; var n = 0
            for (yy in y0 until y1) for (xx in x0 until x1) { acc += g[yy * w + xx].toInt() and 255; n++ }
            out[y * nw + x] = (acc / maxOf(1, n)).toByte()
        }
        return Triple(out, nw, nh)
    }
}
