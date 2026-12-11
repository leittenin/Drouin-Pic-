package com.drouin.pic.engine

import org.json.JSONArray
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
    external fun nativeSetBrushTexture(
        handle: Long, grain: Float, grainScale: Float, scatter: Float, sizeJitter: Float,
        opacityJitter: Float, angleJitter: Float, dabsPerStep: Int,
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
    external fun nativeLayers(handle: Long): ByteArray
    external fun nativeLayerAction(handle: Long, action: Int, id: Int, intArg: Int, floatArg: Float): Int
    external fun nativeRenameLayer(handle: Long, id: Int, name: ByteArray)
    external fun nativeSetPaintMask(handle: Long, mask: Boolean)
    external fun nativeThumbnail(handle: Long, id: Int, size: Int): IntArray
    external fun nativeImportImage(handle: Long, pixels: IntArray, w: Int, h: Int, x: Int, y: Int, name: ByteArray): Int
    external fun nativeSelectPolygon(handle: Long, screenPoints: FloatArray, mode: Int)
    external fun nativeSelectionOp(handle: Long, op: Int)
    external fun nativeTransformBegin(handle: Long): Boolean
    external fun nativeTransformGesture(handle: Long, fromX: Float, fromY: Float, toX: Float, toY: Float, scale: Float, dRot: Float)
    external fun nativeTransformOp(handle: Long, op: Int)
    external fun nativeTransformBox(handle: Long): FloatArray
    external fun nativePickColor(handle: Long, x: Float, y: Float): Int
    external fun nativeSetBrushWet(handle: Long, wetMix: Float, paintLoad: Float, smudge: Boolean, bristles: Float, followStroke: Boolean)
    external fun nativeLiquify(handle: Long, op: Int): Int
    external fun nativeLiquifyDab(handle: Long, mode: Int, x: Float, y: Float, dx: Float, dy: Float, radius: Float, strength: Float)
    external fun nativeTransformCorner(handle: Long, corner: Int, x: Float, y: Float, mode: Int)
    external fun nativeBrushPreview(params: FloatArray, w: Int, h: Int, ink: Int, under: Int, tip: Long): IntArray
    external fun nativeHistoryLabels(handle: Long): ByteArray
    external fun nativeSetSymmetry(handle: Long, mode: Int, count: Int)
    external fun nativeSetGrid(handle: Long, spacing: Int)
    external fun nativeFill(handle: Long, x: Float, y: Float, argb: Int, tolerance: Float, allLayers: Boolean, gapClose: Int, expand: Int): Boolean
    external fun nativeFlatten(handle: Long, withPaper: Boolean): IntArray?
    external fun nativeExport(handle: Long, format: Int, path: String, dpi: Float): Boolean
    external fun nativeSetAnimation(handle: Long, enabled: Boolean, playFrame: Int, onionCount: Int, onionOpacity: Float,
                                    tint: Boolean, background: Boolean, foreground: Boolean, pinned: IntArray, pinnedOpacity: Float)
    external fun nativeFrameAction(handle: Long, action: Int, a: Int, b: Int): Int
    external fun nativeCurrentFrame(handle: Long): Int
    external fun nativeGetMeta(handle: Long): ByteArray
    external fun nativeSetMeta(handle: Long, meta: ByteArray)
    external fun nativeSetAudio(handle: Long, bytes: ByteArray?)
    external fun nativeAudioSize(handle: Long): Int
    external fun nativeGetAudio(handle: Long): ByteArray?
    external fun nativeCaptureAnimFrame(handle: Long, frame: Int, w: Int, h: Int): IntArray?
    external fun nativeFitShape(points: FloatArray, strict: Boolean): FloatArray?
    external fun nativeGifCreate(): Long
    external fun nativeGifSample(gif: Long, px: IntArray, w: Int, h: Int)
    external fun nativeGifBegin(gif: Long, path: String, w: Int, h: Int, loops: Int): Boolean
    external fun nativeGifFrame(gif: Long, px: IntArray, delayCs: Int, dither: Boolean): Boolean
    external fun nativeGifEnd(gif: Long): Boolean
    external fun nativeCaptureFrame(handle: Long, mode: Int, w: Int, h: Int, screenW: Int, screenH: Int): IntArray?
    external fun nativeSetDisplayFilter(handle: Long, dim: Float, warm: Float)
    external fun nativeSetPerspective(handle: Long, mode: Int, pts: FloatArray?)
    external fun nativeSetPanelGuides(handle: Long, rects: FloatArray?, selected: Int)
    external fun nativeMapPoints(handle: Long, pts: FloatArray, toScreen: Boolean): FloatArray
    external fun nativeApplyComicPanels(handle: Long, rects: FloatArray, border: Float, borderArgb: Int, layerPerPanel: Boolean, fillArgb: Int, bordersId: Int, groups: IntArray?): IntArray
    external fun nativeFitRegion(handle: Long, top: Float, bottom: Float)
    external fun nativeTipCreate(gray: ByteArray, w: Int, h: Int): Long
    external fun nativeTipRelease(tip: Long)
    external fun nativeSetBrushTip(handle: Long, tip: Long)
    external fun nativeReadAbr(data: ByteArray): ByteArray?
    external fun nativeSetBrushTaper(handle: Long, start: Float, end: Float, minSize: Float, fingerPressure: Float)
    external fun nativeSetBrushColorJitter(handle: Long, hue: Float, sat: Float, value: Float, perStroke: Boolean)
}

