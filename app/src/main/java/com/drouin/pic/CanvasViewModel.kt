package com.drouin.pic

import android.app.Application
import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.asImageBitmap
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.drouin.pic.engine.BlendMode
import com.drouin.pic.engine.BrushImport
import com.drouin.pic.engine.BrushTips
import com.drouin.pic.engine.NativeEngine
import com.drouin.pic.engine.BrushLibrary
import com.drouin.pic.engine.BrushPreset
import com.drouin.pic.engine.BrushPreviews
import com.drouin.pic.engine.BrushSettings
import com.drouin.pic.engine.Engine
import com.drouin.pic.engine.EngineState
import com.drouin.pic.engine.EngineStats
import com.drouin.pic.engine.LayerInfo
import com.drouin.pic.engine.LiquifyMode
import com.drouin.pic.engine.Rgb
import com.drouin.pic.engine.SelectMode
import com.drouin.pic.engine.SymmetryMode
import com.drouin.pic.engine.ViewAction
import com.drouin.pic.rec.ProcessRecorder
import com.drouin.pic.rec.AudioMux
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.asCoroutineDispatcher
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import org.json.JSONArray
import java.io.File
import kotlin.math.roundToInt
import kotlin.math.min

enum class Tool { Brush, Eraser, Select, Transform, Liquify, Fill, Shape }

enum class ShapeKind(val label: String) { Line("Linha"), Rect("Retângulo"), Ellipse("Elipse") }

enum class TextFont(val label: String, val family: String) { Sans("Sem serifa", "sans-serif"), Serif("Serifa", "serif"), Mono("Mono", "monospace"), Condensed("Condensada", "sans-serif-condensed"), Hand("Cursiva", "cursive") }

enum class ExportFormat(val label: String, val mime: String, val ext: String) {
    PNG("PNG", "image/png", "png"), JPEG("JPEG", "image/jpeg", "jpg"), WEBP("WebP", "image/webp", "webp"),
    TIFF("TIFF", "image/tiff", "tif"), PDF("PDF", "application/pdf", "pdf"), PSD("PSD (camadas)", "image/vnd.adobe.photoshop", "psd"),
    DPIC("Projeto Drouin Pic", "application/octet-stream", "dpic"),
}

enum class TransformMode(val label: String) { Uniform("Mover e girar"), Free("Livre"), Distort("Distorcer") }

enum class SelectShape(val label: String) { Rect("Retângulo"), Ellipse("Elipse"), Lasso("Laço") }

enum class SaveStatus { Saved, Pending, Saving, Error }

/** Hue is kept separately so it survives greys (where RGB has no hue). */
data class Hsv(val h: Float, val s: Float, val v: Float) {
    val rgb: Rgb get() = Rgb.fromHsv(h, s, v)
}

/**
 * Holds the engine for the life of the screen, the tool/brush/colour state, and
 * owns autosave.
 *
 * The project lives in one file, filesDir/projects/atual.dpic. Every change marks the
 * document dirty and schedules a save 3 s later; leaving the app saves immediately.
 * The native writer goes through a temp file + rename, so an interrupted save never
 * damages the previous version. (A gallery with multiple projects is a later stage.)
 */
class CanvasViewModel(app: Application) : AndroidViewModel(app) {

    val store = ProjectStore(File(app.filesDir, "projects"))
    private val _projects = MutableStateFlow(store.list())
    val projects: StateFlow<List<ProjectMeta>> = _projects
    private val _project = MutableStateFlow<ProjectMeta?>(null)
    val project: StateFlow<ProjectMeta?> = _project
    private val _busy = MutableStateFlow<String?>(null)   // long operation in progress (export, open...)
    val busy: StateFlow<String?> = _busy
    private val prefs = app.getSharedPreferences("drouin_pic", Context.MODE_PRIVATE)

    private val _engine = MutableStateFlow<Engine?>(null)
    val engine: StateFlow<Engine?> = _engine

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message

    // ---- tools & brushes
    val library = BrushLibrary(File(app.filesDir, "brushes.json")).also { BrushTips.init(File(app.filesDir, "brush_tips")) }
    val tool = MutableStateFlow(Tool.Brush)
    val brush = MutableStateFlow(library.find("nanquim")!!.settings)
    val brushPresetId = MutableStateFlow("nanquim")
    val eraser = MutableStateFlow(library.find("macio")!!.settings.copy(size = 40f, flow = 1f, pressureOpacity = 0f))
    val eraserPresetId = MutableStateFlow("macio")
    private val _libraryVersion = MutableStateFlow(0)
    val libraryVersion: StateFlow<Int> = _libraryVersion

    // ---- brush icons (painted by the engine)
    private val _brushPreviews = MutableStateFlow<Map<String, ImageBitmap>>(emptyMap())
    val brushPreviews: StateFlow<Map<String, ImageBitmap>> = _brushPreviews
    private val _livePreview = MutableStateFlow<ImageBitmap?>(null)
    val livePreview: StateFlow<ImageBitmap?> = _livePreview
    private var livePreviewJob: Job? = null

    // ---- interaction feedback
    private val _toast = MutableStateFlow<String?>(null)
    val toast: StateFlow<String?> = _toast
    private var toastJob: Job? = null
    /** What the quick-adjust control is changing right now (shows the tip preview). */
    val adjusting = MutableStateFlow<String?>(null)

    // ---- colour
    val color = MutableStateFlow(loadColor())
    val colorHistory = MutableStateFlow(loadColors("color_history"))
    val palette = MutableStateFlow(loadColors("palette").ifEmpty { DEFAULT_PALETTE })
    /** True while the eyedropper waits for a tap on the canvas. */
    val picking = MutableStateFlow(false)

    // ---- selection & transform
    val selectShape = MutableStateFlow(SelectShape.Rect)
    val selectMode = MutableStateFlow(SelectMode.Replace)
    val transformMode = MutableStateFlow(TransformMode.Uniform)
    // fill
    val fillTolerance = MutableStateFlow(prefs.getFloat("fill_tol", 0.12f))
    val fillAllLayers = MutableStateFlow(prefs.getBoolean("fill_all", true))
    val fillGapClose = MutableStateFlow(prefs.getInt("fill_gap", 4))
    // shapes
    val shapeKind = MutableStateFlow(ShapeKind.Line)
    // symmetry & grid
    val symmetryMode = MutableStateFlow(SymmetryMode.None)
    val symmetryCount = MutableStateFlow(6)
    val gridSpacing = MutableStateFlow(prefs.getInt("grid", 0))
    /** Tablet: put the tool column on the right edge instead of the left. */
    val toolsOnRight = MutableStateFlow(prefs.getBoolean("tools_right", false))
    val haptics = MutableStateFlow(prefs.getBoolean("haptics", true))
    // palettes
    val paletteIndex = MutableStateFlow(prefs.getInt("palette_idx", 0))
    /** Last tab used in the colour panel (Disco/Clássico/Valores/Paletas). */
    var colorTab: Int
        get() = prefs.getInt("color_tab", 1)
        set(v) { prefs.edit().putInt("color_tab", v).apply() }
    val liquifyMode = MutableStateFlow(LiquifyMode.Push)
    val liquifySize = MutableStateFlow(140f)       // screen pixels
    val liquifyStrength = MutableStateFlow(0.6f)
    private val _transformBox = MutableStateFlow<FloatArray?>(null)
    val transformBox: StateFlow<FloatArray?> = _transformBox

    // ---- layers
    private val _layers = MutableStateFlow<List<LayerInfo>>(emptyList())
    val layers: StateFlow<List<LayerInfo>> = _layers
    private val _thumbs = MutableStateFlow<Map<Int, ImageBitmap>>(emptyMap())
    val thumbnails: StateFlow<Map<Int, ImageBitmap>> = _thumbs
    @Volatile var layersPanelOpen = false
        set(v) { field = v; if (v) refreshThumbnails() }

    private val _state = MutableStateFlow(EngineState())
    val state: StateFlow<EngineState> = _state

    /** Bumped whenever the picture changes outside of touch input (undo, redo, fit...). */
    // ------------------------------------------------------------------ process recording
    /** What the canvas view gives the recorder: run on the GL thread, frame counter, size. */
    class CanvasHooks(val queue: (Runnable) -> Unit, val drawn: () -> Long, val size: () -> Pair<Int, Int>)
    @Volatile private var hooks: CanvasHooks? = null
    private val recDispatcher = java.util.concurrent.Executors.newSingleThreadExecutor().asCoroutineDispatcher()  // recorder calls stay on one thread
    private var recorder: ProcessRecorder? = null
    val recordSteps = MutableStateFlow(prefs.getBoolean("rec_steps", true))
    val recordScreen = MutableStateFlow(prefs.getBoolean("rec_screen", false))
    data class RecInfo(val steps: Int = 0, val hasScreen: Boolean = false, val bytes: Long = 0, val screenLive: Boolean = false)
    private val _recInfo = MutableStateFlow(RecInfo())
    val recInfo: StateFlow<RecInfo> = _recInfo
    private var stepJob: Job? = null
    private var screenJob: Job? = null
    @Volatile private var foreground = true

    private val _frame = MutableStateFlow(0)
    val frame: StateFlow<Int> = _frame

    /** Performance overlay (fps, paint time, latency) for testing on real devices. */
    val showStats = MutableStateFlow(prefs.getBoolean("show_stats", false))
    private val _stats = MutableStateFlow(EngineStats())
    val stats: StateFlow<EngineStats> = _stats
    private var statsJob: Job? = null

    private val _saveStatus = MutableStateFlow(SaveStatus.Saved)
    val saveStatus: StateFlow<SaveStatus> = _saveStatus

    private val saveMutex = Mutex()
    @Volatile private var dirty = false
    private var pendingSave: Job? = null
    private var thumbJob: Job? = null

    init {
        com.drouin.pic.ui.Haptics.enabled = haptics.value
        renderLibraryPreviews()
        if (showStats.value) startStats()
    }

