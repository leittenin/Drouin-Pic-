package com.drouin.pic.canvas

import android.annotation.SuppressLint
import android.content.Context
import android.opengl.GLSurfaceView
import android.view.MotionEvent
import android.view.ViewConfiguration
import com.drouin.pic.engine.Engine
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.abs
import kotlin.math.atan2
import kotlin.math.cos
import kotlin.math.hypot
import kotlin.math.max
import kotlin.math.min
import kotlin.math.sin

/** What a single pen/finger does on the canvas, decided by the current tool. */
enum class PrimaryAction { Draw, SelectRect, SelectEllipse, SelectLasso, MoveContent, Pick, Liquify, Fill, ShapeLine, ShapeRect, ShapeEllipse, EditGuides }

/**
 * The drawing surface. Rendering happens on the GLSurfaceView thread; input is read
 * here and sent straight to the engine (no Compose in the input path).
 *
 * Input rules:
 * - A stylus always performs the tool's action (its eraser end erases). Once a
 *   stylus has been seen, fingers only navigate, so a resting palm leaves no marks.
 * - With no stylus, one finger performs the action. If a second finger lands within
 *   200 ms the action is cancelled and the touch becomes a gesture.
 * - Two fingers: pan, pinch zoom and rotate the view — or, with the transform tool
 *   and no stylus, move/scale/rotate the content being transformed.
 * - Quick tap with two fingers = undo, three fingers = redo.
 */