enum class SymmetryMode(val label: String) { None("Desligada"), Vertical("Vertical"), Horizontal("Horizontal"), Quadrant("Quatro"), Radial("Radial"), Kaleidoscope("Caleidoscópio") }

/** Sample strokes painted by the real engine, used as brush icons. Thread-safe. */
object BrushPreviews {
    fun render(b: BrushSettings, w: Int, h: Int, ink: Int, under: Int): IntArray = NativeEngine.nativeBrushPreview(
        floatArrayOf(
            b.size, b.opacity, b.flow, b.hardness, b.spacing, b.stabilization, b.pressureSize, b.pressureOpacity,
            b.angle, b.roundness, b.tiltRoundness, b.velocitySize, b.grain, b.grainScale, b.scatter, b.sizeJitter,
            b.opacityJitter, b.angleJitter, b.dabsPerStep.toFloat(), b.wetMix, b.paintLoad,
            if (b.smudge) 1f else 0f, b.bristles, if (b.angleFollowsStroke) 1f else 0f,
            b.taperStart, b.taperEnd, b.taperMin, b.fingerPressure,
        ),
        w, h, ink, under, BrushTips.handle(b.tipId),
    )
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
    val hasSelection: Boolean = false,
    val transforming: Boolean = false,
    val paintingMask: Boolean = false,
    val activeHasMask: Boolean = false,
    val layerCount: Int = 1,
    val activeLayerId: Int = 0,
    val liquifying: Boolean = false,
    val activeIsGroup: Boolean = false,
)

data class EngineStats(
    val fps: Float = 0f,
    val frameMs: Float = 0f,
    val paintMs: Float = 0f,
    val uploadsPerFrame: Float = 0f,
    val latencyMs: Float = 0f,
)

enum class ViewAction(val code: Int) { Fit(0), Zoom100(1), ResetRotation(2), MirrorOn(3), MirrorOff(4) }

/** Layer blend modes; order matches the engine's BlendMode enum (stored in files). */
enum class BlendMode(val label: String) {
    Normal("Normal"), Multiply("Multiplicar"), Screen("Tela"), Add("Adição"), Lighten("Clarear"),
    Darken("Escurecer"), Overlay("Sobrepor"), SoftLight("Luz suave"), HardLight("Luz forte"),
    ColorDodge("Subexposição de cor"), ColorBurn("Superexposição de cor"), LinearBurn("Superexposição linear"),
    Difference("Diferença"), Exclusion("Exclusão"), Subtract("Subtrair"), Divide("Dividir"),
    Hue("Matiz"), Saturation("Saturação"), Color("Cor"), Luminosity("Luminosidade"),
}

