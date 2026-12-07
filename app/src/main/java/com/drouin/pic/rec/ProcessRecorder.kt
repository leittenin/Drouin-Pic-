package com.drouin.pic.rec

import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.graphics.Paint
import android.graphics.Rect
import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMuxer
import android.view.Surface
import org.json.JSONObject
import java.io.File
import java.io.FileOutputStream
import java.nio.ByteBuffer
import kotlin.math.roundToInt

/**
 * Records how a drawing was made, in two independent ways (both optional):
 *
 * - Steps (timelapse): after every change, the whole canvas is rendered off-screen at a
 *   fixed framing and saved as a JPEG frame. The view never moves, so the export shows
 *   the drawing growing step by step.
 * - Screen: while drawing, what the canvas shows (with zoom, rotation and panning) is
 *   encoded live into H.264 segments, one per session; idle time is skipped.
 *
 * Everything lives in "<project>.rec/" next to the project file. Not thread-safe: the
 * caller runs all calls on one background thread.
 */
class ProcessRecorder(val dir: File, canvasW: Int, canvasH: Int) {
    private val stepsDir = File(dir, "steps")
    private val screenDir = File(dir, "screen")
    private val info = File(dir, "info.json")

    /** Frame size of the step frames: canvas aspect, long side up to 1088, multiples of 16. */
    val stepW: Int
    val stepH: Int

    private var screenSize: Pair<Int, Int>? = null
    private var stepCount: Int

    init {
        stepsDir.mkdirs()
        screenDir.mkdirs()
        val long = 1088f
        val ratio = canvasW.toFloat() / canvasH.toFloat()
        if (ratio >= 1f) { stepW = 1088; stepH = even16(long / ratio) } else { stepH = 1088; stepW = even16(long * ratio) }
        stepCount = stepsDir.list()?.count { it.endsWith(".jpg") } ?: 0
        runCatching {
            if (info.exists()) {
                val o = JSONObject(info.readText())
                if (o.has("screenW")) screenSize = o.getInt("screenW") to o.getInt("screenH")
            }
        }
    }

    val steps: Int get() = stepCount
    val screenSegments: List<File> get() = screenDir.listFiles { f -> f.name.endsWith(".mp4") && f.length() > 0 }?.sortedBy { it.name } ?: emptyList()
    val hasScreen: Boolean get() = screenSegments.isNotEmpty() || screen != null
    fun bytesUsed(): Long = dir.walkTopDown().filter { it.isFile }.sumOf { it.length() }

    // ------------------------------------------------------------------ steps

    fun addStep(argb: IntArray, w: Int, h: Int) {
        if (w != stepW || h != stepH) return
        val bmp = Bitmap.createBitmap(argb, w, h, Bitmap.Config.ARGB_8888)
        val f = File(stepsDir, "%06d.jpg".format(stepCount + 1))
        FileOutputStream(f).use { bmp.compress(Bitmap.CompressFormat.JPEG, 86, it) }
        bmp.recycle()
        stepCount++
    }

    // ------------------------------------------------------------------ screen

    private var screen: VideoEncoder? = null
    private var screenFrames = 0L

    /** Fixed segment size (chosen once per project so segments can be joined). */
    fun screenFrameSize(screenW: Int, screenH: Int): Pair<Int, Int> {
        screenSize?.let { return it }
        val s = if (screenH >= screenW) 720 to 1280 else 1280 to 720
        screenSize = s
        runCatching { info.writeText(JSONObject().put("screenW", s.first).put("screenH", s.second).toString()) }
        return s
    }

    fun addScreenFrame(argb: IntArray, w: Int, h: Int) {
        val size = screenSize ?: return
        if (w != size.first || h != size.second) return
        val enc = screen ?: run {
            val n = (screenSegments.size + 1)
            VideoEncoder(File(screenDir, "seg%04d.mp4".format(n)), w, h, bitrate = 3_000_000).also { screen = it; screenFrames = 0 }
        }
        val bmp = Bitmap.createBitmap(argb, w, h, Bitmap.Config.ARGB_8888)
        enc.addFrame(bmp, screenFrames * 1_000_000L / SCREEN_FPS)
        bmp.recycle()
        screenFrames++
    }

