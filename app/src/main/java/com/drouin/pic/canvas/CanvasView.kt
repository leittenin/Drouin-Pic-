package com.drouin.pic.canvas

import android.annotation.SuppressLint
import android.content.Context
import android.opengl.GLSurfaceView
import android.os.Build
import android.view.MotionEvent
import android.view.ViewConfiguration
import com.drouin.pic.engine.Engine
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.atan2
import kotlin.math.hypot

/**
 * The drawing surface. Rendering happens on the GLSurfaceView thread; input is read
 * here and sent straight to the engine (no Compose in the input path).
 *
 * Input rules:
 * - Stylus always draws (its eraser end erases). Once a stylus has been seen,
 *   fingers stop drawing and only navigate, so a resting palm leaves no marks.
 * - With no stylus, one finger draws. If a second finger lands within 200 ms the
 *   stroke is cancelled (no history entry) and the touch becomes a gesture.
 * - Two fingers: pan, pinch zoom and rotate together.
 * - Quick tap with two fingers = undo, three fingers = redo.
 */
@SuppressLint("ViewConstructor")
class CanvasView(
    context: Context,
    private val engine: Engine,
    private val listener: Listener,
) : GLSurfaceView(context) {

    interface Listener {
        /** Called right before a stroke starts so the right brush is in the engine. */
        fun onPrepareStroke(eraserTip: Boolean)
        fun onDocumentChanged()
        fun onViewChanged()
        fun onUndoGesture()
        fun onRedoGesture()
    }

    private enum class Mode { Idle, Drawing, Navigating, Finishing }

    private var mode = Mode.Idle
    private var drawPointerId = -1
    private var strokeStartTime = 0L
    private var stylusSeen = false
    private val samples = FloatArray(6 * 64)

    // gesture state
    private var gA = -1
    private var gB = -1
    private var lastMidX = 0f
    private var lastMidY = 0f
    private var lastDist = 0f
    private var lastAngle = 0f
    private var gestureStart = 0L
    private var gestureMoved = false
    private var maxPointers = 0
    private var startMidX = 0f
    private var startMidY = 0f
    private val touchSlop = ViewConfiguration.get(context).scaledTouchSlop.toFloat()

    // If the pen stops, no new events arrive; one late frame lets the engine drop a
    // prediction that would otherwise stay ahead of the pen.
    private val staleFrame = Runnable { requestRender() }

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
            override fun onDrawFrame(gl: GL10?) = engine.drawFrame()
        })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onDetachedFromWindow() {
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
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.LOLLIPOP) requestUnbufferedDispatch(ev)
                val stylus = isStylus(ev, 0)
                if (stylus) stylusSeen = true
                maxPointers = 1
                if (stylus || !stylusSeen) {
                    startStroke(ev, 0)
                } else {
                    beginGesture(ev)  // finger while a stylus is in use: navigate only
                }
            }
            MotionEvent.ACTION_POINTER_DOWN -> {
                maxPointers = maxOf(maxPointers, ev.pointerCount)
                when (mode) {
                    Mode.Drawing -> {
                        val drawIndex = ev.findPointerIndex(drawPointerId)
                        val drawingWithStylus = drawIndex >= 0 && isStylus(ev, drawIndex)
                        if (!drawingWithStylus) {
                            if (ev.eventTime - strokeStartTime < 200) {
                                engine.strokeCancel()
                            } else {
                                engine.strokeEnd()
                                listener.onDocumentChanged()
                            }
                            requestRender()
                            beginGesture(ev)
                        }
                        // stylus drawing: extra fingers (palm) are ignored
                    }
                    Mode.Navigating, Mode.Finishing -> beginGesture(ev)
                    Mode.Idle -> beginGesture(ev)
                }
            }
            MotionEvent.ACTION_MOVE -> when (mode) {
                Mode.Drawing -> {
                    val i = ev.findPointerIndex(drawPointerId)
                    if (i >= 0) {
                        sendSamples(ev, i, includeHistory = true)
                        requestRender()
                        removeCallbacks(staleFrame)
                        postDelayed(staleFrame, 45)
                    }
                }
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
                    Mode.Drawing -> {
                        val i = ev.findPointerIndex(drawPointerId)
                        if (i >= 0) sendSamples(ev, i, includeHistory = true)
                        engine.strokeEnd()
                        requestRender()
                        listener.onDocumentChanged()
                    }
                    Mode.Navigating, Mode.Finishing -> {
                        engine.endGesture()
                        listener.onViewChanged()
                        val quick = ev.eventTime - gestureStart < 300 && !gestureMoved
                        if (quick && maxPointers == 2) listener.onUndoGesture()
                        else if (quick && maxPointers == 3) listener.onRedoGesture()
                    }
                    Mode.Idle -> Unit
                }
                mode = Mode.Idle
                drawPointerId = -1
            }
            MotionEvent.ACTION_CANCEL -> {
                if (mode == Mode.Drawing) {
                    engine.strokeCancel()
                    requestRender()
                }
                if (mode == Mode.Navigating || mode == Mode.Finishing) engine.endGesture()
                mode = Mode.Idle
            }
        }
        return true
    }

    private fun startStroke(ev: MotionEvent, index: Int) {
        val eraserTip = ev.getToolType(index) == MotionEvent.TOOL_TYPE_ERASER
        listener.onPrepareStroke(eraserTip)
        drawPointerId = ev.getPointerId(index)
        strokeStartTime = ev.eventTime
        engine.strokeBegin(ev.eventTime)
        sendSamples(ev, index, includeHistory = false)
        mode = Mode.Drawing
        requestRender()
    }

    /** Packs [x, y, pressure, tilt, orientation, time] for every historical sample. */
    private fun sendSamples(ev: MotionEvent, index: Int, includeHistory: Boolean) {
        val stylus = isStylus(ev, index)
        var n = 0
        fun flush() {
            if (n > 0) engine.strokeAdd(samples, n)
            n = 0
        }
        fun put(x: Float, y: Float, p: Float, tilt: Float, orient: Float, t: Long) {
            val o = n * 6
            samples[o] = x
            samples[o + 1] = y
            samples[o + 2] = if (stylus) p.coerceIn(0f, 1f) else 1f  // finger "pressure" is noise
            samples[o + 3] = tilt
            samples[o + 4] = orient
            samples[o + 5] = (t - strokeStartTime).toFloat()
            n++
            if (n == 64) flush()
        }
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
        flush()
    }

    private fun beginGesture(ev: MotionEvent, excludeIndex: Int = -1) {
        val idx = (0 until ev.pointerCount).filter { it != excludeIndex }
        if (mode != Mode.Navigating && mode != Mode.Finishing) {
            gestureStart = ev.eventTime
            gestureMoved = false
        }
        mode = Mode.Navigating
        if (idx.size < 2) {
            // one finger (stylus mode): pan only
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
        val midX: Float; val midY: Float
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
        engine.gesture(lastMidX, lastMidY, midX, midY, scale, dRot)
        lastMidX = midX; lastMidY = midY
        if (hypot(midX - startMidX, midY - startMidY) > touchSlop || kotlin.math.abs(scale - 1f) > 0.02f ||
            kotlin.math.abs(dRot) > 0.02f
        ) {
            gestureMoved = true
        }
        requestRender()
        listener.onViewChanged()
    }
}
