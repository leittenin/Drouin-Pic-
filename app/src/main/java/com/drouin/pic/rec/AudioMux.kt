package com.drouin.pic.rec

import android.media.MediaCodec
import android.media.MediaCodecInfo
import android.media.MediaExtractor
import android.media.MediaFormat
import android.media.MediaMuxer
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * Puts a soundtrack under a silent MP4. Any audio the phone can decode (MP3, AAC/M4A,
 * WAV, OGG, FLAC...) is decoded to PCM and re-encoded as AAC, so the result plays
 * everywhere. The sound starts at [offsetUs] in the source; each animation pass of
 * [passUs] restarts it, so a loop stays in sync with its frames.
 */
object AudioMux {
    private class Sample(val data: ByteArray, val ptsUs: Long, val flags: Int)

    /** Returns null on success, or a short reason. */
    fun addSoundtrack(video: File, audio: File, offsetUs: Long, passUs: Long, out: File): String? {
        val (fmt, pass) = encodePass(audio, offsetUs, passUs) ?: return "Não foi possível ler o som escolhido."
        if (pass.isEmpty()) return "O som escolhido termina antes do ponto de início."
        val vx = MediaExtractor()
        var muxer: MediaMuxer? = null
        try {
            vx.setDataSource(video.absolutePath)
            val vt = (0 until vx.trackCount).first { vx.getTrackFormat(it).getString(MediaFormat.KEY_MIME)?.startsWith("video/") == true }
            val vfmt = vx.getTrackFormat(vt)
            val videoUs = if (vfmt.containsKey(MediaFormat.KEY_DURATION)) vfmt.getLong(MediaFormat.KEY_DURATION) else passUs
            muxer = MediaMuxer(out.absolutePath, MediaMuxer.OutputFormat.MUXER_OUTPUT_MPEG_4)
            val vOut = muxer.addTrack(vfmt)
            val aOut = muxer.addTrack(fmt)
            muxer.start()
            vx.selectTrack(vt)
            val buf = ByteBuffer.allocate(4 * 1024 * 1024)
            val info = MediaCodec.BufferInfo()
            while (true) {
                val n = vx.readSampleData(buf, 0)
                if (n < 0) break
                info.set(0, n, vx.sampleTime, if (vx.sampleFlags and MediaExtractor.SAMPLE_FLAG_SYNC != 0) MediaCodec.BUFFER_FLAG_KEY_FRAME else 0)
                muxer.writeSampleData(vOut, buf, info)
                vx.advance()
            }
            // The pass repeats until the video ends.
            var base = 0L
            while (base < videoUs) {
                for (s in pass) {
                    val t = base + s.ptsUs
                    if (t >= videoUs) break
                    val b = ByteBuffer.wrap(s.data)
                    info.set(0, s.data.size, t, s.flags)
                    muxer.writeSampleData(aOut, b, info)
                }
                base += passUs.coerceAtLeast(1)
            }
            muxer.stop()
            return null
        } catch (t: Throwable) {
            return "Não foi possível juntar o som ao vídeo."
        } finally {
            vx.release()
            runCatching { muxer?.release() }
        }
    }