    /** Closes the current screen segment (leaving the canvas, app in background, export). */
    fun endScreenSegment() {
        val enc = screen ?: return
        screen = null
        val ok = runCatching { enc.finish() }.isSuccess
        if (!ok || screenFrames < 2) enc.file.delete()
    }

    fun deleteAll() {
        endScreenSegment()
        stepsDir.deleteRecursively(); screenDir.deleteRecursively(); info.delete()
        stepsDir.mkdirs(); screenDir.mkdirs()
        stepCount = 0
        screenSize = null
    }

    // ------------------------------------------------------------------ export

    /**
     * Steps -> MP4. Each step is one frame at 30 fps; short drawings are slowed down so
     * the video lasts at least ~6 s, and the finished picture is held for 3 s at the end.
     */
    fun exportSteps(out: File, onProgress: (Float) -> Unit): Boolean {
        val frames = stepsDir.listFiles { f -> f.name.endsWith(".jpg") }?.sortedBy { it.name } ?: return false
        if (frames.isEmpty()) return false
        val frameUs = (6_000_000L / frames.size).coerceIn(1_000_000L / 30, 400_000L)
        val enc = VideoEncoder(out, stepW, stepH, bitrate = 8_000_000)
        var pts = 0L
        var last: Bitmap? = null
        try {
            frames.forEachIndexed { i, f ->
                val bmp = BitmapFactory.decodeFile(f.absolutePath) ?: return@forEachIndexed
                enc.addFrame(bmp, pts)
                pts += frameUs
                last?.recycle()
                last = bmp
                if (i % 10 == 0) onProgress(i.toFloat() / frames.size)
            }
            last?.let { b ->
                // Hold the final picture: a few repeated frames up to +3 s.
                for (k in 0 until 6) { enc.addFrame(b, pts); pts += 500_000L }
            }
            enc.finish()
            return true
        } catch (t: Throwable) {
            runCatching { enc.finish() }
            return false
        } finally {
            last?.recycle()
        }
    }