    private fun bitmapOf(px: IntArray, w: Int, h: Int): ImageBitmap =
        Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888).asImageBitmap()

    /** Every brush in the library gets its icon from a real sample stroke. */
    private fun renderLibraryPreviews() {
        viewModelScope.launch {
            val presets = library.all
            val map = withContext(Dispatchers.Default) {
                presets.associate { p -> p.id to bitmapOf(BrushPreviews.render(p.settings, PREVIEW_W, PREVIEW_H, INK, UNDER), PREVIEW_W, PREVIEW_H) }
            }
            _brushPreviews.value = map
        }
    }

    /** Preview of the brush being edited, refreshed shortly after the last change. */
    fun refreshLivePreview() {
        val s = currentSettings()
        livePreviewJob?.cancel()
        livePreviewJob = viewModelScope.launch {
            delay(90)
            _livePreview.value = withContext(Dispatchers.Default) {
                bitmapOf(BrushPreviews.render(s, LIVE_W, PREVIEW_H, INK, UNDER), LIVE_W, PREVIEW_H)
            }
        }
    }

    private fun showToast(text: String) {
        _toast.value = text
        toastJob?.cancel()
        toastJob = viewModelScope.launch { delay(1300); _toast.value = null }
    }

    // ------------------------------------------------------------------ projects

    fun refreshProjects() { _projects.value = store.list() }

    // Guards against double taps: one open and one close at a time.
    private var opening = false
    private var closing = false

    fun openProject(p: ProjectMeta) {
        if (_engine.value != null || opening || closing) return
        opening = true
        viewModelScope.launch {
            try { openProjectNow(p) } finally { opening = false }
        }
    }

    private suspend fun openProjectNow(p: ProjectMeta) {
        run {
            _busy.value = "Abrindo…"
            val file = store.file(p.id)
            val e = withContext(Dispatchers.IO) {
                if (file.exists()) Engine.load(file.absolutePath) else Engine.create(p.width, p.height)
            }
            _busy.value = null
            if (e == null) {
                showMessage("Não foi possível abrir \"${p.name}\": o arquivo está danificado. Ele foi mantido sem alterações.")
                return
            }
            e.setPrediction(prefs.getBoolean("prediction", true))
            e.setGrid(gridSpacing.value)
            e.setSymmetry(symmetryMode.value, symmetryCount.value)
            tool.value = Tool.Brush
            _project.value = p
            _engine.value = e
            dirty = !file.exists()  // a brand-new canvas is saved right away
            _saveStatus.value = if (dirty) SaveStatus.Pending else SaveStatus.Saved
            thumbsAllDirty = true
            _thumbs.value = emptyMap()
            loadAnimation(e)
            loadGuides(e)
            refreshAll()
            if (dirty) save()
            startRecorder(p)
        }
    }

    fun createProject(name: String, width: Int, height: Int, dpi: Int) {
        val p = store.create(name.trim().ifEmpty { "Sem título" }, width, height, dpi)
        refreshProjects()
        openProject(p)
    }

    /** Saves, writes the gallery thumbnail and goes back to the gallery. */
    fun closeProject() {
        val e = _engine.value ?: return
        if (closing) return
        closing = true
        stopPlayback()
        releasePlayer()
        viewModelScope.launch(NonCancellable) {
          try {
            commitSessions()
            stopRecorder()
            pendingSave?.cancel()
            dirty = true
            save()
            _engine.value = null
            _project.value = null
            e.release()  // the canvas view releases its own reference when it detaches
            refreshProjects()
          } finally { closing = false }
        }
    }

    private fun commitSessions() {
        val e = _engine.value ?: return
        if (_state.value.transforming) e.transformCommit()
        if (_state.value.liquifying) e.liquifyCommit()
    }

    fun renameProject(id: String, name: String) { store.rename(id, name); refreshProjects() }
    // Copying/deleting can mean hundreds of MB (drawing + process recording): never on the main thread.
    fun duplicateProject(id: String) {
        viewModelScope.launch {
            _busy.value = "Duplicando…"
            val ok = withContext(Dispatchers.IO) { runCatching { store.duplicate(id) }.getOrNull() != null }
            _busy.value = null
            refreshProjects()
            if (!ok) showMessage("Não foi possível duplicar (pouco espaço no aparelho?).")
        }
    }
    fun deleteProject(id: String) {
        viewModelScope.launch {
            withContext(Dispatchers.IO) { runCatching { store.delete(id) } }
            refreshProjects()
        }
    }

    /** Largest canvas offered on this device (tiles live in native memory; this keeps
     *  history and layers comfortable on mid-range phones). */
    val maxCanvasPixels: Long = run {
        val am = app.getSystemService(Context.ACTIVITY_SERVICE) as android.app.ActivityManager
        val mi = android.app.ActivityManager.MemoryInfo().also { am.getMemoryInfo(it) }
        val gb = mi.totalMem / (1024.0 * 1024 * 1024)
        when { gb >= 7.5 -> 64_000_000L; gb >= 5.5 -> 40_000_000L; gb >= 3.5 -> 24_000_000L; else -> 12_000_000L }
    }

    fun importProject(uri: Uri) {
        viewModelScope.launch {
            _busy.value = "Importando…"
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val tmp = File(getApplication<Application>().cacheDir, "import.dpic")
                    getApplication<Application>().contentResolver.openInputStream(uri)?.use { input -> tmp.outputStream().use { input.copyTo(it) } }
                        ?: error("não foi possível ler")
                    val e = Engine.load(tmp.absolutePath) ?: error("não é um projeto Drouin Pic válido")
                    val st = e.state()
                    e.release()
                    store.adopt(tmp, "Projeto importado", st.canvasWidth, st.canvasHeight).also { tmp.delete() }
                }
            }
            _busy.value = null
            result.onSuccess { refreshProjects(); showToast("Projeto importado") }
                .onFailure { showMessage("Não foi possível importar: ${it.message}") }
        }
    }

    // ------------------------------------------------------------------ export

    fun export(format: ExportFormat, uri: Uri, transparent: Boolean) {
        val e = _engine.value ?: return
        val p = _project.value ?: return
        viewModelScope.launch {
            _busy.value = "Exportando ${format.label}…"
            e.retain()
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val cr = getApplication<Application>().contentResolver
                    val cache = getApplication<Application>().cacheDir
                    when (format) {
                        ExportFormat.PSD, ExportFormat.TIFF -> {
                            val tmp = File(cache, "export.${format.ext}")
                            val ok = if (format == ExportFormat.PSD) e.exportPsd(tmp.absolutePath, p.dpi.toFloat()) else e.exportTiff(tmp.absolutePath, p.dpi.toFloat())
                            if (!ok) error("falha ao gerar o arquivo")
                            cr.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } } ?: error("destino indisponível")
                            tmp.delete()
                        }
                        ExportFormat.DPIC -> {
                            val tmp = File(cache, "export.dpic")
                            if (!e.save(tmp.absolutePath)) error("falha ao salvar")
                            cr.openOutputStream(uri)?.use { out -> tmp.inputStream().use { it.copyTo(out) } } ?: error("destino indisponível")
                            tmp.delete()
                        }
                        else -> {
                            val paper = !transparent || format == ExportFormat.JPEG || format == ExportFormat.PDF
                            val (w, h, px) = e.flatten(paper) ?: error("memória insuficiente para exportar esta tela")
                            val bmp = Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
                            cr.openOutputStream(uri)?.use { out ->
                                when (format) {
                                    ExportFormat.PNG -> bmp.compress(Bitmap.CompressFormat.PNG, 100, out)
                                    ExportFormat.JPEG -> bmp.compress(Bitmap.CompressFormat.JPEG, 95, out)
                                    ExportFormat.WEBP -> bmp.compress(
                                        if (android.os.Build.VERSION.SDK_INT >= 30) Bitmap.CompressFormat.WEBP_LOSSLESS else @Suppress("DEPRECATION") Bitmap.CompressFormat.WEBP,
                                        100, out)
                                    else -> {  // PDF: one page at the document's physical size
                                        val doc = android.graphics.pdf.PdfDocument()
                                        val pw = (w * 72f / p.dpi).toInt().coerceAtLeast(1)
                                        val ph = (h * 72f / p.dpi).toInt().coerceAtLeast(1)
                                        val page = doc.startPage(android.graphics.pdf.PdfDocument.PageInfo.Builder(pw, ph, 1).create())
                                        page.canvas.drawBitmap(bmp, null, android.graphics.Rect(0, 0, pw, ph), android.graphics.Paint(android.graphics.Paint.FILTER_BITMAP_FLAG))
                                        doc.finishPage(page)
                                        doc.writeTo(out)
                                        doc.close()
                                    }
                                }
                            } ?: error("destino indisponível")
                            bmp.recycle()
                        }
                    }
                }
            }
            e.release()
            _busy.value = null
            result.onSuccess { showToast("Exportado: ${format.label}") }
                .onFailure { showMessage("Não foi possível exportar: ${it.message}") }
        }
    }

    fun exportFileName(format: ExportFormat): String {
        val base = (_project.value?.name ?: "desenho").replace(Regex("[^\\p{L}\\p{N} _-]"), "").trim().ifEmpty { "desenho" }
        return "$base.${format.ext}"
    }

    fun showMessage(text: String) { _message.value = text }
    fun dismissMessage() { _message.value = null }

    // ------------------------------------------------------------------ tools

    fun setTool(t: Tool) {
        val e = _engine.value ?: return
        if (tool.value == Tool.Transform && t != Tool.Transform && _state.value.transforming) {
            e.transformCommit()
            documentChanged()
        }
        if (tool.value == Tool.Liquify && t != Tool.Liquify && _state.value.liquifying) {
            e.liquifyCommit()
            documentChanged()
        }
        if (t == Tool.Liquify && !_state.value.liquifying) {
            if (!e.liquifyBegin()) {
                showMessage(if (_state.value.activeIsGroup) "Escolha uma camada (não um grupo) para usar o liquify." else "A camada está vazia: não há o que deformar.")
                return
            }
            refreshAll()
        }
        if (t == Tool.Transform && !_state.value.transforming) {
            if (!e.transformBegin()) {
                showMessage(when {
                    _state.value.activeIsGroup -> "Grupos não podem ser transformados: escolha uma camada."
                    _state.value.hasSelection -> "Não há pixels dentro da seleção nesta camada."
                    else -> "A camada está vazia: não há o que transformar."
                })
                return
            }
            refreshAll()
            _frame.value++
        }
        picking.value = false
        tool.value = t
    }

    fun currentSettings(): BrushSettings = if (tool.value == Tool.Eraser) eraser.value else brush.value

    fun updateCurrent(f: (BrushSettings) -> BrushSettings) {
        if (tool.value == Tool.Eraser) eraser.value = f(eraser.value) else brush.value = f(brush.value)
        refreshLivePreview()
    }

    fun applyPreset(p: BrushPreset) {
        if (tool.value == Tool.Eraser) {
            eraser.value = p.settings; eraserPresetId.value = p.id
        } else {
            brush.value = p.settings; brushPresetId.value = p.id
        }
        refreshLivePreview()
    }

    fun currentPresetId(): String = if (tool.value == Tool.Eraser) eraserPresetId.value else brushPresetId.value

    fun saveCurrentAsNewBrush() {
        val n = library.custom.size + 1
        val p = library.addCustom("Meu pincel $n", currentSettings())
        if (tool.value == Tool.Eraser) eraserPresetId.value = p.id else brushPresetId.value = p.id
        _libraryVersion.value++
        renderLibraryPreviews()
        showToast("Pincel salvo em Meus pincéis")
    }

    fun updateCustomBrush() {
        val id = currentPresetId()
        if (library.find(id)?.custom == true) {
            library.updateCustom(id, currentSettings()); _libraryVersion.value++; renderLibraryPreviews()
            showToast("Pincel atualizado")
        }
    }

    fun resetToPreset() { library.find(currentPresetId())?.let { applyPreset(it) } }

    fun deleteCustomBrush(id: String) {
        library.deleteCustom(id)
        viewModelScope.launch(Dispatchers.IO) { BrushTips.prune(library.usedTips() + brush.value.tipId + eraser.value.tipId) }
        if (brushPresetId.value == id) applyPreset(library.builtIn.first { it.id == "nanquim" })
        _libraryVersion.value++
        renderLibraryPreviews()
    }

    /** Pushes the right settings into the engine just before a stroke begins. */
    fun prepareStroke(eraserTip: Boolean) {
        val e = _engine.value ?: return
        if (playing.value) stopPlayback()  // drawing while it plays: back to the selected frame
        val useEraser = eraserTip || tool.value == Tool.Eraser
        val settings = if (useEraser) eraser.value else brush.value
        val c = color.value.rgb
        e.setBrush(settings, c, useEraser)
        if (!useEraser) rememberColor(c.toArgb())
    }

    // ------------------------------------------------------------------ fill, shapes, text

    fun fillAt(x: Float, y: Float) {
        val e = _engine.value ?: return
        prefs.edit().putFloat("fill_tol", fillTolerance.value).putBoolean("fill_all", fillAllLayers.value).putInt("fill_gap", fillGapClose.value).apply()
        viewModelScope.launch {
            _busy.value = "Preenchendo…"
            val argb = color.value.rgb.toArgb()
            val ok = withContext(Dispatchers.Default) {
                runCatching { e.keepAlive { it.fill(x, y, argb, fillTolerance.value, fillAllLayers.value, fillGapClose.value, 1) } }.getOrDefault(false)
            }
            if (_engine.value !== e) { _busy.value = null; return@launch }
            _busy.value = null
            if (ok) { rememberColor(color.value.rgb.toArgb()); afterEdit() }
            else showToast(if (_state.value.activeIsGroup) "Escolha uma camada (não um grupo)" else "Nada a preencher aqui")
        }
    }

    /** Strokes a line/rectangle/ellipse with the current brush (screen points). */
    fun drawShape(points: FloatArray, closed: Boolean, uptime: Long) {
        val e = _engine.value ?: return
        if (points.size < 4) return
        prepareStroke(false)
        // Densify so the sampler sees a steady pen, at a calm speed (~1.2 px/ms).
        val dense = ArrayList<Float>()
        val n = points.size / 2
        val segs = if (closed) n else n - 1
        for (k in 0 until segs) {
            val x0 = points[k * 2]; val y0 = points[k * 2 + 1]
            val x1 = points[((k + 1) % n) * 2]; val y1 = points[((k + 1) % n) * 2 + 1]
            val len = kotlin.math.hypot(x1 - x0, y1 - y0)
            val steps = maxOf(1, (len / 4f).toInt())
            for (i in 0 until steps) { val t = i.toFloat() / steps; dense.add(x0 + (x1 - x0) * t); dense.add(y0 + (y1 - y0) * t) }
        }
        val lastIdx = if (closed) 0 else n - 1
        dense.add(points[lastIdx * 2]); dense.add(points[lastIdx * 2 + 1])
        e.strokeBegin(uptime)
        val buf = FloatArray(6 * 64)
        var count = 0
        var t = 0f
        var px = dense[0]; var py = dense[1]
        var i = 0
        while (i < dense.size) {
            val x = dense[i]; val y = dense[i + 1]
            t += kotlin.math.hypot(x - px, y - py) / 1.2f
            px = x; py = y
            val o = count * 6
            buf[o] = x; buf[o + 1] = y; buf[o + 2] = 1f; buf[o + 3] = 0f; buf[o + 4] = 0f; buf[o + 5] = t
            count++
            if (count == 64) { e.strokeAdd(buf, count); count = 0 }
            i += 2
        }
        if (count > 0) e.strokeAdd(buf, count)
        e.strokeEnd()
        documentChanged()
        _frame.value++
    }

    /** Shape correction: 0 off, 1 hold the pen still at the end of a stroke, 2 automatic. */
    val quickShapeMode = MutableStateFlow(prefs.getInt("quick_shape", 1))
    fun setQuickShapeMode(m: Int) { quickShapeMode.value = m; prefs.edit().putInt("quick_shape", m).apply() }
    private var quickShapeHintShown = prefs.getBoolean("quick_shape_hint", false)

    /** Draws the corrected shape in place of the stroke (already cancelled by the canvas). */
    fun quickShape(shape: com.drouin.pic.canvas.QuickShape, uptime: Long, replace: Boolean) {
        val e = _engine.value ?: return
        if (replace) e.undo()  // the ellipse just drawn, replaced by its circle
        drawShape(shape.points(), shape.closed, uptime)
        if (!replace && shape.kind == com.drouin.pic.canvas.QuickShape.ELLIPSE && !quickShapeHintShown) {
            quickShapeHintShown = true
            prefs.edit().putBoolean("quick_shape_hint", true).apply()
            showToast("Elipse · toque com outro dedo para virar círculo")
        }
    }

    /** Renders text with the platform's typography and adds it as a new layer, then
     *  switches to Transform so it can be placed. */
    fun insertText(text: String, sizePx: Float, font: TextFont, bold: Boolean, align: Int) {
        val e = _engine.value ?: return
        val st = _state.value
        if (text.isBlank()) return
        viewModelScope.launch {
            val result = withContext(Dispatchers.Default) {
                runCatching {
                    val paint = android.text.TextPaint(android.graphics.Paint.ANTI_ALIAS_FLAG).apply {
                        this.color = this@CanvasViewModel.color.value.rgb.toArgb()
                        textSize = sizePx
                        typeface = android.graphics.Typeface.create(font.family, if (bold) android.graphics.Typeface.BOLD else android.graphics.Typeface.NORMAL)
                    }
                    val maxW = (st.canvasWidth * 0.9f).toInt().coerceAtLeast(16)
                    val alignment = when (align) { 1 -> android.text.Layout.Alignment.ALIGN_CENTER; 2 -> android.text.Layout.Alignment.ALIGN_OPPOSITE; else -> android.text.Layout.Alignment.ALIGN_NORMAL }
                    val measured = text.lines().maxOf { paint.measureText(it) }.toInt() + 4
                    val layout = android.text.StaticLayout.Builder.obtain(text, 0, text.length, paint, minOf(maxW, measured).coerceAtLeast(8))
                        .setAlignment(alignment).build()
                    val w = layout.width.coerceAtLeast(1); val h = layout.height.coerceAtLeast(1)
                    val bmp = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
                    layout.draw(android.graphics.Canvas(bmp))
                    val px = IntArray(w * h)
                    bmp.getPixels(px, 0, w, 0, 0, w, h)
                    bmp.recycle()
                    if (_engine.value !== e) error("o desenho foi fechado")
                    e.keepAlive { it.importImage(px, w, h, (st.canvasWidth - w) / 2, (st.canvasHeight - h) / 2, text.lines().first().take(24)) }
                }
            }
            if (_engine.value !== e) return@launch
            result.onSuccess { id ->
                if (id == 0) showMessage("Limite de camadas atingido.")
                else { afterEdit(); setTool(Tool.Transform) }
            }.onFailure { showMessage("Não foi possível criar o texto (${it.message}).") }
        }
    }

    fun setSymmetry(mode: SymmetryMode, count: Int = symmetryCount.value) {
        symmetryMode.value = mode
        symmetryCount.value = count
        _engine.value?.setSymmetry(mode, count)
        _frame.value++
    }

    fun setGrid(spacing: Int) {
        gridSpacing.value = spacing
        prefs.edit().putInt("grid", spacing).apply()
        _engine.value?.setGrid(spacing)
        _frame.value++
    }

    fun setToolsOnRight(v: Boolean) { toolsOnRight.value = v; prefs.edit().putBoolean("tools_right", v).apply() }
    fun setHaptics(v: Boolean) { haptics.value = v; prefs.edit().putBoolean("haptics", v).apply(); com.drouin.pic.ui.Haptics.enabled = v }

    // ------------------------------------------------------------------ palettes & brush files

    /** Built-in palettes (original colour sets) followed by the user's own palette. */
    val builtInPalettes: List<Pair<String, List<Int>>> = listOf(
        "Essencial" to DEFAULT_PALETTE,
        "Peles" to listOf(0xFFFBE3D3, 0xFFF3C9A9, 0xFFE8B08A, 0xFFD69872, 0xFFC17F5B, 0xFFA66A48, 0xFF8A5539, 0xFF6B402B, 0xFF4E2E20, 0xFF35201A, 0xFFE9B9A6, 0xFFB98473).map { it.toInt() },
        "Paisagem" to listOf(0xFF1E3D59, 0xFF3F6E8C, 0xFF8FB8CF, 0xFFDDEAF0, 0xFF2E5932, 0xFF5E8C4A, 0xFFA3BF6B, 0xFFE9DCA6, 0xFFB98A57, 0xFF7A5634, 0xFF4A3524, 0xFFF2A65A).map { it.toInt() },
        "Pastel" to listOf(0xFFF7C5CC, 0xFFF9DCC4, 0xFFFDF1C4, 0xFFD5F0C9, 0xFFC4E7F2, 0xFFCDD3F7, 0xFFE6CCF2, 0xFFF2E8DF, 0xFFBFD8D2, 0xFFE8D5B9, 0xFFD9C2E0, 0xFFC9E4DE).map { it.toInt() },
        "Neon" to listOf(0xFFFF2E63, 0xFFFF9F1C, 0xFFFFE600, 0xFF39FF14, 0xFF00F5D4, 0xFF00BBF9, 0xFF7B2FF7, 0xFFF15BB5, 0xFF0B0C10, 0xFF1F2833, 0xFFFFFFFF, 0xFFC5C6C7).map { it.toInt() },
        "Tons de cinza" to (0..11).map { i -> val v = (i * 255 / 11); (0xFF shl 24) or (v shl 16) or (v shl 8) or v },
    )

    fun selectPalette(i: Int) { paletteIndex.value = i; prefs.edit().putInt("palette_idx", i).apply() }

    fun exportBrush(uri: Uri) {
        val settings = currentSettings()
        val name = library.find(currentPresetId())?.name ?: "Pincel"
        viewModelScope.launch {
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    val json = BrushImport.export(name, settings)
                    getApplication<Application>().contentResolver.openOutputStream(uri)?.use { it.write(json.toByteArray()) } ?: error("x")
                }.isSuccess
            }
            if (ok) showToast("Pincel exportado") else showMessage("Não foi possível exportar o pincel.")
        }
    }

    /** Photoshop (.abr), Clip Studio (.sut), Procreate (.brush/.brushset), Drouin Pic (.dpbrush) or an image as a stamp. */
    fun importBrush(uri: Uri) {
        viewModelScope.launch {
            _busy.value = "Lendo pincéis…"
            val app = getApplication<Application>()
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val name = runCatching {
                        app.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME, android.provider.OpenableColumns.SIZE), null, null, null)?.use { c ->
                            if (c.moveToFirst()) { if (!c.isNull(1) && c.getLong(1) > 300L * 1024 * 1024) error("arquivo grande demais"); c.getString(0) } else null
                        }
                    }.getOrNull() ?: "Pincel"
                    val bytes = app.contentResolver.openInputStream(uri)?.use { it.readBytes() } ?: error("não foi possível ler")
                    val r = BrushImport.import(bytes, name)
                    val added = library.addCustomAll(r.brushes, BrushLibrary.CAT_IMPORTED)
                    added to r.kind
                }
            }
            _busy.value = null
            result.onSuccess { (added, kind) ->
                added.firstOrNull()?.let { applyPreset(it) }
                _libraryVersion.value++
                renderLibraryPreviews()
                showToast(if (added.size == 1) "Pincel importado: ${added[0].name}" else "${added.size} pincéis importados ($kind)")
            }.onFailure { showMessage("Não foi possível importar: ${it.message}") }
        }
    }

    /** Uses an image as the stamp shape of the current brush (dark or opaque = paint). */
    fun setTipFromImage(uri: Uri) {
        viewModelScope.launch {
            val id = withContext(Dispatchers.IO) {
                runCatching {
                    val bytes = getApplication<Application>().contentResolver.openInputStream(uri)!!.use { it.readBytes() }
                    val bmp = android.graphics.BitmapFactory.decodeByteArray(bytes, 0, bytes.size) ?: error("imagem")
                    val g = BrushImport.grayOf(bmp, darkIsPaint = true)
                    BrushTips.save(g, bmp.width, bmp.height).also { bmp.recycle() }
                }.getOrNull()
            }
            if (id == null) { showMessage("Não foi possível usar essa imagem."); return@launch }
            updateCurrent { it.copy(tipId = id, hardness = 1f, tiltRoundness = 0f) }
            showToast("Forma do pincel trocada")
        }
    }

    fun clearTip() = updateCurrent { it.copy(tipId = "") }

    // ------------------------------------------------------------------ colour

    fun setColor(hsv: Hsv) {
        color.value = hsv
        prefs.edit().putFloat("color_h", hsv.h).putFloat("color_s", hsv.s).putFloat("color_v", hsv.v).apply()
    }

    /**
     * Changing the hue of a near-black or grey colour shows no difference at all, which
     * reads as "colours don't work". So when the current colour has almost no
     * saturation or brightness, picking a hue also makes it visible.
     */
    fun setHue(h: Float) {
        val c = color.value
        setColor(if (c.s < 0.15f || c.v < 0.2f) Hsv(h, maxOf(c.s, 0.8f), maxOf(c.v, 0.85f)) else c.copy(h = h))
    }

    private fun loadColor(): Hsv =
        if (prefs.contains("color_h")) Hsv(prefs.getFloat("color_h", 220f), prefs.getFloat("color_s", 0.8f), prefs.getFloat("color_v", 0.1f))
        else Hsv(220f, 0.25f, 0.12f)
    fun setColorRgb(rgb: Rgb) {
        val (h, s, v) = rgb.toHsv()
        // keep the previous hue for greys so the picker doesn't jump to red
        setColor(Hsv(if (s == 0f) color.value.h else h, s, v))
    }

    private fun rememberColor(argb: Int) {
        val list = colorHistory.value
        if (list.firstOrNull() == argb) return
        val next = (listOf(argb) + list.filter { it != argb }).take(16)
        colorHistory.value = next
        saveColors("color_history", next)
    }

    fun addToPalette() {
        val c = color.value.rgb.toArgb()
        if (c in palette.value) return
        val next = (palette.value + c).take(40)
        palette.value = next
        saveColors("palette", next)
    }

    fun removeFromPalette(argb: Int) {
        val next = palette.value.filter { it != argb }
        palette.value = next
        saveColors("palette", next)
    }

    fun startPicking() { picking.value = true }

    fun pickAt(x: Float, y: Float) {
        val e = _engine.value ?: return
        setColorRgb(Rgb.fromArgb(e.pickColor(x, y)))
        picking.value = false
    }

    private fun loadColors(key: String): List<Int> = runCatching {
        val arr = JSONArray(prefs.getString(key, "[]"))
        (0 until arr.length()).map { arr.getInt(it) }
    }.getOrDefault(emptyList())

    private fun saveColors(key: String, list: List<Int>) {
        prefs.edit().putString(key, JSONArray(list).toString()).apply()
    }

    // ------------------------------------------------------------------ selection

    fun commitSelection(screenPoints: FloatArray) {
        val e = _engine.value ?: return
        if (screenPoints.size < 6) return
        e.selectPolygon(screenPoints, selectMode.value)
        afterEdit()
    }

    fun selectAll() { _engine.value?.selectAll(); afterEdit() }
    fun clearSelection() { _engine.value?.clearSelection(); afterEdit() }
    fun invertSelection() { _engine.value?.invertSelection(); afterEdit() }

    // ------------------------------------------------------------------ transform

    fun transformGesture(fx: Float, fy: Float, tx: Float, ty: Float, scale: Float, dRot: Float) {
        _engine.value?.transformGesture(fx, fy, tx, ty, scale, dRot)
        _transformBox.value = _engine.value?.transformBox()
    }

    fun transformFlipH() { _engine.value?.transformFlipH(); afterTransformChange() }
    fun transformFlipV() { _engine.value?.transformFlipV(); afterTransformChange() }
    fun transformReset() { _engine.value?.transformReset(); afterTransformChange() }

    fun transformApply() {
        _engine.value?.transformCommit()
        tool.value = Tool.Brush
        _transformBox.value = null
        documentChanged()
        _frame.value++
    }

    fun transformCancel() {
        _engine.value?.transformCancel()
        tool.value = Tool.Brush
        refreshAll()
        _frame.value++
    }

    fun transformCorner(corner: Int, x: Float, y: Float) {
        val mode = if (transformMode.value == TransformMode.Distort) 1 else 0
        _engine.value?.transformCorner(corner, x, y, mode)
        _transformBox.value = _engine.value?.transformBox()
    }

    // ------------------------------------------------------------------ liquify

    fun liquifyDab(x: Float, y: Float, dx: Float, dy: Float) {
        _engine.value?.liquifyDab(liquifyMode.value, x, y, dx, dy, liquifySize.value / 2f, liquifyStrength.value)
    }

    fun liquifyApply() {
        _engine.value?.liquifyCommit()
        tool.value = Tool.Brush
        documentChanged()
        _frame.value++
    }

    fun liquifyCancel() {
        _engine.value?.liquifyCancel()
        tool.value = Tool.Brush
        refreshAll()
        _frame.value++
    }

    private fun afterTransformChange() {
        _transformBox.value = _engine.value?.transformBox()
        _frame.value++
    }

    fun refreshTransformBox() { _transformBox.value = _engine.value?.transformBox() }

    // ------------------------------------------------------------------ layers

    fun selectLayer(id: Int) { _engine.value?.setActiveLayer(id); afterEdit(changedPixels = false) }
    fun newLayer() {
        val e = _engine.value ?: return
        if (e.newLayer() == 0) showMessage("Limite de camadas atingido.")
        afterEdit()
    }
    fun deleteLayer(id: Int) { _engine.value?.deleteLayer(id); afterEdit() }
    fun duplicateLayer(id: Int) {
        val e = _engine.value ?: return
        if (e.duplicateLayer(id) == 0) showMessage("Limite de camadas atingido.")
        afterEdit()
    }
    /** `up` moves towards the top of the stack, entering/leaving groups on the way. */
    fun moveLayer(id: Int, up: Boolean) {
        val e = _engine.value ?: return
        if (up) e.moveLayerUp(id) else e.moveLayerDown(id)
        afterEdit()
    }
    fun newGroup(id: Int) {
        val e = _engine.value ?: return
        if (e.newGroup(id) == 0) showMessage("Limite de camadas atingido.")
        afterEdit()
    }
    fun ungroup(id: Int) { _engine.value?.ungroup(id); afterEdit() }
    fun flattenGroup(id: Int) { _engine.value?.flattenGroup(id); afterEdit() }
    fun toggleCollapsed(l: LayerInfo) { _engine.value?.setGroupCollapsed(l.id, !l.collapsed); refreshAll(); markDirty() }
    fun mergeDown(id: Int) { _engine.value?.mergeDown(id); thumbsAllDirty = true; afterEdit() }
    fun clearLayer(id: Int) { _engine.value?.clearLayer(id); thumbsAllDirty = true; afterEdit() }
    fun setLayerOpacity(id: Int, v: Float) { _engine.value?.setLayerOpacity(id, v); afterEdit(changedPixels = false) }
    fun setLayerVisible(id: Int, v: Boolean) { _engine.value?.setLayerVisible(id, v); afterEdit(changedPixels = false) }
    fun setLayerBlend(id: Int, m: BlendMode) { _engine.value?.setLayerBlend(id, m); afterEdit(changedPixels = false) }
    fun setLayerAlphaLock(id: Int, v: Boolean) { _engine.value?.setLayerAlphaLock(id, v); afterEdit(changedPixels = false) }
    fun setLayerClipped(id: Int, v: Boolean) { _engine.value?.setLayerClipped(id, v); afterEdit(changedPixels = false) }
    fun renameLayer(id: Int, name: String) { _engine.value?.renameLayer(id, name.trim().ifEmpty { "Camada" }); afterEdit(changedPixels = false) }
    fun addMask(id: Int) {
        val e = _engine.value ?: return
        if (e.addMask(id)) { e.setActiveLayer(id); e.setPaintMask(true) }
        afterEdit()
    }
    fun deleteMask(id: Int) { _engine.value?.deleteMask(id); afterEdit() }
    fun applyMask(id: Int) { _engine.value?.applyMask(id); afterEdit() }
    fun setPaintMask(mask: Boolean) { _engine.value?.setPaintMask(mask); refreshState() }

    fun importImage(uri: Uri) {
        val e = _engine.value ?: return
        val st = _state.value
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) {
                runCatching {
                    val cr = getApplication<Application>().contentResolver
                    val bounds = BitmapFactory.Options().apply { inJustDecodeBounds = true }
                    cr.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, bounds) }
                    if (bounds.outWidth <= 0) error("formato não suportado")
                    // Decode at most ~2x the canvas size, then scale exactly to fit.
                    var sample = 1
                    while (bounds.outWidth / (sample * 2) >= st.canvasWidth && bounds.outHeight / (sample * 2) >= st.canvasHeight) sample *= 2
                    val opts = BitmapFactory.Options().apply { inSampleSize = sample; inPreferredConfig = Bitmap.Config.ARGB_8888 }
                    var bmp = cr.openInputStream(uri)?.use { BitmapFactory.decodeStream(it, null, opts) } ?: error("não foi possível ler")
                    val scale = min(1f, min(st.canvasWidth.toFloat() / bmp.width, st.canvasHeight.toFloat() / bmp.height))
                    if (scale < 1f) {
                        val scaled = Bitmap.createScaledBitmap(bmp, (bmp.width * scale).toInt().coerceAtLeast(1), (bmp.height * scale).toInt().coerceAtLeast(1), true)
                        if (scaled !== bmp) bmp.recycle()
                        bmp = scaled
                    }
                    val px = IntArray(bmp.width * bmp.height)
                    bmp.getPixels(px, 0, bmp.width, 0, 0, bmp.width, bmp.height)
                    val w = bmp.width; val h = bmp.height
                    bmp.recycle()
                    if (_engine.value !== e) error("o desenho foi fechado")
                    e.keepAlive { it.importImage(px, w, h, (st.canvasWidth - w) / 2, (st.canvasHeight - h) / 2, "Imagem") }
                }
            }
            if (_engine.value !== e) return@launch
            result.onSuccess { id -> if (id == 0) showMessage("Não foi possível importar: limite de camadas atingido.") }
                .onFailure { showMessage("Não foi possível importar a imagem (${it.message}).") }
            afterEdit()
        }
    }

    /** Keeps the engine alive while background work uses it (the project may close meanwhile). */
    private inline fun <T> Engine.keepAlive(block: (Engine) -> T): T {
        if (!tryRetain()) error("o desenho foi fechado")
        try { return block(this) } finally { release() }
    }

    private var thumbsAllDirty = true
    private var lastThumbLayout: List<Long> = emptyList()

    /**
     * Layer thumbnails. Only what can have changed is redrawn: the active layer and the
     * groups above it, plus new layers; everything after undo/redo or a layer reshuffle.
     */
    private fun refreshThumbnails(all: Boolean = false) {
        val e = _engine.value ?: return
        thumbJob?.cancel()
        thumbJob = viewModelScope.launch {
            delay(120)  // coalesce bursts of edits
            val layers = _layers.value
            val layout = layers.map { (it.id.toLong() shl 32) or (it.parent.toLong() and 0xFFFFFFFFL) }
            val old = _thumbs.value
            val full = all || thumbsAllDirty || layout != lastThumbLayout || old.isEmpty()
            val ids: List<Int> = if (full) layers.map { it.id } else {
                val byId = layers.associateBy { it.id }
                val want = LinkedHashSet<Int>()
                var cur = layers.firstOrNull { it.active }
                var guard = 0
                while (cur != null && guard++ < 64) { want += cur.id; cur = byId[cur.parent] }
                layers.forEach { if (it.id !in old) want += it.id }
                want.toList()
            }
            val fresh = withContext(Dispatchers.Default) {
                runCatching {
                    e.keepAlive { eng ->
                        ids.associateWith { id ->
                            val (w, h, px) = eng.thumbnail(id, 96)
                            Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888).asImageBitmap()
                        }
                    }
                }.getOrNull()
            } ?: return@launch
            if (_engine.value !== e) return@launch
            val keep = layers.map { it.id }.toSet()
            _thumbs.value = old.filterKeys { it in keep } + fresh
            lastThumbLayout = layout
            if (full) thumbsAllDirty = false
        }
    }

    // ------------------------------------------------------------------ history & view

    fun undo() {
        _engine.value?.let {
            val label = it.historyLabels().first
            val wasSession = _state.value.transforming || _state.value.liquifying
            if (it.undo()) {
                thumbsAllDirty = true
                if (tool.value == Tool.Transform || tool.value == Tool.Liquify) tool.value = Tool.Brush
                afterEdit()
                showToast(if (wasSession) "Cancelado" else "Desfeito: ${label.ifEmpty { "ação" }}")
            }
        }
    }
    fun redo() {
        _engine.value?.let {
            val label = it.historyLabels().second
            if (it.redo()) { thumbsAllDirty = true; afterEdit(); showToast("Refeito: ${label.ifEmpty { "ação" }}") }
        }
    }

    fun viewAction(a: ViewAction) { _engine.value?.viewAction(a); _frame.value++; refreshState(); refreshTransformBox() }

    fun toggleMirror() = viewAction(if (_state.value.mirrored) ViewAction.MirrorOff else ViewAction.MirrorOn)

    fun setPrediction(on: Boolean) {
        _engine.value?.setPrediction(on)
        prefs.edit().putBoolean("prediction", on).apply()
        refreshState()
    }

    fun setShowStats(on: Boolean) {
        showStats.value = on
        prefs.edit().putBoolean("show_stats", on).apply()
        if (on) startStats() else { statsJob?.cancel(); statsJob = null }
    }

    private fun startStats() {
        statsJob?.cancel()
        statsJob = viewModelScope.launch {
            while (isActive) {
                _engine.value?.let { _stats.value = it.stats() }
                delay(250)
            }
        }
    }

    fun refreshState() {
        _engine.value?.let { _state.value = it.state() }
    }

    private fun refreshAll() {
        val e = _engine.value ?: return
        _state.value = e.state()
        _layers.value = e.layers()
        _transformBox.value = e.transformBox()
        if (layersPanelOpen || anim.value.enabled) refreshThumbnails()
        refreshFrames()
    }

    private fun afterEdit(changedPixels: Boolean = true) {
        refreshAll()
        _frame.value++
        markDirty()
        requestStepFrame()
        if (!changedPixels) return
    }

    /** Called after a stroke ends. */
    fun documentChanged() {
        refreshAll()
        markDirty()
        requestStepFrame()
    }

    private fun markDirty() {
        dirty = true
        _saveStatus.value = SaveStatus.Pending
        pendingSave?.cancel()
        pendingSave = viewModelScope.launch {
            delay(3000)
            save()
        }
    }

    /** Saves now if anything changed (called when the app goes to the background). */
    // ------------------------------------------------------------------ eye comfort
    /** Darkens (0..0.6) and warms (0..1) the white paper on screen only: drawings and exports don't change. */
    val paperDim = MutableStateFlow(prefs.getFloat("paper_dim", 0f))
    val paperWarm = MutableStateFlow(prefs.getFloat("paper_warm", 0f))
    fun setPaperComfort(dim: Float = paperDim.value, warm: Float = paperWarm.value) {
        paperDim.value = dim.coerceIn(0f, 0.6f); paperWarm.value = warm.coerceIn(0f, 1f)
        prefs.edit().putFloat("paper_dim", paperDim.value).putFloat("paper_warm", paperWarm.value).apply()
        _engine.value?.setDisplayFilter(paperDim.value, paperWarm.value)
        _frame.value++
    }

    // ------------------------------------------------------------------ guides: perspective and comic panels
    enum class GuideEdit { None, Perspective, Panels }
    val guideEdit = MutableStateFlow(GuideEdit.None)
    private val _guideTick = MutableStateFlow(0)
    val guideTick: StateFlow<Int> = _guideTick  // redraw the handles (view or guides changed)

    /** mode 0 off, 1..3 vanishing points; pts = x,y canvas pairs; assist = strokes follow the guides. */
    data class Perspective(val mode: Int = 0, val pts: List<Float> = List(6) { 0f }, val assist: Boolean = false)
    val perspective = MutableStateFlow(Perspective())

    data class Panels(
        val rects: List<List<Float>> = emptyList(),  // x, y, w, h (canvas px)
        val border: Float = 8f,
        val gutter: Float = 0f,
        val margin: Float = 0f,
        val layerPerPanel: Boolean = true,
        val bordersLayer: Int = 0,
        val template: Int = -1,
        val groups: List<Int> = emptyList(),   // panel group (clipped layers) by panel index
    )
    val panels = MutableStateFlow(Panels())
    val selectedPanel = MutableStateFlow(-1)

    private fun writeMeta(key: String, value: org.json.JSONObject) {
        val e = _engine.value ?: return
        val root = runCatching { org.json.JSONObject(e.meta.ifBlank { "{}" }) }.getOrDefault(org.json.JSONObject())
        root.put(key, value)
        e.meta = root.toString()
        markDirty()
    }

    private fun loadGuides(e: Engine) {
        val root = runCatching { org.json.JSONObject(e.meta.ifBlank { "{}" }) }.getOrDefault(org.json.JSONObject())
        perspective.value = root.optJSONObject("persp")?.let { o ->
            val arr = o.optJSONArray("pts")
            Perspective(o.optInt("mode").coerceIn(0, 3), List(6) { i -> arr?.optDouble(i, 0.0)?.toFloat() ?: 0f }, o.optBoolean("assist"))
        } ?: Perspective()
        panels.value = root.optJSONObject("panels")?.let { o ->
            val rs = o.optJSONArray("rects")
            Panels(
                rects = (0 until (rs?.length() ?: 0)).map { i -> rs!!.getJSONArray(i).let { a -> List(4) { k -> a.getDouble(k).toFloat() } } },
                border = o.optDouble("border", 8.0).toFloat(), gutter = o.optDouble("gutter", 0.0).toFloat(),
                margin = o.optDouble("margin", 0.0).toFloat(), layerPerPanel = o.optBoolean("layerPerPanel", true),
                bordersLayer = o.optInt("bordersLayer"), template = o.optInt("template", -1),
                groups = o.optJSONArray("groups")?.let { g -> (0 until g.length()).map { g.getInt(it) } } ?: emptyList(),
            )
        } ?: Panels()
        guideEdit.value = GuideEdit.None
        selectedPanel.value = -1
        e.setDisplayFilter(paperDim.value, paperWarm.value)
        pushGuides()
    }

    private fun pushGuides() {
        val e = _engine.value ?: return
        val p = perspective.value
        e.setPerspective(p.mode, p.pts.toFloatArray())
        val editingPanels = guideEdit.value == GuideEdit.Panels
        e.setPanelGuides(if (editingPanels) panels.value.rects.flatten().toFloatArray() else null, selectedPanel.value)
        _guideTick.value++
        _frame.value++
    }

    fun refreshGuides() { _guideTick.value++ }

    fun setGuideEdit(m: GuideEdit) {
        guideEdit.value = m
        if (m == GuideEdit.Panels && panels.value.rects.isEmpty()) applyPanelTemplate(0)
        pushGuides()
    }

    private fun savePerspective() {
        val p = perspective.value
        writeMeta("persp", org.json.JSONObject().put("mode", p.mode).put("assist", p.assist).put("pts", org.json.JSONArray(p.pts.map { it.toDouble() })))
        pushGuides()
    }

    /** Switches the number of vanishing points; new ones start at sensible places on the page. */
    fun setPerspectiveMode(mode: Int) {
        val st = _engine.value?.state() ?: return
        val w = st.canvasWidth.toFloat(); val h = st.canvasHeight.toFloat()
        val cur = perspective.value
        val pts = cur.pts.toMutableList()
        if (cur.mode == 0 || pts.all { it == 0f }) {
            pts[0] = w * 0.5f; pts[1] = h * 0.4f
        }
        if (mode >= 2 && (cur.mode < 2 || (pts[2] == 0f && pts[3] == 0f))) {
            pts[0] = w * 0.12f; pts[1] = h * 0.4f; pts[2] = w * 0.88f; pts[3] = h * 0.4f
        }
        if (mode == 3 && (cur.mode < 3 || (pts[4] == 0f && pts[5] == 0f))) { pts[4] = w * 0.5f; pts[5] = h * 0.95f }
        perspective.value = cur.copy(mode = mode.coerceIn(0, 3), pts = pts, assist = if (mode == 0) false else cur.assist)
        if (mode == 0 && guideEdit.value == GuideEdit.Perspective) guideEdit.value = GuideEdit.None
        savePerspective()
    }

    fun setPerspectiveAssist(on: Boolean) { perspective.value = perspective.value.copy(assist = on); savePerspective() }

    /** For the canvas: where strokes may snap. Entries [type, x, y]: type 0 = point (screen), 1 = direction. */
    fun assistTargets(): FloatArray? {
        val p = perspective.value
        val e = _engine.value ?: return null
        if (p.mode == 0 || !p.assist || guideEdit.value != GuideEdit.None) return null
        val s = e.toScreen((p.pts.take(p.mode * 2) + listOf(0f, 0f, 1000f, 0f, 0f, 1000f)).toFloatArray())
        val n = p.mode * 2
        val ox = s[n]; val oy = s[n + 1]
        val hx = s[n + 2] - ox; val hy = s[n + 3] - oy
        val vx = s[n + 4] - ox; val vy = s[n + 5] - oy
        val out = ArrayList<Float>()
        for (i in 0 until p.mode) { out += 0f; out += s[i * 2]; out += s[i * 2 + 1] }
        if (p.mode <= 2) { out += 1f; out += vx; out += vy }   // verticals
        if (p.mode == 1) { out += 1f; out += hx; out += hy }   // horizontals
        return out.toFloatArray()
    }

    // ---- comic panels
    val panelTemplates = listOf("1 quadro", "2 lado a lado", "2 empilhados", "3 faixas", "4 (2×2)", "1 + 2", "2 + 1", "6 (2×3)", "Mangá 5")

    private fun savePanels() {
        val p = panels.value
        writeMeta("panels", org.json.JSONObject().put("border", p.border.toDouble()).put("gutter", p.gutter.toDouble())
            .put("margin", p.margin.toDouble()).put("layerPerPanel", p.layerPerPanel).put("bordersLayer", p.bordersLayer)
            .put("template", p.template).put("groups", org.json.JSONArray(p.groups))
            .put("rects", org.json.JSONArray(p.rects.map { r -> org.json.JSONArray(r.map { it.toDouble() }) })))
        pushGuides()
    }

    /** Lays out a template inside the margins, with the gutter between panels. */
    fun applyPanelTemplate(t: Int) {
        val st = _engine.value?.state() ?: return
        val w = st.canvasWidth.toFloat(); val h = st.canvasHeight.toFloat()
        val cur = panels.value
        val m = if (cur.margin > 0f) cur.margin else minOf(w, h) * 0.06f
        val g = if (cur.gutter > 0f) cur.gutter else minOf(w, h) * 0.025f
        val border = if (cur.rects.isEmpty() && cur.template < 0) (minOf(w, h) * 0.004f).coerceIn(2f, 24f) else cur.border
        val x0 = m; val y0 = m; val iw = w - 2 * m; val ih = h - 2 * m
        // rows of relative widths, with relative heights
        fun grid(rows: List<Pair<Float, List<Float>>>): List<List<Float>> {
            val out = ArrayList<List<Float>>()
            val totalH = rows.sumOf { it.first.toDouble() }.toFloat()
            var y = y0
            val usableH = ih - g * (rows.size - 1)
            for ((rh, cols) in rows) {
                val hh = usableH * rh / totalH
                val totalW = cols.sum()
                val usableW = iw - g * (cols.size - 1)
                var x = x0
                for (c in cols) { val ww = usableW * c / totalW; out.add(listOf(x, y, ww, hh)); x += ww + g }
                y += hh + g
            }
            return out
        }
        val rects = when (t) {
            0 -> grid(listOf(1f to listOf(1f)))
            1 -> grid(listOf(1f to listOf(1f, 1f)))
            2 -> grid(listOf(1f to listOf(1f), 1f to listOf(1f)))
            3 -> grid(listOf(1f to listOf(1f), 1f to listOf(1f), 1f to listOf(1f)))
            4 -> grid(listOf(1f to listOf(1f, 1f), 1f to listOf(1f, 1f)))
            5 -> grid(listOf(1.2f to listOf(1f), 1f to listOf(1f, 1f)))
            6 -> grid(listOf(1f to listOf(1f, 1f), 1.2f to listOf(1f)))
            7 -> grid(listOf(1f to listOf(1f, 1f), 1f to listOf(1f, 1f), 1f to listOf(1f, 1f)))
            else -> grid(listOf(1f to listOf(1.6f, 1f), 1.3f to listOf(1f), 1f to listOf(1f, 1.4f)))
        }
        panels.value = cur.copy(rects = rects, gutter = g, margin = m, border = border, template = t)
        selectedPanel.value = -1
        savePanels()
    }

    fun setPanelStyle(border: Float = panels.value.border, layerPerPanel: Boolean = panels.value.layerPerPanel) {
        panels.value = panels.value.copy(border = border.coerceIn(0f, 120f), layerPerPanel = layerPerPanel); savePanels()
    }

    /** Re-lays out the current template with new spacing (only while it's still a template). */
    fun setPanelSpacing(gutter: Float, margin: Float) {
        val t = panels.value.template
        panels.value = panels.value.copy(gutter = gutter.coerceAtLeast(0f), margin = margin.coerceAtLeast(0f))
        if (t >= 0) applyPanelTemplate(t) else savePanels()
    }

    /** Splits the selected panel in two (vertical line = side by side). */
    fun splitPanel(vertical: Boolean) {
        val i = selectedPanel.value
        val cur = panels.value
        val r = cur.rects.getOrNull(i) ?: return
        val g = cur.gutter
        val (a, b) = if (vertical) {
            val ww = (r[2] - g) / 2f
            listOf(r[0], r[1], ww, r[3]) to listOf(r[0] + ww + g, r[1], ww, r[3])
        } else {
            val hh = (r[3] - g) / 2f
            listOf(r[0], r[1], r[2], hh) to listOf(r[0], r[1] + hh + g, r[2], hh)
        }
        if (a[2] < 16f || a[3] < 16f) return
        val list = cur.rects.toMutableList(); list[i] = a; list.add(i + 1, b)
        panels.value = cur.copy(rects = list, template = -1)
        savePanels()
    }

    fun deletePanel() {
        val i = selectedPanel.value
        val cur = panels.value
        if (i !in cur.rects.indices) return
        panels.value = cur.copy(rects = cur.rects.toMutableList().also { it.removeAt(i) }, template = -1)
        selectedPanel.value = -1
        savePanels()
    }

    fun addPanel() {
        val st = _engine.value?.state() ?: return
        val w = st.canvasWidth.toFloat(); val h = st.canvasHeight.toFloat()
        val cur = panels.value
        panels.value = cur.copy(rects = cur.rects + listOf(listOf(w * 0.3f, h * 0.35f, w * 0.4f, h * 0.3f)), template = -1)
        selectedPanel.value = panels.value.rects.size - 1
        savePanels()
    }

    /** Draws the borders and keeps each panel's layer group in step with its shape. */
    fun applyPanels() {
        val e = _engine.value ?: return
        val p = panels.value
        if (p.rects.isEmpty()) { showMessage("Não há quadros para aplicar."); return }
        val existing = p.bordersLayer.takeIf { id -> _layers.value.any { it.id == id } } ?: 0
        val r = e.applyComicPanels(p.rects.flatten().toFloatArray(), p.border, 0xFF111111.toInt(),
            p.layerPerPanel, 0xFFFFFFFF.toInt(), existing, p.groups.toIntArray())
        val id = r.firstOrNull() ?: 0
        if (id == 0) { showMessage("Não foi possível aplicar os quadros (limite de camadas?)."); return }
        val groups = r.drop(1)
        val added = groups.count { it != 0 } - p.groups.count { g -> g != 0 && _layers.value.any { it.id == g } }
        panels.value = p.copy(bordersLayer = id, groups = groups)
        thumbsAllDirty = true
        guideEdit.value = GuideEdit.None
        selectedPanel.value = -1
        savePanels()
        afterEdit()
        showToast(when {
            existing == 0 && p.layerPerPanel -> "Quadros aplicados · cada um com sua camada"
            existing == 0 -> "Quadros aplicados"
            p.layerPerPanel && added > 0 -> "Quadros atualizados · $added quadro(s) novo(s) com camada"
            p.layerPerPanel -> "Quadros e recortes atualizados"
            else -> "Bordas atualizadas"
        })
    }

    /** Fits the page into the part of the screen above an open panel. */
    fun fitAbovePanel(top: Float, bottom: Float) {
        val e = _engine.value ?: return
        e.fitRegion(top, bottom)
        refreshState()
        _guideTick.value++
        _frame.value++
    }

    // ---- handles on the canvas (vanishing points / panel corners and edges)
    private var dragStartCanvas: FloatArray? = null
    private var dragRectStart: List<Float>? = null

    /** Screen positions of the draggable handles for the guide being edited. */
    fun guideHandles(): FloatArray? {
        val e = _engine.value ?: return null
        return when (guideEdit.value) {
            GuideEdit.Perspective -> perspective.value.let { p -> if (p.mode == 0) null else e.toScreen(p.pts.take(p.mode * 2).toFloatArray()) }
            GuideEdit.Panels -> panels.value.rects.getOrNull(selectedPanel.value)?.let { r ->
                val x0 = r[0]; val y0 = r[1]; val x1 = r[0] + r[2]; val y1 = r[1] + r[3]
                val mx = (x0 + x1) / 2; val my = (y0 + y1) / 2
                // corners TL, TR, BR, BL, then edges top, right, bottom, left
                e.toScreen(floatArrayOf(x0, y0, x1, y0, x1, y1, x0, y1, mx, y0, x1, my, mx, y1, x0, my))
            }
            GuideEdit.None -> null
        }
    }

    fun onGuideDown(x: Float, y: Float, handle: Int) {
        val e = _engine.value ?: return
        dragStartCanvas = e.toCanvas(floatArrayOf(x, y))
        dragRectStart = panels.value.rects.getOrNull(selectedPanel.value)
    }

    fun onGuideDrag(handle: Int, x: Float, y: Float) {
        val e = _engine.value ?: return
        val c = e.toCanvas(floatArrayOf(x, y))
        when (guideEdit.value) {
            GuideEdit.Perspective -> if (handle >= 0) {
                val p = perspective.value
                val pts = p.pts.toMutableList(); pts[handle * 2] = c[0]; pts[handle * 2 + 1] = c[1]
                perspective.value = p.copy(pts = pts)
                pushGuides()
            }
            GuideEdit.Panels -> {
                val r0 = dragRectStart ?: return
                val s0 = dragStartCanvas ?: return
                val dx = c[0] - s0[0]; val dy = c[1] - s0[1]
                var x0 = r0[0]; var y0 = r0[1]; var x1 = r0[0] + r0[2]; var y1 = r0[1] + r0[3]
                when (handle) {
                    -1 -> { x0 += dx; x1 += dx; y0 += dy; y1 += dy }  // whole panel
                    0 -> { x0 += dx; y0 += dy }
                    1 -> { x1 += dx; y0 += dy }
                    2 -> { x1 += dx; y1 += dy }
                    3 -> { x0 += dx; y1 += dy }
                    4 -> y0 += dy
                    5 -> x1 += dx
                    6 -> y1 += dy
                    7 -> x0 += dx
                }
                val nx0 = minOf(x0, x1); val ny0 = minOf(y0, y1)
                val nw = maxOf(16f, kotlin.math.abs(x1 - x0)); val nh = maxOf(16f, kotlin.math.abs(y1 - y0))
                val list = panels.value.rects.toMutableList()
                val i = selectedPanel.value
                if (i in list.indices) { list[i] = listOf(nx0, ny0, nw, nh); panels.value = panels.value.copy(rects = list, template = -1); pushGuides() }
            }
            GuideEdit.None -> Unit
        }
    }

    fun onGuideUp(x: Float, y: Float, moved: Boolean, handle: Int) {
        val e = _engine.value ?: return
        when (guideEdit.value) {
            GuideEdit.Perspective -> if (moved) savePerspective()
            GuideEdit.Panels -> {
                if (!moved) {
                    // Tap: select the panel under the finger (topmost first), or none.
                    val c = e.toCanvas(floatArrayOf(x, y))
                    selectedPanel.value = panels.value.rects.indexOfLast { r -> c[0] in r[0]..(r[0] + r[2]) && c[1] in r[1]..(r[1] + r[3]) }
                    pushGuides()
                } else savePanels()
            }
            GuideEdit.None -> Unit
        }
        dragStartCanvas = null; dragRectStart = null
    }

    /** Whether a drag starting here edits a guide (handle or inside the selected panel). */
    fun guideGrabs(x: Float, y: Float, handle: Int): Boolean {
        if (handle >= 0) return true
        if (guideEdit.value != GuideEdit.Panels) return false
        val e = _engine.value ?: return false
        val r = panels.value.rects.getOrNull(selectedPanel.value) ?: return false
        val c = e.toCanvas(floatArrayOf(x, y))
        return c[0] in r[0]..(r[0] + r[2]) && c[1] in r[1]..(r[1] + r[3])
    }

    // ------------------------------------------------------------------ animation
    // Every top-level layer or group is one frame (bottom = first), like an animation
    // assistant: only the current frame shows, with onion skins around it.

    enum class PlayMode(val label: String) { Loop("Repetir"), PingPong("Vai e volta"), Once("Uma vez") }
    enum class AnimExport(val label: String, val mime: String, val ext: String) {
        GIF("GIF", "image/gif", "gif"), MP4("MP4", "video/mp4", "mp4"), PNG("PNG (quadros em ZIP)", "application/zip", "zip"),
    }
    data class AnimSettings(
        val enabled: Boolean = false,
        val fps: Int = 12,
        val mode: PlayMode = PlayMode.Loop,
        val onionCount: Int = 2,
        val onionOpacity: Float = 0.4f,
        val onionTint: Boolean = true,
        val background: Boolean = false,
        val foreground: Boolean = false,
        val holds: Map<Int, Int> = emptyMap(),   // frame item id -> how many frames it lasts
        val audioName: String = "",              // soundtrack (file kept next to the project)
        val audioOffsetMs: Int = 0,              // where in the sound the animation starts
        val audioMuted: Boolean = false,
        val gifDither: Boolean = false,
        val pinned: Set<Int> = emptySet(),       // frame item ids shown on every later frame
        val pinnedOpacity: Float = 0.25f,        // how faded the reference frames look
    )
    data class FrameInfo(val index: Int, val id: Int, val name: String, val isGroup: Boolean, val hold: Int, val pinned: Boolean = false)

    val anim = MutableStateFlow(AnimSettings())
    val playing = MutableStateFlow(false)
    private val _frames = MutableStateFlow<List<FrameInfo>>(emptyList())
    val frames: StateFlow<List<FrameInfo>> = _frames
    private val _currentFrame = MutableStateFlow(0)
    val currentFrame: StateFlow<Int> = _currentFrame
    private var playJob: Job? = null
    private var playFrame = -1

    private fun refreshFrames() {
        val ls = _layers.value
        val a = anim.value
        val roots = ls.filter { it.parent == 0 }.reversed()  // the list is top-first
        _frames.value = roots.mapIndexed { i, l -> FrameInfo(i, l.id, l.name, l.isGroup, (a.holds[l.id] ?: 1).coerceAtLeast(1), l.id in a.pinned) }
        // Current frame: the top-level ancestor of the active layer.
        val byId = ls.associateBy { it.id }
        var cur = ls.firstOrNull { it.active }
        var guard = 0
        while (cur != null && cur.parent != 0 && guard++ < 64) cur = byId[cur.parent]
        val idx = roots.indexOfFirst { it.id == cur?.id }
        if (!playing.value) _currentFrame.value = idx.coerceAtLeast(0)
    }

    private fun loadAnimation(e: Engine) {
        val a = runCatching {
            val o = org.json.JSONObject(e.meta.ifBlank { "{}" }).optJSONObject("anim") ?: return@runCatching AnimSettings()
            val holds = mutableMapOf<Int, Int>()
            o.optJSONObject("holds")?.let { h -> h.keys().forEach { k -> k.toIntOrNull()?.let { id -> holds[id] = h.getInt(k).coerceIn(1, 48) } } }
            AnimSettings(
                enabled = o.optBoolean("enabled"),
                fps = o.optInt("fps", 12).coerceIn(1, 60),
                mode = PlayMode.entries.getOrElse(o.optInt("mode")) { PlayMode.Loop },
                onionCount = o.optInt("onionCount", 2).coerceIn(0, 12),
                onionOpacity = o.optDouble("onionOpacity", 0.4).toFloat().coerceIn(0f, 1f),
                onionTint = o.optBoolean("onionTint", true),
                background = o.optBoolean("background"),
                foreground = o.optBoolean("foreground"),
                holds = holds,
                audioName = o.optString("audioName", ""),
                audioOffsetMs = o.optInt("audioOffsetMs", 0).coerceAtLeast(0),
                audioMuted = o.optBoolean("audioMuted"),
                gifDither = o.optBoolean("gifDither"),
                pinned = o.optJSONArray("pinned")?.let { arr -> (0 until arr.length()).map { arr.getInt(it) }.toSet() } ?: emptySet(),
                pinnedOpacity = o.optDouble("pinnedOpacity", 0.25).toFloat().coerceIn(0.05f, 1f),
            )
        }.getOrDefault(AnimSettings())
        val p = _project.value
        anim.value = a
        // The project file holds the sound; the file next to it is only a copy the
        // player can open. Rebuild that copy, or (projects from 0.8.1) move the old
        // file into the project.
        if (p != null) {
            val side = store.audioFile(p.id)
            val embedded = e.audioSize()
            when {
                embedded > 0 && (!side.exists() || side.length() != embedded.toLong()) ->
                    runCatching { e.audio()?.let { side.writeBytes(it) } }
                embedded == 0 && side.exists() && a.audioName.isNotEmpty() ->
                    if (side.length() <= MAX_AUDIO_BYTES) runCatching { e.setAudio(side.readBytes()); markDirty() }
                embedded == 0 && side.exists() -> side.delete()
            }
            if (a.audioName.isNotEmpty() && e.audioSize() == 0) anim.value = a.copy(audioName = "")
            if (a.audioName.isEmpty() && e.audioSize() > 0) anim.value = a.copy(audioName = "Som")
        }
        playing.value = false
        playFrame = -1
        pushAnimation(e)
        refreshAudioDuration()
    }

    // ---- soundtrack
    private var player: android.media.MediaPlayer? = null
    private val _audioDurationMs = MutableStateFlow(0)
    val audioDurationMs: StateFlow<Int> = _audioDurationMs

    private fun audioFile(): File? = _project.value?.let { store.audioFile(it.id) }?.takeIf { it.exists() && anim.value.audioName.isNotEmpty() }

    private fun refreshAudioDuration() {
        val f = audioFile()
        viewModelScope.launch(Dispatchers.IO) {
            _audioDurationMs.value = if (f == null) 0 else runCatching {
                val r = android.media.MediaMetadataRetriever()
                try { r.setDataSource(f.absolutePath); r.extractMetadata(android.media.MediaMetadataRetriever.METADATA_KEY_DURATION)?.toInt() ?: 0 } finally { r.release() }
            }.getOrDefault(0)
        }
    }

    fun importAudio(uri: Uri) {
        val p = _project.value ?: return
        val owner = _engine.value ?: return  // the sound belongs to this drawing, even if another opens meanwhile
        viewModelScope.launch {
            val app = getApplication<Application>()
            val name = runCatching {
                app.contentResolver.query(uri, arrayOf(android.provider.OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
                    if (c.moveToFirst()) c.getString(0) else null
                }
            }.getOrNull() ?: "Som"
            val ok = withContext(Dispatchers.IO) {
                runCatching {
                    val dst = store.audioFile(p.id)
                    val tmp = File(dst.parentFile, dst.name + ".tmp")
                    app.contentResolver.openInputStream(uri)!!.use { i -> tmp.outputStream().use { i.copyTo(it) } }
                    // Must be something the phone can decode.
                    val ex = android.media.MediaExtractor()
                    val hasAudio = try {
                        ex.setDataSource(tmp.absolutePath)
                        (0 until ex.trackCount).any { ex.getTrackFormat(it).getString(android.media.MediaFormat.KEY_MIME)?.startsWith("audio/") == true }
                    } finally { ex.release() }
                    if (!hasAudio) { tmp.delete(); error("sem áudio") }
                    if (tmp.length() > MAX_AUDIO_BYTES) { tmp.delete(); error("grande") }
                    if (!tmp.renameTo(dst)) { tmp.copyTo(dst, overwrite = true); tmp.delete() }
                    val bytes = dst.readBytes()
                    owner.keepAlive { it.setAudio(bytes) }  // goes inside the project file
                }.fold({ "" }, { it.message ?: "erro" })
            }
            if (ok == "grande") { showMessage("Som grande demais (máximo de ${MAX_AUDIO_BYTES / (1024 * 1024)} MB). Use um trecho menor ou MP3."); return@launch }
            if (ok.isNotEmpty()) { showMessage("Esse arquivo não tem um som que o aparelho consiga ler."); return@launch }
            if (_engine.value !== owner) return@launch  // drawing closed meanwhile
            releasePlayer()
            updateAnimation { it.copy(audioName = name.take(80), audioOffsetMs = 0) }
            refreshAudioDuration()
            showToast("Som adicionado")
        }
    }

    fun removeAudio() {
        val p = _project.value ?: return
        releasePlayer()
        store.audioFile(p.id).delete()
        _engine.value?.setAudio(null)
        updateAnimation { it.copy(audioName = "", audioOffsetMs = 0) }
        _audioDurationMs.value = 0
    }

    private fun releasePlayer() { runCatching { player?.release() }; player = null }

    /** Starts the sound at the position matching `atMs` of the animation pass. */
    private fun playAudioAt(atMs: Long) {
        val a = anim.value
        val f = audioFile() ?: return
        if (a.audioMuted) return
        val pos = a.audioOffsetMs + atMs
        if (_audioDurationMs.value in 1..pos) { player?.pause(); return }
        runCatching {
            val mp = player ?: android.media.MediaPlayer().also { it.setDataSource(f.absolutePath); it.prepare(); player = it }
            mp.seekTo(pos.toInt())
            mp.start()
        }
    }

    private fun pauseAudio() { runCatching { if (player?.isPlaying == true) player?.pause() } }

    private fun pushAnimation(e: Engine? = _engine.value) {
        val a = anim.value
        e?.setAnimation(a.enabled, if (playing.value) playFrame else -1, a.onionCount, a.onionOpacity, a.onionTint, a.background, a.foreground,
            a.pinned.toIntArray(), a.pinnedOpacity)
        _frame.value++
    }

    /** Changes the settings, saves them in the project and redraws. */
    fun updateAnimation(change: (AnimSettings) -> AnimSettings) {
        val e = _engine.value ?: return
        val before = anim.value
        val a = change(before)
        anim.value = a
        val root = runCatching { org.json.JSONObject(e.meta.ifBlank { "{}" }) }.getOrDefault(org.json.JSONObject())
        root.put("anim", org.json.JSONObject().apply {
            put("enabled", a.enabled); put("fps", a.fps); put("mode", a.mode.ordinal)
            put("onionCount", a.onionCount); put("onionOpacity", a.onionOpacity.toDouble()); put("onionTint", a.onionTint)
            put("background", a.background); put("foreground", a.foreground)
            put("holds", org.json.JSONObject().apply { a.holds.forEach { (id, n) -> if (n > 1) put(id.toString(), n) } })
            put("audioName", a.audioName); put("audioOffsetMs", a.audioOffsetMs); put("audioMuted", a.audioMuted)
            put("gifDither", a.gifDither)
            put("pinned", org.json.JSONArray(a.pinned.toList())); put("pinnedOpacity", a.pinnedOpacity.toDouble())
        })
        e.meta = root.toString()
        markDirty()
        if (!a.enabled && playing.value) stopPlayback()
        pushAnimation(e)
        refreshFrames()
        if (a.enabled && !before.enabled) refreshThumbnails()
    }

    fun setAnimationEnabled(on: Boolean) = updateAnimation { it.copy(enabled = on) }

    fun selectFrame(i: Int) {
        val e = _engine.value ?: return
        if (playing.value) stopPlayback()
        if (e.selectFrame(i)) { _currentFrame.value = i; afterEdit(changedPixels = false) }
    }

    fun addFrame() {
        val e = _engine.value ?: return
        if (playing.value) stopPlayback()
        if (!e.newFrame()) { showMessage("Limite de quadros atingido (300 camadas no total)."); return }
        afterEdit()
    }

    fun duplicateFrame(i: Int) {
        val f = _frames.value.getOrNull(i) ?: return
        val e = _engine.value ?: return
        if (e.duplicateLayer(f.id) == 0) { showMessage("Limite de quadros atingido."); return }
        val hold = f.hold
        afterEdit()
        // the copy keeps the frame's duration
        val copy = _frames.value.getOrNull(i + 1)
        if (copy != null && hold > 1) updateAnimation { a -> a.copy(holds = a.holds + (copy.id to hold)) }
    }

    fun deleteFrame(i: Int) {
        val f = _frames.value.getOrNull(i) ?: return
        val e = _engine.value ?: return
        if (_frames.value.size <= 1 || !e.deleteLayer(f.id)) { showMessage("A animação precisa de pelo menos um quadro."); return }
        afterEdit()
    }

    fun moveFrame(from: Int, to: Int) {
        val e = _engine.value ?: return
        if (e.moveFrame(from, to)) afterEdit()
    }

    /** Erases the frame's drawing (all its layers). Undoable. */
    fun clearFrame(i: Int) {
        val e = _engine.value ?: return
        if (playing.value) stopPlayback()
        if (e.clearFrame(i)) { thumbsAllDirty = true; afterEdit(); showToast("Quadro limpo · desfazer traz de volta") }
        else showToast("O quadro já está vazio")
    }

    /** Pins a frame: a faded reference on every later frame while drawing. */
    fun setPinned(i: Int, on: Boolean) {
        val f = _frames.value.getOrNull(i) ?: return
        updateAnimation { a -> a.copy(pinned = if (on) a.pinned + f.id else a.pinned - f.id) }
    }

    fun setHold(i: Int, n: Int) {
        val f = _frames.value.getOrNull(i) ?: return
        updateAnimation { a -> a.copy(holds = if (n <= 1) a.holds - f.id else a.holds + (f.id to n.coerceIn(1, 48))) }
    }

    /** Frame order of one pass, as the play mode dictates. */
    private fun playOrder(n: Int, mode: PlayMode): List<Int> = when {
        n <= 0 -> emptyList()
        mode == PlayMode.PingPong && n > 2 -> (0 until n) + (n - 2 downTo 1)
        else -> (0 until n).toList()
    }

    fun togglePlayback() { if (playing.value) stopPlayback() else startPlayback() }

    private fun startPlayback() {
        val e = _engine.value ?: return
        val list = _frames.value
        if (list.size < 2) { showToast("Adicione quadros para animar"); return }
        if (!anim.value.enabled) setAnimationEnabled(true)
        playing.value = true
        playJob?.cancel()
        playJob = viewModelScope.launch {
            val start = _currentFrame.value
            var first = true
            do {
                val a = anim.value
                val frames = _frames.value
                val order = playOrder(frames.size, a.mode)
                // first pass starts from the selected frame
                val from = if (first) order.indexOf(start).coerceAtLeast(0) else 0
                first = false
                // the sound restarts with every pass (so a loop stays in sync)
                playAudioAt((0 until from).sumOf { 1000L * (frames.getOrNull(order[it])?.hold ?: 1) / a.fps.coerceAtLeast(1) })
                for (k in from until order.size) {
                    val f = order[k]
                    playFrame = f
                    _currentFrame.value = f
                    pushAnimation(e)
                    val hold = frames.getOrNull(f)?.hold ?: 1
                    delay((1000L * hold / anim.value.fps.coerceAtLeast(1)).coerceAtLeast(16))
                }
            } while (anim.value.mode != PlayMode.Once)
            stopPlayback()
        }
    }

    fun stopPlayback() {
        if (!playing.value && playJob == null) return
        playJob?.cancel()
        playJob = null
        pauseAudio()
        playing.value = false
        playFrame = -1
        pushAnimation()
        refreshFrames()
    }

    fun animationFileName(fmt: AnimExport): String {
        val base = (_project.value?.name ?: "Drouin Pic").replace(Regex("[^\\p{L}\\p{N} _-]"), "").trim().ifEmpty { "Drouin Pic" }
        return "$base - animação.${fmt.ext}"
    }

    /** Renders every frame on the GPU and writes the chosen format. `long` = long side in px. */
    fun exportAnimation(fmt: AnimExport, long: Int, uri: Uri) {
        val e = _engine.value ?: return
        val frames = _frames.value
        if (frames.isEmpty()) return
        stopPlayback()
        val a = anim.value
        val st = e.state()
        val ratio = st.canvasWidth.toFloat() / st.canvasHeight
        fun even(v: Float, mult: Int) = ((v / mult).roundToInt() * mult).coerceAtLeast(mult * 2)
        val (w, h) = when (fmt) {
            AnimExport.MP4 -> if (ratio >= 1) 1088.coerceAtMost(even(st.canvasWidth.toFloat(), 16)).let { it to even(it / ratio, 16) }
                              else 1088.coerceAtMost(even(st.canvasHeight.toFloat(), 16)).let { even(it * ratio, 16) to it }
            AnimExport.GIF -> { val l = long.coerceAtMost(maxOf(st.canvasWidth, st.canvasHeight)); if (ratio >= 1) l to (l / ratio).roundToInt().coerceAtLeast(1) else (l * ratio).roundToInt().coerceAtLeast(1) to l }
            AnimExport.PNG -> { val l = minOf(4096, maxOf(st.canvasWidth, st.canvasHeight)); if (ratio >= 1) l to (l / ratio).roundToInt().coerceAtLeast(1) else (l * ratio).roundToInt().coerceAtLeast(1) to l }
        }
        viewModelScope.launch {
            _busy.value = "Preparando a animação…"
            val app = getApplication<Application>()
            val order = playOrder(frames.size, a.mode)
            suspend fun grab(f: Int): IntArray? {
                repeat(5) { onGl { it.captureAnimFrame(f, w, h) }?.let { px -> return px }; delay(200) }
                return null
            }
            val msg: String? = try {
                when (fmt) {
                    AnimExport.GIF -> {
                        val tmp = File(app.cacheDir, "anim-export.gif")
                        val gif = NativeEngine.nativeGifCreate()
                        var ok = true
                        try {
                            for (f in frames.indices) {
                                _busy.value = "Analisando cores… ${f + 1}/${frames.size}"
                                val px = grab(f) ?: run { ok = false; null } ?: break
                                withContext(Dispatchers.Default) { NativeEngine.nativeGifSample(gif, px, w, h) }
                            }
                            ok = ok && withContext(Dispatchers.IO) { NativeEngine.nativeGifBegin(gif, tmp.absolutePath, w, h, if (a.mode == PlayMode.Once) -1 else 0) }
                            for ((k, f) in order.withIndex()) {
                                if (!ok) break
                                _busy.value = "Gravando GIF… ${k + 1}/${order.size}"
                                val px = grab(f) ?: run { ok = false; null } ?: break
                                val cs = ((100f * frames[f].hold / a.fps).roundToInt()).coerceAtLeast(2)
                                ok = withContext(Dispatchers.Default) { NativeEngine.nativeGifFrame(gif, px, cs, a.gifDither) }
                            }
                        } finally {
                            ok = withContext(Dispatchers.IO) { NativeEngine.nativeGifEnd(gif) } && ok
                        }
                        if (ok) copyTo(tmp, uri) else "Não foi possível montar o GIF."
                    }
                    AnimExport.MP4 -> {
                        val tmp = File(app.cacheDir, "anim-export.mp4")
                        // Loops repeat until the video lasts at least ~6 s.
                        val passMs = order.sumOf { 1000L * frames[it].hold / a.fps }
                        val passes = if (a.mode == PlayMode.Once) 1 else (6000L / passMs.coerceAtLeast(1) + 1).toInt().coerceIn(1, 50)
                        val ok = withContext(Dispatchers.IO) {
                            runCatching {
                                val enc = com.drouin.pic.rec.VideoEncoder(tmp, w, h, bitrate = 8_000_000)
                                var pts = 0L
                                var last: Bitmap? = null
                                try {
                                    for (p in 0 until passes) for ((k, f) in order.withIndex()) {
                                        _busy.value = "Gravando vídeo… ${p * order.size + k + 1}/${passes * order.size}"
                                        val px = withContext(Dispatchers.Main) { grab(f) } ?: error("captura")
                                        val bmp = Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
                                        enc.addFrame(bmp, pts)
                                        pts += 1_000_000L * frames[f].hold / a.fps
                                        last?.recycle(); last = bmp
                                    }
                                    last?.let { enc.addFrame(it, pts) }  // holds the last frame for its duration
                                } finally {
                                    last?.recycle()
                                    enc.finish()
                                }
                            }.isSuccess
                        }
                        if (!ok) "Não foi possível montar o vídeo neste aparelho."
                        else {
                            val snd = audioFile()
                            if (snd == null || a.audioMuted) copyTo(tmp, uri)
                            else {
                                _busy.value = "Juntando o som…"
                                val withSound = File(app.cacheDir, "anim-export-som.mp4")
                                val err = withContext(Dispatchers.IO) {
                                    AudioMux.addSoundtrack(tmp, snd, a.audioOffsetMs * 1000L, passMs.coerceAtLeast(1) * 1000L, withSound)
                                }
                                if (err == null) { tmp.delete(); copyTo(withSound, uri) }
                                else { withSound.delete(); copyTo(tmp, uri) ?: "Vídeo exportado sem som: ${err.lowercase()}" }
                            }
                        }
                    }
                    AnimExport.PNG -> {
                        val ok = withContext(Dispatchers.IO) {
                            runCatching {
                                app.contentResolver.openOutputStream(uri)!!.use { os ->
                                    java.util.zip.ZipOutputStream(os).use { zip ->
                                        for (f in frames.indices) {
                                            _busy.value = "Salvando quadros… ${f + 1}/${frames.size}"
                                            val px = withContext(Dispatchers.Main) { grab(f) } ?: error("captura")
                                            val bmp = Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
                                            zip.putNextEntry(java.util.zip.ZipEntry("quadro_%03d.png".format(f + 1)))
                                            bmp.compress(Bitmap.CompressFormat.PNG, 100, zip)
                                            zip.closeEntry()
                                            bmp.recycle()
                                        }
                                    }
                                }
                            }.isSuccess
                        }
                        if (ok) null else "Não foi possível salvar os quadros."
                    }
                }
            } catch (t: Throwable) {
                "Não foi possível exportar a animação."
            }
            _busy.value = null
            if (msg == null) showToast("Animação exportada") else showMessage(msg)
        }
    }

    private suspend fun copyTo(tmp: File, uri: Uri): String? = withContext(Dispatchers.IO) {
        val ok = runCatching {
            getApplication<Application>().contentResolver.openOutputStream(uri)!!.use { o -> tmp.inputStream().use { it.copyTo(o) } }
        }.isSuccess
        tmp.delete()
        if (ok) null else "Não foi possível salvar no local escolhido."
    }

    fun attachCanvas(h: CanvasHooks?) {
        hooks = h
        if (h != null) { requestStepFrame(); restartScreenLoop() } else endScreenSegment()
    }

    fun setForeground(on: Boolean) {
        foreground = on
        if (on) restartScreenLoop() else endScreenSegment()
    }

    private fun startRecorder(p: ProjectMeta) {
        val e = _engine.value ?: return
        val st = e.state()
        recorder = ProcessRecorder(store.recDir(p.id), st.canvasWidth, st.canvasHeight)
        refreshRecInfo()
        if ((recorder?.steps ?: 0) == 0) requestStepFrame()
        restartScreenLoop()
    }

    private suspend fun stopRecorder() {
        stepJob?.cancel(); screenJob?.cancel()
        val r = recorder ?: return
        recorder = null
        withContext(recDispatcher) { r.endScreenSegment() }
        _recInfo.value = RecInfo()
    }

    private fun refreshRecInfo() {
        val r = recorder ?: return
        viewModelScope.launch(recDispatcher) {
            _recInfo.value = RecInfo(r.steps, r.hasScreen, r.bytesUsed(), screenJob?.isActive == true)
        }
    }

    /** Runs [block] on the GL thread and returns its result (null if the canvas is gone). */
    private suspend fun <T> onGl(block: (Engine) -> T?): T? {
        val h = hooks ?: return null
        val e = _engine.value ?: return null
        val done = kotlinx.coroutines.CompletableDeferred<T?>()
        h.queue(Runnable { done.complete(runCatching { if (_engine.value === e) block(e) else null }.getOrNull()) })
        return kotlinx.coroutines.withTimeoutOrNull(3000) { done.await() }
    }

    /** One timelapse frame per change, taken shortly after the change settles. */
    private fun requestStepFrame() {
        val r = recorder ?: return
        if (!recordSteps.value) return
        stepJob?.cancel()
        stepJob = viewModelScope.launch {
            delay(150)
            var px: IntArray? = null
            for (attempt in 0 until 10) {  // a stroke in progress: try again a bit later
                px = onGl { it.captureFrame(0, r.stepW, r.stepH) }
                if (px != null) break
                delay(250)
            }
            val frame = px ?: return@launch
            withContext(NonCancellable + recDispatcher) { if (recorder === r) r.addStep(frame, r.stepW, r.stepH) }
            refreshRecInfo()
        }
    }

    private fun restartScreenLoop() {
        screenJob?.cancel()
        val r = recorder ?: return
        if (!recordScreen.value || !foreground || hooks == null) { endScreenSegment(); return }
        screenJob = viewModelScope.launch {
            var last = -1L
            refreshRecInfo()
            while (true) {
                val h = hooks ?: break
                val drawn = h.drawn()
                if (drawn != last) {
                    last = drawn
                    val (sw, sh) = h.size()
                    if (sw > 0 && sh > 0) {
                        val (w, ht) = withContext(recDispatcher) { r.screenFrameSize(sw, sh) }
                        val px = onGl { it.captureFrame(1, w, ht, sw, sh) }
                        if (px != null) withContext(recDispatcher) { if (recorder === r) runCatching { r.addScreenFrame(px, w, ht) } }
                    }
                }
                delay(1000L / ProcessRecorder.SCREEN_FPS)
            }
        }
    }

    private fun endScreenSegment() {
        screenJob?.cancel()
        val r = recorder ?: return
        viewModelScope.launch(NonCancellable + recDispatcher) { r.endScreenSegment() }
        refreshRecInfo()
    }

    fun setRecordSteps(on: Boolean) {
        recordSteps.value = on; prefs.edit().putBoolean("rec_steps", on).apply()
        if (on) requestStepFrame()
    }

    fun setRecordScreen(on: Boolean) {
        recordScreen.value = on; prefs.edit().putBoolean("rec_screen", on).apply()
        if (on) restartScreenLoop() else endScreenSegment()
        refreshRecInfo()
    }

    fun deleteRecordings() {
        val r = recorder ?: return
        screenJob?.cancel()
        viewModelScope.launch {
            withContext(recDispatcher) { r.deleteAll() }
            refreshRecInfo()
            requestStepFrame()
            restartScreenLoop()
            showToast("Gravações apagadas")
        }
    }

    /** kind 0 = timelapse of the steps, 1 = screen recording. */
    fun exportRecording(kind: Int, uri: Uri) {
        val r = recorder ?: return
        val p = _project.value ?: return
        viewModelScope.launch {
            val wasScreen = screenJob?.isActive == true
            screenJob?.cancel()
            _busy.value = if (kind == 0) "Montando o timelapse…" else "Juntando a gravação…"
            val result: String? = withContext(recDispatcher) {
                val tmp = File(getApplication<Application>().cacheDir, "rec-export.mp4")
                tmp.delete()
                val msg = runCatching {
                    if (kind == 0) {
                        if (!r.exportSteps(tmp) { f -> _busy.value = "Montando o timelapse… ${(f * 100).toInt()}%" }) return@runCatching "Não há passos gravados para montar o vídeo."
                        null
                    } else {
                        val (joined, total) = r.exportScreen(tmp)
                        when {
                            joined == 0 -> "Não há gravação de tela para exportar."
                            joined < total -> "Exportado; ${total - joined} trecho(s) gravado(s) em outra configuração ficaram de fora."
                            else -> null
                        }
                    }
                }.getOrElse { "Não foi possível montar o vídeo neste aparelho." }
                if (msg == null || msg.startsWith("Exportado")) {
                    val copied = runCatching {
                        getApplication<Application>().contentResolver.openOutputStream(uri)!!.use { o -> tmp.inputStream().use { it.copyTo(o) } }
                    }.isSuccess
                    tmp.delete()
                    if (!copied) return@withContext "Não foi possível salvar o vídeo no local escolhido."
                }
                tmp.delete()
                msg
            }
            _busy.value = null
            if (result == null) showToast(if (kind == 0) "Timelapse exportado" else "Gravação exportada") else showMessage(result)
            refreshRecInfo()
            if (wasScreen) restartScreenLoop()
        }
    }

    fun recordingFileName(kind: Int): String {
        val base = (_project.value?.name ?: "Drouin Pic").replace(Regex("[^\\p{L}\\p{N} _-]"), "").trim().ifEmpty { "Drouin Pic" }
        return if (kind == 0) "$base - timelapse.mp4" else "$base - gravação da tela.mp4"
    }

    fun saveNow() {
        if (!dirty) return
        pendingSave?.cancel()
        viewModelScope.launch(NonCancellable) { save() }
    }

    private suspend fun save() {
        val e = _engine.value ?: return
        val p = _project.value ?: return
        saveMutex.withLock {
            if (!dirty) return
            dirty = false
            _saveStatus.value = SaveStatus.Saving
            e.retain()  // the engine must outlive this save even if the screen closes
            val ok = try {
                withContext(Dispatchers.IO) {
                    val saved = e.save(store.file(p.id).absolutePath)
                    if (saved) {
                        store.touch(p.id)
                        // Gallery thumbnail: the composite, small.
                        runCatching {
                            val (w, h, px) = e.thumbnail(0, 360)
                            val bmp = Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888)
                            val tmp = File(store.dir, "${p.id}.png.tmp")
                            tmp.outputStream().use { bmp.compress(Bitmap.CompressFormat.PNG, 90, it) }
                            tmp.renameTo(store.thumb(p.id))
                            bmp.recycle()
                        }
                    }
                    saved
                }
            } finally {
                e.release()
            }
            if (!ok) dirty = true
            _saveStatus.value = when {
                !ok -> SaveStatus.Error
                dirty -> SaveStatus.Pending
                else -> SaveStatus.Saved
            }
        }
    }

    override fun onCleared() {
        _engine.value?.release()
        super.onCleared()
    }

    companion object {
        const val MAX_AUDIO_BYTES = 40L * 1024 * 1024  // soundtrack kept inside the project file
        const val PREVIEW_W = 240
        const val LIVE_W = 256
        const val PREVIEW_H = 72
        val INK = 0xFFEFEDE8.toInt()     // stroke colour of brush icons (matches Dp.Text)
        val UNDER = INK                  // what wet/smudge brushes pick up in their icons: same ink, one colour for all
        const val DEFAULT_WIDTH = 3000
        const val DEFAULT_HEIGHT = 3000

        val DEFAULT_PALETTE = listOf(
            0xFF16161A, 0xFF4A4A52, 0xFF9A9AA2, 0xFFF4F1EA,
            0xFFE2483D, 0xFFF08A3C, 0xFFF4C74B, 0xFF6DBE5A,
            0xFF2F9E8F, 0xFF3C7DD9, 0xFF6A4FC9, 0xFFD15C9E,
            0xFF8C5A3C, 0xFFE8C4A0, 0xFF2B3A55, 0xFF1F5C3A,
        ).map { it.toInt() }
    }
}