/** Order the modes are offered in the UI (grouped like painters expect). */
val BLEND_MENU = listOf(
    BlendMode.Normal,
    BlendMode.Multiply, BlendMode.Darken, BlendMode.ColorBurn, BlendMode.LinearBurn,
    BlendMode.Screen, BlendMode.Lighten, BlendMode.ColorDodge, BlendMode.Add,
    BlendMode.Overlay, BlendMode.SoftLight, BlendMode.HardLight,
    BlendMode.Difference, BlendMode.Exclusion, BlendMode.Subtract, BlendMode.Divide,
    BlendMode.Hue, BlendMode.Saturation, BlendMode.Color, BlendMode.Luminosity,
)

enum class LiquifyMode(val label: String) { Push("Empurrar"), TwirlCW("Girar ↻"), TwirlCCW("Girar ↺"), Pinch("Contrair"), Expand("Expandir"), Restore("Restaurar") }

data class LayerInfo(
    val id: Int,
    val name: String,
    val opacity: Float,
    val visible: Boolean,
    val blend: BlendMode,
    val alphaLock: Boolean,
    val clipped: Boolean,
    val hasMask: Boolean,
    val active: Boolean,
    val isGroup: Boolean = false,
    val collapsed: Boolean = false,
    val parent: Int = 0,
    val depth: Int = 0,
)