@SuppressLint("ViewConstructor")
class CanvasView(
    context: Context,
    private val engine: Engine,
    private val listener: Listener,
) : GLSurfaceView(context) {

    interface Listener {
        fun primaryAction(): PrimaryAction
        /** Called right before a stroke starts so the right brush is in the engine. */
        fun onPrepareStroke(eraserTip: Boolean)
        fun onDocumentChanged()
        fun onViewChanged()
        fun onUndoGesture()
        fun onRedoGesture()
        /** Screen-space outline while a selection is being drawn (null = none). */
        fun onSelectionPreview(points: FloatArray?)
        fun onSelectionDone(points: FloatArray)
        fun onTransformGesture(fx: Float, fy: Float, tx: Float, ty: Float, scale: Float, dRot: Float)
        fun onPick(x: Float, y: Float)
        /** Screen corners of the transform box (x0,y0..x3,y3) when corners can be dragged. */
        fun transformHandles(): FloatArray?
        fun onTransformCorner(corner: Int, x: Float, y: Float)
        fun onLiquifyDab(x: Float, y: Float, dx: Float, dy: Float)
        fun onFill(x: Float, y: Float)
        /** Shape tool: outline being dragged (null = none) and the final shape. */
        fun onShapePreview(points: FloatArray?, closed: Boolean)
        fun onShapeDone(points: FloatArray, closed: Boolean, uptime: Long)
        /** Perspective assist: entries [type, x, y] (0 = vanishing point on screen, 1 = direction), or null. */
        fun assistTargets(): FloatArray?
        /** Editing perspective points or comic panels: handle positions (screen x,y pairs). */
        fun guideHandles(): FloatArray?
        fun onGuideDown(x: Float, y: Float, handle: Int)
        fun onGuideDrag(handle: Int, x: Float, y: Float)
        fun onGuideUp(x: Float, y: Float, moved: Boolean, handle: Int)
        /** Shape correction: 0 off, 1 hold the pen still at the end, 2 automatic on release. */
        fun quickShapeMode(): Int
        /** Replace the stroke just drawn by a corrected shape (replace = undo the previous one first). */
        fun onQuickShape(shape: QuickShape, uptime: Long, replace: Boolean)
    }

    private enum class Mode { Idle, Primary, Navigating, Finishing }

    private var mode = Mode.Idle
    private var action = PrimaryAction.Draw
    private var primaryPointerId = -1
    private var primaryStart = 0L
    private var startX = 0f
    private var startY = 0f
    private var lastX = 0f
    private var lastY = 0f
    private var stylusSeen = false
    private val samples = FloatArray(6 * 64)
    // Shape correction: the stroke's points, and whether it already became a shape.
    private val strokePts = ArrayList<Float>()
    private var snapped: QuickShape? = null
    private var holdX = 0f
    private var holdY = 0f
    private val holdSlop = 6f * context.resources.displayMetrics.density
    private val holdCheck = Runnable {
        if (detached) return@Runnable
        if (mode != Mode.Primary || action != PrimaryAction.Draw || snapped != null) return@Runnable
        if (listener.quickShapeMode() == 0) return@Runnable  // hold works in both modes
        val shape = QuickShape.fit(strokePts.toFloatArray(), strict = false) ?: return@Runnable
        engine.strokeCancel()
        snapped = shape
        performHapticFeedback(android.view.HapticFeedbackConstants.CONTEXT_CLICK)
        listener.onQuickShape(shape, android.os.SystemClock.uptimeMillis(), replace = false)
        requestRender()
    }
    private var hasHoldPending = false
    private fun addStrokePoint(x: Float, y: Float) {
        val n = strokePts.size
        if (n >= 2 && hypot(x - strokePts[n - 2], y - strokePts[n - 1]) < 1.5f) return
        strokePts.add(x); strokePts.add(y)
    }
    private val lasso = ArrayList<Float>()
    private var cornerIndex = -1
    private var guideHandle = -1
    private var guideMoved = false
    private var liqX = 0f
    private var liqY = 0f
    private val handleRadius = 36f * context.resources.displayMetrics.density
    // Twirl/pinch/expand/restore keep working while the pen is held still.
    private val liquifyHold = object : Runnable {
        override fun run() {
            if (!detached && mode == Mode.Primary && action == PrimaryAction.Liquify) {
                listener.onLiquifyDab(liqX, liqY, 0f, 0f)
                requestRender()
                postDelayed(this, 30)
            }
        }
    }

    // gesture state
    private var gA = -1
    private var gB = -1
    private var lastMidX = 0f
    private var lastMidY = 0f
    private var lastDist = 0f
    private var lastAngle = 0f
    private var gestureStart = 0L
    private var gestureMoved = false
    private var gestureOnContent = false
    private var maxPointers = 0
    private var startMidX = 0f
    private var startMidY = 0f
    private val touchSlop = ViewConfiguration.get(context).scaledTouchSlop.toFloat()

    // If the pen stops, no new events arrive; one late frame lets the engine drop a
    // prediction that would otherwise stay ahead of the pen.
    private val staleFrame = Runnable { if (!detached) requestRender() }

    init {
        engine.retain()
        setEGLContextClientVersion(3)
        setEGLConfigChooser(8, 8, 8, 8, 0, 0)
        preserveEGLContextOnPause = true
        setRenderer(object : GLSurfaceView.Renderer {
            override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) = engine.onSurfaceCreated()
            override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
                engine.onSurfaceChanged(width, height)
                post { listener.onViewChanged() }
            }
            override fun onDrawFrame(gl: GL10?) { engine.drawFrame(); drawnFrames++ }
        })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    /** Frames drawn so far (the screen recorder only captures when this changes). */
    @Volatile var drawnFrames = 0L
        private set

    @Volatile private var detached = false

    override fun onDetachedFromWindow() {
        // Pending timers must not reach the engine after it is released.
        detached = true
        removeCallbacks(holdCheck)
        removeCallbacks(liquifyHold)
        removeCallbacks(staleFrame)
        if (mode == Mode.Primary && action == PrimaryAction.Draw && snapped == null) runCatching { engine.strokeCancel() }
        mode = Mode.Idle
        super.onDetachedFromWindow()  // stops the GL thread and waits for it
        engine.release()
    }

    private fun isStylus(ev: MotionEvent, index: Int): Boolean {
        val t = ev.getToolType(index)
        return t == MotionEvent.TOOL_TYPE_STYLUS || t == MotionEvent.TOOL_TYPE_ERASER
    }

    @SuppressLint("ClickableViewAccessibility")
    override fun onTouchEvent(ev: MotionEvent): Boolean {
        when (ev.actionMasked) {
            MotionEvent.ACTION_DOWN -> {
                // Deliver moves as soon as they arrive instead of once per frame.
                requestUnbufferedDispatch(ev)
                val stylus = isStylus(ev, 0)
                if (stylus) stylusSeen = true
                maxPointers = 1
                if (stylus || !stylusSeen) startPrimary(ev, 0)
                else beginGesture(ev)  // finger while a stylus is in use: navigate only
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                maxPointers = maxOf(maxPointers, ev.pointerCount)
                if (mode == Mode.Primary && snapped != null) {
                    // Shape already corrected: a second finger turns an ellipse into a circle.
                    snapped?.asCircle()?.let { c ->
                        snapped = c
                        performHapticFeedback(android.view.HapticFeedbackConstants.CONTEXT_CLICK)
                        listener.onQuickShape(c, ev.eventTime, replace = true)
                        requestRender()
                    }
                } else when (mode) {
                    Mode.Primary -> {
                        val i = ev.findPointerIndex(primaryPointerId)
                        val withStylus = i >= 0 && isStylus(ev, i)
                        if (!withStylus) {
                            abortPrimary(ev.eventTime - primaryStart < 200)
                            beginGesture(ev)
                        }
                        // stylus active: extra fingers (palm) are ignored
                    }
                    else -> beginGesture(ev)
                }
            }
            MotionEvent.ACTION_MOVE -> when (mode) {
                Mode.Primary -> movePrimary(ev)
                Mode.Navigating -> moveGesture(ev)
                else -> Unit
            }
            MotionEvent.ACTION_POINTER_UP -> {
                if (mode == Mode.Navigating) {
                    val liftedId = ev.getPointerId(ev.actionIndex)
                    if (liftedId == gA || liftedId == gB) {
                        if (ev.pointerCount - 1 >= 2) beginGesture(ev, excludeIndex = ev.actionIndex)
                        else mode = Mode.Finishing
                    }
                }
            }
            MotionEvent.ACTION_UP -> {
                when (mode) {
                    Mode.Primary -> endPrimary(ev)
                    Mode.Navigating, Mode.Finishing -> {
                        if (!gestureOnContent) engine.endGesture()
                        listener.onViewChanged()
                        val quick = ev.eventTime - gestureStart < 300 && !gestureMoved
                        if (quick && maxPointers == 2) listener.onUndoGesture()
                        else if (quick && maxPointers == 3) listener.onRedoGesture()
                    }
                    Mode.Idle -> Unit
                }
                mode = Mode.Idle
                primaryPointerId = -1
            }
            MotionEvent.ACTION_CANCEL -> {
                if (mode == Mode.Primary) abortPrimary(true)
                if ((mode == Mode.Navigating || mode == Mode.Finishing) && !gestureOnContent) engine.endGesture()
                mode = Mode.Idle
            }
        }
        return true
    }

    // ------------------------------------------------------------------ primary action

    private fun startPrimary(ev: MotionEvent, index: Int) {
        action = listener.primaryAction()
        primaryPointerId = ev.getPointerId(index)
        primaryStart = ev.eventTime
        startX = ev.getX(index); startY = ev.getY(index)
        lastX = startX; lastY = startY
        mode = Mode.Primary
        when (action) {
            PrimaryAction.Draw -> {
                strokePts.clear()
                snapped = null
                addStrokePoint(startX, startY)
                holdX = startX; holdY = startY
                removeCallbacks(holdCheck)
                listener.onPrepareStroke(ev.getToolType(index) == MotionEvent.TOOL_TYPE_ERASER)
                startAssist(startX, startY)
                engine.strokeBegin(ev.eventTime)
                sendSamples(ev, index, includeHistory = false)
                requestRender()
            }
            PrimaryAction.SelectLasso -> { lasso.clear(); lasso.add(startX); lasso.add(startY) }
            PrimaryAction.EditGuides -> {
                guideHandle = -1
                guideMoved = false
                listener.guideHandles()?.let { h ->
                    var best = handleRadius
                    var k = 0
                    while (k + 1 < h.size) {
                        val d = hypot(h[k] - startX, h[k + 1] - startY)
                        if (d < best) { best = d; guideHandle = k / 2 }
                        k += 2
                    }
                }
                listener.onGuideDown(startX, startY, guideHandle)
            }
            PrimaryAction.MoveContent -> {
                cornerIndex = -1
                listener.transformHandles()?.let { h ->
                    var best = handleRadius
                    for (k in 0 until 4) {
                        val d = hypot(h[k * 2] - startX, h[k * 2 + 1] - startY)
                        if (d < best) { best = d; cornerIndex = k }
                    }
                }
            }
            PrimaryAction.Liquify -> {
                liqX = startX; liqY = startY
                listener.onLiquifyDab(startX, startY, 0f, 0f)
                requestRender()
                removeCallbacks(liquifyHold)
                postDelayed(liquifyHold, 60)
            }
            else -> Unit
        }
    }

    private fun movePrimary(ev: MotionEvent) {
        val i = ev.findPointerIndex(primaryPointerId)
        if (i < 0) return
        val x = ev.getX(i); val y = ev.getY(i)
        when (action) {
            PrimaryAction.Draw -> {
                if (snapped != null) { lastX = x; lastY = y; return }  // the shape stays as it is
                sendSamples(ev, i, includeHistory = true)
                for (h in 0 until ev.historySize) addStrokePoint(ev.getHistoricalX(i, h), ev.getHistoricalY(i, h))
                addStrokePoint(x, y)
                // Held still for a moment -> try to turn the stroke into a shape.
                if (hypot(x - holdX, y - holdY) > holdSlop || !hasHoldPending) {
                    holdX = x; holdY = y
                    removeCallbacks(holdCheck)
                    postDelayed(holdCheck, 500)
                    hasHoldPending = true
                }
                requestRender()
                removeCallbacks(staleFrame)
                postDelayed(staleFrame, 45)
            }
            PrimaryAction.SelectRect, PrimaryAction.SelectEllipse -> listener.onSelectionPreview(shapePoints(x, y))
            PrimaryAction.SelectLasso -> {
                for (h in 0 until ev.historySize) addLasso(ev.getHistoricalX(i, h), ev.getHistoricalY(i, h))
                addLasso(x, y)
                listener.onSelectionPreview(lasso.toFloatArray())
            }
            PrimaryAction.EditGuides -> {
                if (hypot(x - startX, y - startY) > touchSlop || guideMoved) {
                    guideMoved = true
                    listener.onGuideDrag(guideHandle, x, y)
                    requestRender()
                }
            }
            PrimaryAction.MoveContent -> {
                if (cornerIndex >= 0) listener.onTransformCorner(cornerIndex, x, y)
                else listener.onTransformGesture(lastX, lastY, x, y, 1f, 0f)
                requestRender()
            }
            PrimaryAction.Liquify -> {
                // A dab every few pixels of movement, carrying the movement since the last one.
                val pts = ArrayList<Float>()
                for (h in 0 until ev.historySize) { pts.add(ev.getHistoricalX(i, h)); pts.add(ev.getHistoricalY(i, h)) }
                pts.add(x); pts.add(y)
                var k = 0
                while (k < pts.size) {
                    val px = pts[k]; val py = pts[k + 1]
                    if (hypot(px - liqX, py - liqY) >= 4f) {
                        listener.onLiquifyDab(px, py, px - liqX, py - liqY)
                        liqX = px; liqY = py
                    }
                    k += 2
                }
                requestRender()
            }
            PrimaryAction.ShapeLine, PrimaryAction.ShapeRect, PrimaryAction.ShapeEllipse ->
                listener.onShapePreview(shapeFor(x, y), action != PrimaryAction.ShapeLine)
            PrimaryAction.Pick, PrimaryAction.Fill -> Unit
        }
        lastX = x; lastY = y
    }

    private fun shapeFor(x: Float, y: Float): FloatArray = when (action) {
        PrimaryAction.ShapeLine -> floatArrayOf(startX, startY, x, y)
        PrimaryAction.ShapeRect -> { val a = action; action = PrimaryAction.SelectRect; val r = shapePoints(x, y); action = a; r }
        else -> { val a = action; action = PrimaryAction.SelectEllipse; val r = shapePoints(x, y); action = a; r }
    }

    private fun endPrimary(ev: MotionEvent) {
        val i = ev.findPointerIndex(primaryPointerId)
        val x = if (i >= 0) ev.getX(i) else lastX
        val y = if (i >= 0) ev.getY(i) else lastY
        assistTargets = null; assistPending.clear()
        when (action) {
            PrimaryAction.Draw -> {
                removeCallbacks(holdCheck); hasHoldPending = false
                if (snapped != null) { snapped = null; requestRender(); return }  // already replaced by the shape
                if (i >= 0) sendSamples(ev, i, includeHistory = true)
                endAssist()
                addStrokePoint(x, y)
                val auto = if (listener.quickShapeMode() == 2) QuickShape.fit(strokePts.toFloatArray(), strict = true) else null
                if (auto != null) {
                    engine.strokeCancel()
                    listener.onQuickShape(auto, ev.eventTime, replace = false)
                } else {
                    engine.strokeEnd()
                    listener.onDocumentChanged()
                }
                requestRender()
            }
            PrimaryAction.SelectRect, PrimaryAction.SelectEllipse -> {
                listener.onSelectionPreview(null)
                if (hypot(x - startX, y - startY) > touchSlop) listener.onSelectionDone(shapePoints(x, y))
            }
            PrimaryAction.SelectLasso -> {
                addLasso(x, y)
                listener.onSelectionPreview(null)
                if (lasso.size >= 6) listener.onSelectionDone(lasso.toFloatArray())
            }
            PrimaryAction.MoveContent -> listener.onDocumentChanged()
            PrimaryAction.EditGuides -> { listener.onGuideUp(x, y, guideMoved, guideHandle); guideMoved = false; requestRender() }
            PrimaryAction.Pick -> listener.onPick(x, y)
            PrimaryAction.Liquify -> { removeCallbacks(liquifyHold); listener.onViewChanged() }
            PrimaryAction.Fill -> if (hypot(x - startX, y - startY) < touchSlop * 2) listener.onFill(x, y)
            PrimaryAction.ShapeLine, PrimaryAction.ShapeRect, PrimaryAction.ShapeEllipse -> {
                listener.onShapePreview(null, false)
                if (hypot(x - startX, y - startY) > touchSlop) listener.onShapeDone(shapeFor(x, y), action != PrimaryAction.ShapeLine, ev.eventTime)
            }
        }
    }

    /** The primary action turned out to be the start of a gesture. */
    private fun abortPrimary(recent: Boolean) {
        if (action == PrimaryAction.Draw && snapped != null) {
            removeCallbacks(holdCheck); hasHoldPending = false; snapped = null
            return
        }
        assistTargets = null; assistPending.clear()
        when (action) {
            PrimaryAction.Draw -> {
                removeCallbacks(holdCheck); hasHoldPending = false
                if (recent) engine.strokeCancel() else { engine.strokeEnd(); listener.onDocumentChanged() }
                requestRender()
            }
            PrimaryAction.SelectRect, PrimaryAction.SelectEllipse, PrimaryAction.SelectLasso -> listener.onSelectionPreview(null)
            PrimaryAction.Liquify -> removeCallbacks(liquifyHold)
            PrimaryAction.ShapeLine, PrimaryAction.ShapeRect, PrimaryAction.ShapeEllipse -> listener.onShapePreview(null, false)
            else -> Unit
        }
    }

    private fun addLasso(x: Float, y: Float) {
        val n = lasso.size
        if (n >= 2 && hypot(x - lasso[n - 2], y - lasso[n - 1]) < 3f) return
        lasso.add(x); lasso.add(y)
    }

    private fun shapePoints(x: Float, y: Float): FloatArray {
        val x0 = min(startX, x); val x1 = max(startX, x)
        val y0 = min(startY, y); val y1 = max(startY, y)
        if (action == PrimaryAction.SelectRect) return floatArrayOf(x0, y0, x1, y0, x1, y1, x0, y1)
        val cx = (x0 + x1) / 2; val cy = (y0 + y1) / 2
        val rx = (x1 - x0) / 2; val ry = (y1 - y0) / 2
        val n = 96
        return FloatArray(n * 2) { k ->
            val a = (k / 2) * 2.0 * Math.PI / n
            if (k % 2 == 0) (cx + cos(a) * rx).toFloat() else (cy + sin(a) * ry).toFloat()
        }
    }

    /** Packs [x, y, pressure, tilt, orientation, time] for every historical sample. */
    private fun sendSamples(ev: MotionEvent, index: Int, includeHistory: Boolean) {
        val stylus = isStylus(ev, index)
        fun put(x: Float, y: Float, p: Float, tilt: Float, orient: Float, t: Long) =
            // Finger "pressure" is noise: -1 tells the engine to simulate it from speed.
            emitSample(x, y, if (stylus) p.coerceIn(0f, 1f) else -1f, tilt, orient, (t - primaryStart).toFloat())
        if (includeHistory) {
            for (h in 0 until ev.historySize) {
                put(
                    ev.getHistoricalX(index, h), ev.getHistoricalY(index, h),
                    ev.getHistoricalPressure(index, h),
                    ev.getHistoricalAxisValue(MotionEvent.AXIS_TILT, index, h),
                    ev.getHistoricalAxisValue(MotionEvent.AXIS_ORIENTATION, index, h),
                    ev.getHistoricalEventTime(h),
                )
            }
        }
        put(
            ev.getX(index), ev.getY(index), ev.getPressure(index),
            ev.getAxisValue(MotionEvent.AXIS_TILT, index), ev.getAxisValue(MotionEvent.AXIS_ORIENTATION, index),
            ev.eventTime,
        )
        flushSamples()
    }

    private var sampleCount = 0
    private fun writeSample(x: Float, y: Float, p: Float, tilt: Float, orient: Float, t: Float) {
        val o = sampleCount * 6
        samples[o] = x; samples[o + 1] = y; samples[o + 2] = p
        samples[o + 3] = tilt; samples[o + 4] = orient; samples[o + 5] = t
        sampleCount++
        if (sampleCount == 64) flushSamples()
    }
    private fun flushSamples() {
        if (sampleCount > 0) engine.strokeAdd(samples, sampleCount)
        sampleCount = 0
    }

    // ---- perspective drawing assist: once the stroke has a direction, it follows the
    // nearest guide (a line toward a vanishing point, or vertical/horizontal).
    private var assistTargets: FloatArray? = null
    private var assistOx = 0f
    private var assistOy = 0f
    private var assistDx = 0f
    private var assistDy = 0f
    private var assistDecided = false
    private val assistPending = ArrayList<FloatArray>()
    private val assistDecideDist = 14f * context.resources.displayMetrics.density

    private fun startAssist(x: Float, y: Float) {
        assistTargets = listener.assistTargets()
        assistOx = x; assistOy = y
        assistDecided = false
        assistPending.clear()
    }

    private fun emitSample(x: Float, y: Float, p: Float, tilt: Float, orient: Float, t: Float) {
        val targets = assistTargets
        if (targets == null) { writeSample(x, y, p, tilt, orient, t); return }
        if (!assistDecided) {
            assistPending.add(floatArrayOf(x, y, p, tilt, orient, t))
            val mx = x - assistOx; val my = y - assistOy
            val ml = hypot(mx, my)
            if (ml < assistDecideDist) return
            var best = -1f
            var k = 0
            while (k + 2 < targets.size) {
                var dx = targets[k + 1]; var dy = targets[k + 2]
                if (targets[k] == 0f) { dx -= assistOx; dy -= assistOy }  // toward the vanishing point
                val dl = hypot(dx, dy)
                if (dl > 1e-3f) {
                    val score = kotlin.math.abs((mx * dx + my * dy) / (ml * dl))
                    if (score > best) { best = score; assistDx = dx / dl; assistDy = dy / dl }
                }
                k += 3
            }
            if (best < 0f) { assistTargets = null; assistPending.forEach { writeSample(it[0], it[1], it[2], it[3], it[4], it[5]) }; assistPending.clear(); return }
            assistDecided = true
            for (q in assistPending) projectAndWrite(q[0], q[1], q[2], q[3], q[4], q[5])
            assistPending.clear()
            return
        }
        projectAndWrite(x, y, p, tilt, orient, t)
    }

    private fun projectAndWrite(x: Float, y: Float, p: Float, tilt: Float, orient: Float, t: Float) {
        val d = (x - assistOx) * assistDx + (y - assistOy) * assistDy
        writeSample(assistOx + assistDx * d, assistOy + assistDy * d, p, tilt, orient, t)
    }

    /** A short stroke that never got a direction is drawn as it was. */
    private fun endAssist() {
        if (assistPending.isNotEmpty()) {
            assistPending.forEach { writeSample(it[0], it[1], it[2], it[3], it[4], it[5]) }
            assistPending.clear()
            flushSamples()
        }
        assistTargets = null
    }

    // ------------------------------------------------------------------ gestures

    private fun beginGesture(ev: MotionEvent, excludeIndex: Int = -1) {
        val idx = (0 until ev.pointerCount).filter { it != excludeIndex }
        if (mode != Mode.Navigating && mode != Mode.Finishing) {
            gestureStart = ev.eventTime
            gestureMoved = false
            // Transform tool without a stylus: fingers move the content, not the view.
            gestureOnContent = listener.primaryAction() == PrimaryAction.MoveContent && !stylusSeen
        }
        mode = Mode.Navigating
        if (idx.size < 2) {
            gA = ev.getPointerId(idx[0]); gB = -1
            lastMidX = ev.getX(idx[0]); lastMidY = ev.getY(idx[0])
        } else {
            gA = ev.getPointerId(idx[0]); gB = ev.getPointerId(idx[1])
            val ax = ev.getX(idx[0]); val ay = ev.getY(idx[0])
            val bx = ev.getX(idx[1]); val by = ev.getY(idx[1])
            lastMidX = (ax + bx) / 2; lastMidY = (ay + by) / 2
            lastDist = hypot(bx - ax, by - ay).coerceAtLeast(1f)
            lastAngle = atan2(by - ay, bx - ax)
        }
        startMidX = lastMidX; startMidY = lastMidY
    }

    private fun moveGesture(ev: MotionEvent) {
        val ia = ev.findPointerIndex(gA)
        if (ia < 0) return
        val ib = if (gB >= 0) ev.findPointerIndex(gB) else -1
        val midX: Float
        val midY: Float
        var scale = 1f
        var dRot = 0f
        if (ib >= 0) {
            val ax = ev.getX(ia); val ay = ev.getY(ia)
            val bx = ev.getX(ib); val by = ev.getY(ib)
            midX = (ax + bx) / 2; midY = (ay + by) / 2
            val dist = hypot(bx - ax, by - ay).coerceAtLeast(1f)
            val angle = atan2(by - ay, bx - ax)
            scale = dist / lastDist
            dRot = angle - lastAngle
            if (dRot > Math.PI) dRot -= (2 * Math.PI).toFloat()
            if (dRot < -Math.PI) dRot += (2 * Math.PI).toFloat()
            lastDist = dist
            lastAngle = angle
        } else {
            midX = ev.getX(ia); midY = ev.getY(ia)
        }
        if (gestureOnContent) listener.onTransformGesture(lastMidX, lastMidY, midX, midY, scale, dRot)
        else engine.gesture(lastMidX, lastMidY, midX, midY, scale, dRot)
        lastMidX = midX; lastMidY = midY
        if (hypot(midX - startMidX, midY - startMidY) > touchSlop || abs(scale - 1f) > 0.02f || abs(dRot) > 0.02f) {
            gestureMoved = true
        }
        requestRender()
        listener.onViewChanged()
    }
}