    /**
     * Screen segments -> one MP4 (no re-encoding: samples are copied with shifted times).
     * Returns the number of segments joined (0 = failure). Segments whose encoder setup
     * differs from the first one can't be joined and are skipped.
     */
    fun exportScreen(out: File): Pair<Int, Int> {
        endScreenSegment()
        val segs = screenSegments
        if (segs.isEmpty()) return 0 to 0
        var muxer: MediaMuxer? = null
        var track = -1
        var firstFormat: MediaFormat? = null
        var offset = 0L
        var joined = 0
        val buf = ByteBuffer.allocate(4 * 1024 * 1024)
        val bi = MediaCodec.BufferInfo()
        try {
            for (seg in segs) {
                val ex = MediaExtractor()
                try {
                    ex.setDataSource(seg.absolutePath)
                    val ti = (0 until ex.trackCount).firstOrNull { ex.getTrackFormat(it).getString(MediaFormat.KEY_MIME)?.startsWith("video/") == true } ?: continue
                    val fmt = ex.getTrackFormat(ti)
                    if (firstFormat == null) {
                        firstFormat = fmt
                        muxer = MediaMuxer(out.absolutePath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
                        track = muxer.addTrack(fmt)
                        muxer.start()
                    } else if (!sameSetup(firstFormat, fmt)) continue
                    ex.selectTrack(ti)
                    var lastPts = 0L
                    while (true) {
                        val n = ex.readSampleData(buf, 0)
                        if (n < 0) break
                        bi.set(0, n, offset + ex.sampleTime, if (ex.sampleFlags and MediaExtractor.SAMPLE_FLAG_SYNC != 0) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0)
                        lastPts = ex.sampleTime
                        muxer!!.writeSampleData(track, buf, bi)
                        ex.advance()
                    }
                    offset += lastPts + 1_000_000L / SCREEN_FPS
                    joined++
                } finally {
                    ex.release()
                }
            }
            muxer?.stop()
            return joined to segs.size
        } catch (t: Throwable) {
            return 0 to segs.size
        } finally {
            runCatching { muxer?.release() }
        }
    }

    private fun sameSetup(a: MediaFormat, b: MediaFormat): Boolean {
        fun bytes(f: MediaFormat, k: String): ByteArray? = if (f.containsKey(k)) f.getByteBuffer(k)?.let { bb ->
            val d = bb.duplicate(); d.rewind(); ByteArray(d.remaining()).also { d.get(it) }
        } else null
        return a.getInteger(MediaFormat.KEY_WIDTH) == b.getInteger(MediaFormat.KEY_WIDTH) &&
            a.getInteger(MediaFormat.KEY_HEIGHT) == b.getInteger(MediaFormat.KEY_HEIGHT) &&
            bytes(a, "csd-0").contentEquals(bytes(b, "csd-0")) && bytes(a, "csd-1").contentEquals(bytes(b, "csd-1"))
    }

    companion object {
        const val SCREEN_FPS = 15
        private fun even16(v: Float) = ((v / 16f).roundToInt() * 16).coerceAtLeast(160)
    }
}

/** H.264 encoder fed with bitmaps through its input surface, written to an MP4 file. */
class VideoEncoder(val file: File, private val w: Int, private val h: Int, bitrate: Int) {
    private val codec: MediaCodec = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_VIDEO_AVC)
    private val surface: Surface
    private val muxer = MediaMuxer(file.absolutePath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
    private var track = -1
    private var started = false
    private val info = MediaCodec.BufferInfo()
    private val paint = Paint(Paint.FILTER_BITMAP_FLAG)

    init {
        val fmt = MediaFormat.createVideoFormat(MediaFormat.MIMETYPE_VIDEO_AVC, w, h).apply {
            setInteger(MediaFormat.KEY_COLOR_FORMAT, MediaCodecInfo.CodecCapabilities.COLOR_FormatSurface)
            setInteger(MediaFormat.KEY_BIT_RATE, bitrate)
            setInteger(MediaFormat.KEY_FRAME_RATE, 30)
            setInteger(MediaFormat.KEY_I_FRAME_INTERVAL, 1)
            // Frames must come out in the order they went in (timestamps are assigned in order).
            if (android.os.Build.VERSION.SDK_INT >= 29) setInteger(MediaFormat.KEY_MAX_B_FRAMES, 0)
        }
        try {
            codec.configure(fmt, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE)
            surface = codec.createInputSurface()
            codec.start()
        } catch (t: Throwable) {
            codec.release(); muxer.release(); file.delete()
            throw t
        }
    }

    fun addFrame(bmp: Bitmap, ptsUs: Long) {
        val canvas = surface.lockHardwareCanvas()
        try {
            canvas.drawColor(android.graphics.Color.WHITE)
            canvas.drawBitmap(bmp, null, Rect(0, 0, w, h), paint)
        } finally {
            surface.unlockCanvasAndPost(canvas)
        }
        // A Canvas can't set the frame time (frames carry the system clock), so our
        // timestamps are applied when draining, in submission order.
        pending.addLast(ptsUs)
        drain(false)
    }

    private val pending = ArrayDeque<Long>()

    fun finish() {
        try {
            codec.signalEndOfInputStream()
            drain(true)
        } finally {
            runCatching { codec.stop() }
            codec.release()
            surface.release()
            if (started) runCatching { muxer.stop() }
            muxer.release()
        }
    }

    private fun drain(end: Boolean) {
        var idleLoops = 0
        while (true) {
            val idx = codec.dequeueOutputBuffer(info, if (end) 10_000 else 0)
            when {
                idx == MediaCodec.INFO_TRY_AGAIN_LATER -> {
                    if (!end) return
                    if (++idleLoops > 300) return  // ~3 s without output: give up waiting
                }
                idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> {
                    track = muxer.addTrack(codec.outputFormat)
                    muxer.start()
                    started = true
                }
                idx >= 0 -> {
                    val out = codec.getOutputBuffer(idx)
                    val config = info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG != 0
                    if (out != null && info.size > 0 && !config && started) {
                        info.presentationTimeUs = pending.removeFirstOrNull() ?: (lastPts + 33_333)
                        if (info.presentationTimeUs <= lastPts && wrote) info.presentationTimeUs = lastPts + 1
                        lastPts = info.presentationTimeUs
                        wrote = true
                        out.position(info.offset); out.limit(info.offset + info.size)
                        muxer.writeSampleData(track, out, info)
                    }
                    codec.releaseOutputBuffer(idx, false)
                    if (info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0) return
                }
            }
        }
    }

    private var lastPts = 0L
    private var wrote = false
}