enum class SelectMode(val code: Int, val label: String) { Replace(0, "Substituir"), Add(1, "Somar"), Subtract(2, "Subtrair") }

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
    /** Like retain(), but fails instead of reviving an engine that was already destroyed. */
    fun tryRetain(): Boolean {
        while (true) {
            val n = refs.get()
            if (n <= 0) return false
            if (refs.compareAndSet(n, n + 1)) return true
        }
    }
    fun release() {
        if (refs.decrementAndGet() == 0) NativeEngine.nativeDestroy(handle)
    }

    fun onSurfaceCreated() = NativeEngine.nativeSurfaceCreated(handle)
    fun onSurfaceChanged(w: Int, h: Int) = NativeEngine.nativeSurfaceChanged(handle, w, h)
    fun drawFrame() = NativeEngine.nativeDrawFrame(handle)

    fun setBrush(b: BrushSettings, color: Rgb, eraser: Boolean) {
        NativeEngine.nativeSetBrush(
            handle, b.size, b.opacity, b.flow, b.hardness, b.spacing, b.stabilization,
            b.pressureSize, b.pressureOpacity, b.angle, b.roundness, b.tiltRoundness, b.velocitySize,
            color.r, color.g, color.b, eraser,
        )
        NativeEngine.nativeSetBrushTexture(
            handle, b.grain, b.grainScale, b.scatter, b.sizeJitter, b.opacityJitter, b.angleJitter, b.dabsPerStep,
        )
        NativeEngine.nativeSetBrushWet(handle, if (eraser) 0f else b.wetMix, b.paintLoad, b.smudge && !eraser, b.bristles, b.angleFollowsStroke)
        NativeEngine.nativeSetBrushTaper(handle, b.taperStart, b.taperEnd, b.taperMin, b.fingerPressure)
        NativeEngine.nativeSetBrushTip(handle, if (eraser && b.tipId.isEmpty()) 0L else BrushTips.handle(b.tipId))
        NativeEngine.nativeSetBrushColorJitter(handle, if (eraser) 0f else b.hueJitter, if (eraser) 0f else b.satJitter, if (eraser) 0f else b.valJitter, b.colorJitterPerStroke)
    }

    // ---- animation (frames = top-level layers/groups, bottom first)
    fun setAnimation(enabled: Boolean, playFrame: Int, onionCount: Int, onionOpacity: Float, tint: Boolean, background: Boolean,
                     foreground: Boolean, pinned: IntArray = IntArray(0), pinnedOpacity: Float = 0.25f) =
        NativeEngine.nativeSetAnimation(handle, enabled, playFrame, onionCount, onionOpacity, tint, background, foreground, pinned, pinnedOpacity)
    fun newFrame() = NativeEngine.nativeFrameAction(handle, 0, 0, 0) == 1
    fun selectFrame(f: Int) = NativeEngine.nativeFrameAction(handle, 1, f, 0) == 1
    fun moveFrame(from: Int, to: Int) = NativeEngine.nativeFrameAction(handle, 2, from, to) == 1
    fun clearFrame(f: Int) = NativeEngine.nativeFrameAction(handle, 3, f, 0) == 1
    fun currentFrame() = NativeEngine.nativeCurrentFrame(handle)
    var meta: String
        get() = String(NativeEngine.nativeGetMeta(handle), Charsets.UTF_8)
        set(v) = NativeEngine.nativeSetMeta(handle, v.toByteArray(Charsets.UTF_8))
    fun setDisplayFilter(dim: Float, warm: Float) = NativeEngine.nativeSetDisplayFilter(handle, dim, warm)
    fun setPerspective(mode: Int, pts: FloatArray?) = NativeEngine.nativeSetPerspective(handle, mode, pts)
    fun setPanelGuides(rects: FloatArray?, selected: Int) = NativeEngine.nativeSetPanelGuides(handle, rects, selected)
    fun toScreen(pts: FloatArray): FloatArray = NativeEngine.nativeMapPoints(handle, pts, true)
    fun toCanvas(pts: FloatArray): FloatArray = NativeEngine.nativeMapPoints(handle, pts, false)
    /** Returns [bordersLayerId, group id per panel...]. */
    fun applyComicPanels(rects: FloatArray, border: Float, borderArgb: Int, layerPerPanel: Boolean, fillArgb: Int, bordersId: Int, groups: IntArray) =
        NativeEngine.nativeApplyComicPanels(handle, rects, border, borderArgb, layerPerPanel, fillArgb, bordersId, groups)
    fun fitRegion(top: Float, bottom: Float) = NativeEngine.nativeFitRegion(handle, top, bottom)

    /** Soundtrack stored inside the project file (original audio file bytes). */
    fun setAudio(bytes: ByteArray?) = NativeEngine.nativeSetAudio(handle, bytes)
    fun audioSize(): Int = NativeEngine.nativeAudioSize(handle)
    fun audio(): ByteArray? = NativeEngine.nativeGetAudio(handle)
    /** GL thread only. */
    fun captureAnimFrame(frame: Int, w: Int, h: Int): IntArray? = NativeEngine.nativeCaptureAnimFrame(handle, frame, w, h)

    /** GL thread only. mode 0 = whole canvas, 1 = current screen view. */
    fun captureFrame(mode: Int, w: Int, h: Int, screenW: Int = 0, screenH: Int = 0): IntArray? =
        NativeEngine.nativeCaptureFrame(handle, mode, w, h, screenW, screenH)
    fun canvasSize(): Pair<Int, Int> = state().let { it.canvasWidth to it.canvasHeight }
    fun setSymmetry(mode: SymmetryMode, count: Int) = NativeEngine.nativeSetSymmetry(handle, mode.ordinal, count)
    fun setGrid(spacing: Int) = NativeEngine.nativeSetGrid(handle, spacing)
    fun fill(x: Float, y: Float, argb: Int, tolerance: Float, allLayers: Boolean, gapClose: Int, expand: Int) =
        NativeEngine.nativeFill(handle, x, y, argb, tolerance, allLayers, gapClose, expand)
    /** Returns (width, height, straight ARGB pixels) or null if memory ran out. */
    fun flatten(withPaper: Boolean): Triple<Int, Int, IntArray>? {
        val v = NativeEngine.nativeFlatten(handle, withPaper) ?: return null
        return Triple(v[0], v[1], v.copyOfRange(2, v.size))
    }
    fun exportPsd(path: String, dpi: Float) = NativeEngine.nativeExport(handle, 0, path, dpi)
    fun exportTiff(path: String, dpi: Float) = NativeEngine.nativeExport(handle, 1, path, dpi)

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

    // Layers
    fun layers(): List<LayerInfo> {
        val arr = JSONArray(String(NativeEngine.nativeLayers(handle), Charsets.UTF_8))
        return (0 until arr.length()).map { i ->
            val o = arr.getJSONObject(i)
            LayerInfo(
                id = o.getInt("id"),
                name = o.getString("name"),
                opacity = o.getDouble("opacity").toFloat(),
                visible = o.getBoolean("visible"),
                blend = BlendMode.entries.getOrElse(o.getInt("blend")) { BlendMode.Normal },
                alphaLock = o.getBoolean("alphaLock"),
                clipped = o.getBoolean("clipped"),
                hasMask = o.getBoolean("mask"),
                active = o.getBoolean("active"),
                isGroup = o.optBoolean("group"),
                collapsed = o.optBoolean("collapsed"),
                parent = o.optInt("parent"),
                depth = o.optInt("depth"),
            )
        }
    }
    fun newLayer() = NativeEngine.nativeLayerAction(handle, 0, 0, 0, 0f)
    fun deleteLayer(id: Int) = NativeEngine.nativeLayerAction(handle, 1, id, 0, 0f) != 0
    fun duplicateLayer(id: Int) = NativeEngine.nativeLayerAction(handle, 2, id, 0, 0f)
    fun moveLayer(id: Int, toIndexFromBottom: Int) = NativeEngine.nativeLayerAction(handle, 3, id, toIndexFromBottom, 0f) != 0
    fun mergeDown(id: Int) = NativeEngine.nativeLayerAction(handle, 4, id, 0, 0f) != 0
    fun clearLayer(id: Int) = NativeEngine.nativeLayerAction(handle, 5, id, 0, 0f) != 0
    fun setActiveLayer(id: Int) { NativeEngine.nativeLayerAction(handle, 6, id, 0, 0f) }
    fun setLayerOpacity(id: Int, v: Float) { NativeEngine.nativeLayerAction(handle, 7, id, 0, v) }
    fun setLayerVisible(id: Int, v: Boolean) { NativeEngine.nativeLayerAction(handle, 8, id, if (v) 1 else 0, 0f) }
    fun setLayerBlend(id: Int, m: BlendMode) { NativeEngine.nativeLayerAction(handle, 9, id, m.ordinal, 0f) }
    fun setLayerAlphaLock(id: Int, v: Boolean) { NativeEngine.nativeLayerAction(handle, 10, id, if (v) 1 else 0, 0f) }
    fun setLayerClipped(id: Int, v: Boolean) { NativeEngine.nativeLayerAction(handle, 11, id, if (v) 1 else 0, 0f) }
    fun addMask(id: Int) = NativeEngine.nativeLayerAction(handle, 12, id, 0, 0f) != 0
    fun deleteMask(id: Int) = NativeEngine.nativeLayerAction(handle, 13, id, 0, 0f) != 0
    fun applyMask(id: Int) = NativeEngine.nativeLayerAction(handle, 14, id, 0, 0f) != 0
    fun moveLayerUp(id: Int) = NativeEngine.nativeLayerAction(handle, 15, id, 0, 0f) != 0
    fun moveLayerDown(id: Int) = NativeEngine.nativeLayerAction(handle, 16, id, 0, 0f) != 0
    fun newGroup(aroundId: Int) = NativeEngine.nativeLayerAction(handle, 17, aroundId, 0, 0f)
    fun ungroup(id: Int) = NativeEngine.nativeLayerAction(handle, 18, id, 0, 0f) != 0
    fun flattenGroup(id: Int) = NativeEngine.nativeLayerAction(handle, 19, id, 0, 0f) != 0
    fun setGroupCollapsed(id: Int, v: Boolean) { NativeEngine.nativeLayerAction(handle, 20, id, if (v) 1 else 0, 0f) }
    fun renameLayer(id: Int, name: String) = NativeEngine.nativeRenameLayer(handle, id, name.take(64).toByteArray(Charsets.UTF_8))
    fun setPaintMask(mask: Boolean) = NativeEngine.nativeSetPaintMask(handle, mask)
    /** Returns width, height and straight ARGB pixels. */
    fun thumbnail(id: Int, size: Int): Triple<Int, Int, IntArray> {
        val v = NativeEngine.nativeThumbnail(handle, id, size)
        return Triple(v[0], v[1], v.copyOfRange(2, v.size))
    }
    fun importImage(pixels: IntArray, w: Int, h: Int, x: Int, y: Int, name: String) =
        NativeEngine.nativeImportImage(handle, pixels, w, h, x, y, name.take(64).toByteArray(Charsets.UTF_8))

    // Selection
    fun selectPolygon(screenPoints: FloatArray, mode: SelectMode) = NativeEngine.nativeSelectPolygon(handle, screenPoints, mode.code)
    fun selectAll() = NativeEngine.nativeSelectionOp(handle, 0)
    fun clearSelection() = NativeEngine.nativeSelectionOp(handle, 1)
    fun invertSelection() = NativeEngine.nativeSelectionOp(handle, 2)

    // Transform
    fun transformBegin() = NativeEngine.nativeTransformBegin(handle)
    fun transformGesture(fromX: Float, fromY: Float, toX: Float, toY: Float, scale: Float, dRot: Float) =
        NativeEngine.nativeTransformGesture(handle, fromX, fromY, toX, toY, scale, dRot)
    fun transformFlipH() = NativeEngine.nativeTransformOp(handle, 0)
    fun transformFlipV() = NativeEngine.nativeTransformOp(handle, 1)
    fun transformReset() = NativeEngine.nativeTransformOp(handle, 2)
    fun transformCommit() = NativeEngine.nativeTransformOp(handle, 3)
    fun transformCancel() = NativeEngine.nativeTransformOp(handle, 4)
    /** Content box corners on screen (x0,y0..x3,y3), or null when not transforming. */
    fun transformBox(): FloatArray? {
        val v = NativeEngine.nativeTransformBox(handle)
        return if (v[0] > 0.5f) v.copyOfRange(1, 9) else null
    }

    fun pickColor(x: Float, y: Float): Int = NativeEngine.nativePickColor(handle, x, y)

    /** (next undo label, next redo label), empty when none. */
    fun historyLabels(): Pair<String, String> {
        val parts = String(NativeEngine.nativeHistoryLabels(handle), Charsets.UTF_8).split("\n")
        return Pair(parts.getOrElse(0) { "" }, parts.getOrElse(1) { "" })
    }

    /** mode 0 = free (stretch), 1 = distort (perspective). */
    fun transformCorner(corner: Int, x: Float, y: Float, mode: Int) = NativeEngine.nativeTransformCorner(handle, corner, x, y, mode)

    fun liquifyBegin() = NativeEngine.nativeLiquify(handle, 0) != 0
    fun liquifyCommit() { NativeEngine.nativeLiquify(handle, 1) }
    fun liquifyCancel() { NativeEngine.nativeLiquify(handle, 2) }
    fun liquifyDab(mode: LiquifyMode, x: Float, y: Float, dx: Float, dy: Float, radius: Float, strength: Float) =
        NativeEngine.nativeLiquifyDab(handle, mode.ordinal, x, y, dx, dy, radius, strength)

    fun state(): EngineState {
        val v = NativeEngine.nativeState(handle)
        return EngineState(
            v[0] > 0.5f, v[1] > 0.5f, v[2], v[3], v[4].toInt(), v[5].toInt(), v[6] > 0.5f, v[7] > 0.5f,
            v[8] > 0.5f, v[9] > 0.5f, v[10] > 0.5f, v[11] > 0.5f, v[12].toInt(), v[13].toInt(),
            v[14] > 0.5f, v[15] > 0.5f,
        )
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
