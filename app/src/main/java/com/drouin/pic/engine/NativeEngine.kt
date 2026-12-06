package com.drouin.pic.engine

import java.util.concurrent.atomic.AtomicInteger

/** Raw JNI entry points (implemented in app/src/main/cpp/engine_jni.cpp). */
internal object NativeEngine {
    init {
        System.loadLibrary("drouinpic")
    }

    external fun nativeCreate(width: Int, height: Int): Long
    external fun nativeLoad(path: String): Long
    external fun nativeDestroy(handle: Long)
    external fun nativeSurfaceCreated(handle: Long)
    external fun nativeSurfaceChanged(handle: Long, width: Int, height: Int)
    external fun nativeDrawFrame(handle: Long)
    external fun nativeSetBrush(
        handle: Long, size: Float, opacity: Float, flow: Float, hardness: Float, spacing: Float,
        stabilization: Float, pressureSize: Float, pressureOpacity: Float,
        angle: Float, roundness: Float, tiltRoundness: Float, velocitySize: Float,
        r: Float, g: Float, b: Float, erase: Boolean,
    )
    external fun nativeStrokeBegin(handle: Long, startUptimeMs: Long)
    external fun nativeStrokeAdd(handle: Long, samples: FloatArray, count: Int)
    external fun nativeStrokeEnd(handle: Long)
    external fun nativeStrokeCancel(handle: Long)
    external fun nativeUndo(handle: Long): Boolean
    external fun nativeRedo(handle: Long): Boolean
    external fun nativeState(handle: Long): FloatArray
    external fun nativeStats(handle: Long): FloatArray
    external fun nativeGesture(handle: Long, fromX: Float, fromY: Float, toX: Float, toY: Float, scale: Float, dRot: Float)
    external fun nativeEndGesture(handle: Long)
    external fun nativeViewAction(handle: Long, action: Int)
    external fun nativeSetPrediction(handle: Long, on: Boolean)
    external fun nativeSave(handle: Long, path: String): Boolean
}

data class EngineState(
    val canUndo: Boolean = false,
    val canRedo: Boolean = false,
    val zoom: Float = 1f,
    val rotationRad: Float = 0f,
    val canvasWidth: Int = 0,
    val canvasHeight: Int = 0,
    val mirrored: Boolean = false,
    val prediction: Boolean = true,
)

data class EngineStats(
    val fps: Float = 0f,
    val frameMs: Float = 0f,
    val paintMs: Float = 0f,
    val uploadsPerFrame: Float = 0f,
    val latencyMs: Float = 0f,
)

enum class ViewAction(val code: Int) { Fit(0), Zoom100(1), ResetRotation(2), MirrorOn(3), MirrorOff(4) }

/**
 * Owns one native engine context (document + view + GPU renderer).
 *
 * The native side serializes all calls with a mutex, so these methods may be called
 * from the UI thread, the GL thread and a saving thread. The context is freed when
 * the last holder releases it: the ViewModel holds one reference and the canvas view
 * holds another until its GL thread has fully stopped, so the renderer can never
 * touch freed memory.
 */
class Engine private constructor(private val handle: Long) {
    private val refs = AtomicInteger(1)

    fun retain() { refs.incrementAndGet() }
    fun release() {
        if (refs.decrementAndGet() == 0) NativeEngine.nativeDestroy(handle)
    }

    fun onSurfaceCreated() = NativeEngine.nativeSurfaceCreated(handle)
    fun onSurfaceChanged(w: Int, h: Int) = NativeEngine.nativeSurfaceChanged(handle, w, h)
    fun drawFrame() = NativeEngine.nativeDrawFrame(handle)

    fun setBrush(b: BrushSettings, eraser: Boolean) = NativeEngine.nativeSetBrush(
        handle, b.size, b.opacity, b.flow, b.hardness, b.spacing, b.stabilization,
        b.pressureSize, b.pressureOpacity, b.angle, b.roundness, b.tiltRoundness, b.velocitySize,
        b.color.r, b.color.g, b.color.b, eraser,
    )

    fun strokeBegin(startUptimeMs: Long) = NativeEngine.nativeStrokeBegin(handle, startUptimeMs)
    fun strokeAdd(samples: FloatArray, count: Int) = NativeEngine.nativeStrokeAdd(handle, samples, count)
    fun strokeEnd() = NativeEngine.nativeStrokeEnd(handle)
    fun strokeCancel() = NativeEngine.nativeStrokeCancel(handle)
    fun undo() = NativeEngine.nativeUndo(handle)
    fun redo() = NativeEngine.nativeRedo(handle)
    fun gesture(fromX: Float, fromY: Float, toX: Float, toY: Float, scale: Float, dRot: Float) =
        NativeEngine.nativeGesture(handle, fromX, fromY, toX, toY, scale, dRot)
    fun endGesture() = NativeEngine.nativeEndGesture(handle)
    fun viewAction(a: ViewAction) = NativeEngine.nativeViewAction(handle, a.code)
    fun setPrediction(on: Boolean) = NativeEngine.nativeSetPrediction(handle, on)
    fun save(path: String) = NativeEngine.nativeSave(handle, path)

    fun state(): EngineState {
        val v = NativeEngine.nativeState(handle)
        return EngineState(v[0] > 0.5f, v[1] > 0.5f, v[2], v[3], v[4].toInt(), v[5].toInt(), v[6] > 0.5f, v[7] > 0.5f)
    }

    fun stats(): EngineStats {
        val v = NativeEngine.nativeStats(handle)
        return EngineStats(v[0], v[1], v[2], v[3], v[4])
    }

    companion object {
        fun create(width: Int, height: Int) = Engine(NativeEngine.nativeCreate(width, height))
        fun load(path: String): Engine? = NativeEngine.nativeLoad(path).takeIf { it != 0L }?.let { Engine(it) }
    }
}