    /** Decodes [offsetUs, offsetUs + passUs) of the source and encodes it as AAC. */
    private fun encodePass(audio: File, offsetUs: Long, passUs: Long): Pair<MediaFormat, List<Sample>>? {
        val ex = MediaExtractor()
        var dec: MediaCodec? = null
        var enc: MediaCodec? = null
        try {
            ex.setDataSource(audio.absolutePath)
            val at = (0 until ex.trackCount).firstOrNull { ex.getTrackFormat(it).getString(MediaFormat.KEY_MIME)?.startsWith("audio/") == true } ?: return null
            val inFmt = ex.getTrackFormat(at)
            ex.selectTrack(at)
            ex.seekTo(offsetUs, MediaExtractor.SEEK_TO_PREVIOUS_SYNC)
            dec = MediaCodec.createDecoderByType(inFmt.getString(MediaFormat.KEY_MIME)!!)
            dec.configure(inFmt, null, null, 0)
            dec.start()
            var rate = inFmt.getInteger(MediaFormat.KEY_SAMPLE_RATE)
            var channels = inFmt.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
            val samples = ArrayList<Sample>()
            var outFmt: MediaFormat? = null
            val info = MediaCodec.BufferInfo()
            var inputDone = false
            var decodeDone = false
            var pending = ByteArray(0)       // PCM waiting for the encoder
            var framesIn = 0L                // PCM frames given to the encoder
            var targetFrames = Long.MAX_VALUE
            var encInputDone = false

            fun startEncoder() {
                val f = MediaFormat.createAudioFormat(MediaFormat.MIMETYPE_AUDIO_AAC, rate, channels.coerceIn(1, 2)).apply {
                    setInteger(MediaFormat.KEY_AAC_PROFILE, MediaCodecInfo.CodecProfileLevel.AACObjectLC)
                    setInteger(MediaFormat.KEY_BIT_RATE, 160_000)
                    setInteger(MediaFormat.KEY_MAX_INPUT_SIZE, 64 * 1024)
                }
                enc = MediaCodec.createEncoderByType(MediaFormat.MIMETYPE_AUDIO_AAC).also { it.configure(f, null, null, MediaCodec.CONFIGURE_FLAG_ENCODE); it.start() }
                targetFrames = passUs * rate / 1_000_000L
            }

            fun drainEncoder(wait: Boolean): Boolean {  // true = end of stream reached
                val e = enc ?: return false
                while (true) {
                    val idx = e.dequeueOutputBuffer(info, if (wait) 10_000 else 0)
                    when {
                        idx == MediaCodec.INFO_TRY_AGAIN_LATER -> return false
                        idx == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED -> outFmt = e.outputFormat
                        idx >= 0 -> {
                            val ob = e.getOutputBuffer(idx)
                            if (ob != null && info.size > 0 && info.flags and MediaCodec.BUFFER_FLAG_CODEC_CONFIG == 0) {
                                val d = ByteArray(info.size)
                                ob.position(info.offset); ob.get(d)
                                samples.add(Sample(d, info.presentationTimeUs, info.flags and MediaCodec.BUFFER_FLAG_KEY_FRAME))
                            }
                            val end = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
                            e.releaseOutputBuffer(idx, false)
                            if (end) return true
                        }
                    }
                }
            }

            fun feedEncoder(final: Boolean) {
                val e = enc ?: return
                val frameBytes = 2 * channels.coerceIn(1, 2)
                while (!encInputDone) {
                    val remainingFrames = targetFrames - framesIn
                    if (remainingFrames <= 0 || (final && pending.isEmpty())) {
                        val i = e.dequeueInputBuffer(10_000)
                        if (i < 0) return
                        e.queueInputBuffer(i, 0, 0, framesIn * 1_000_000L / rate, MediaCodec.BUFFER_FLAG_END_OF_STREAM)
                        encInputDone = true
                        return
                    }
                    if (pending.size < frameBytes) return
                    val i = e.dequeueInputBuffer(10_000)
                    if (i < 0) { drainEncoder(false); continue }
                    val ib = e.getInputBuffer(i)!!
                    ib.clear()
                    var bytes = minOf(pending.size, ib.remaining(), (remainingFrames * frameBytes).toInt().coerceAtLeast(0))
                    bytes -= bytes % frameBytes
                    ib.put(pending, 0, bytes)
                    e.queueInputBuffer(i, 0, bytes, framesIn * 1_000_000L / rate, 0)
                    framesIn += bytes / frameBytes
                    pending = pending.copyOfRange(bytes, pending.size)
                    drainEncoder(false)
                }
            }

            var guard = 0
            while (!decodeDone && guard++ < 2_000_000) {
                if (!inputDone) {
                    val i = dec.dequeueInputBuffer(10_000)
                    if (i >= 0) {
                        val ib = dec.getInputBuffer(i)!!
                        val n = ex.readSampleData(ib, 0)
                        if (n < 0) { dec.queueInputBuffer(i, 0, 0, 0, MediaCodec.BUFFER_FLAG_END_OF_STREAM); inputDone = true }
                        else { dec.queueInputBuffer(i, 0, n, ex.sampleTime, 0); ex.advance() }
                    }
                }
                val o = dec.dequeueOutputBuffer(info, 10_000)
                if (o == MediaCodec.INFO_OUTPUT_FORMAT_CHANGED) {
                    val f = dec.outputFormat
                    if (f.containsKey(MediaFormat.KEY_PCM_ENCODING) && f.getInteger(MediaFormat.KEY_PCM_ENCODING) != android.media.AudioFormat.ENCODING_PCM_16BIT) return null
                    rate = f.getInteger(MediaFormat.KEY_SAMPLE_RATE)
                    channels = f.getInteger(MediaFormat.KEY_CHANNEL_COUNT)
                } else if (o >= 0) {
                    if (enc == null) startEncoder()
                    val ob = dec.getOutputBuffer(o)
                    if (ob != null && info.size > 0) {
                        ob.position(info.offset); ob.limit(info.offset + info.size)
                        var pcm = ByteArray(info.size).also { ob.get(it) }
                        // Mono/stereo only: extra channels are dropped (first two kept).
                        if (channels > 2) pcm = downmix(pcm, channels)
                        val frameBytes = 2 * channels.coerceIn(1, 2)
                        // Skip what comes before the start point.
                        if (info.presentationTimeUs < offsetUs) {
                            val skipFrames = ((offsetUs - info.presentationTimeUs) * rate / 1_000_000L).toInt()
                            val skip = (skipFrames * frameBytes).coerceAtMost(pcm.size)
                            pcm = pcm.copyOfRange(skip, pcm.size)
                        }
                        pending += pcm
                    }
                    val end = info.flags and MediaCodec.BUFFER_FLAG_END_OF_STREAM != 0
                    dec.releaseOutputBuffer(o, false)
                    feedEncoder(false)
                    if (end || framesIn >= targetFrames) decodeDone = true
                }
            }
            if (enc == null) return null
            feedEncoder(true)
            var waits = 0
            while (!drainEncoder(true) && waits++ < 500) feedEncoder(true)
            val f = outFmt ?: return null
            return f to samples
        } catch (t: Throwable) {
            return null
        } finally {
            ex.release()
            runCatching { dec?.stop() }; runCatching { dec?.release() }
            runCatching { enc?.stop() }; runCatching { enc?.release() }
        }
    }

    private fun downmix(pcm: ByteArray, channels: Int): ByteArray {
        val src = ByteBuffer.wrap(pcm).order(ByteOrder.LITTLE_ENDIAN).asShortBuffer()
        val frames = src.remaining() / channels
        val out = ByteBuffer.allocate(frames * 4).order(ByteOrder.LITTLE_ENDIAN)
        for (i in 0 until frames) { out.putShort(src.get(i * channels)); out.putShort(src.get(i * channels + 1)) }
        return out.array()
    }
}
