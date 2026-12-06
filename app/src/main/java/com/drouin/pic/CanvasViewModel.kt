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
import com.drouin.pic.engine.ViewAction
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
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
import kotlin.math.min

enum class Tool { Brush, Eraser, Select, Transform, Liquify }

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

    private val projectDir = File(app.filesDir, "projects").apply { mkdirs() }
    private val projectFile = File(projectDir, "atual.dpic")
    private val prefs = app.getSharedPreferences("drouin_pic", Context.MODE_PRIVATE)

    private val _engine = MutableStateFlow<Engine?>(null)
    val engine: StateFlow<Engine?> = _engine

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message

    // ---- tools & brushes
    val library = BrushLibrary(File(app.filesDir, "brushes.json"))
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
        viewModelScope.launch {
            val e = withContext(Dispatchers.IO) { openOrCreate() }
            e.setPrediction(prefs.getBoolean("prediction", true))
            _engine.value = e
            refreshAll()
            if (showStats.value) startStats()
        }
        renderLibraryPreviews()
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

    private fun openOrCreate(): Engine {
        if (projectFile.exists()) {
            Engine.load(projectFile.absolutePath)?.let { return it }
            // Keep the unreadable file instead of overwriting it.
            val keep = File(projectDir, "atual-ilegivel-${System.currentTimeMillis()}.dpic")
            projectFile.renameTo(keep)
            _message.value = "Não foi possível abrir o último desenho. O arquivo foi preservado e uma tela nova foi criada."
        }
        return Engine.create(DEFAULT_WIDTH, DEFAULT_HEIGHT)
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
        if (brushPresetId.value == id) applyPreset(library.builtIn.first { it.id == "nanquim" })
        _libraryVersion.value++
        renderLibraryPreviews()
    }

    /** Pushes the right settings into the engine just before a stroke begins. */
    fun prepareStroke(eraserTip: Boolean) {
        val e = _engine.value ?: return
        val useEraser = eraserTip || tool.value == Tool.Eraser
        val settings = if (useEraser) eraser.value else brush.value
        val c = color.value.rgb
        e.setBrush(settings, c, useEraser)
        if (!useEraser) rememberColor(c.toArgb())
    }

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
        documentChanged()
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
    fun mergeDown(id: Int) { _engine.value?.mergeDown(id); afterEdit() }
    fun clearLayer(id: Int) { _engine.value?.clearLayer(id); afterEdit() }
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
                    e.importImage(px, w, h, (st.canvasWidth - w) / 2, (st.canvasHeight - h) / 2, "Imagem")
                }
            }
            result.onSuccess { id -> if (id == 0) showMessage("Não foi possível importar: limite de camadas atingido.") }
                .onFailure { showMessage("Não foi possível importar a imagem (${it.message}).") }
            afterEdit()
        }
    }

    private fun refreshThumbnails() {
        val e = _engine.value ?: return
        thumbJob?.cancel()
        thumbJob = viewModelScope.launch {
            delay(120)  // coalesce bursts of edits
            val ids = _layers.value.map { it.id }
            val map = withContext(Dispatchers.Default) {
                ids.associateWith { id ->
                    val (w, h, px) = e.thumbnail(id, 96)
                    Bitmap.createBitmap(px, w, h, Bitmap.Config.ARGB_8888).asImageBitmap()
                }
            }
            _thumbs.value = map
        }
    }

    // ------------------------------------------------------------------ history & view

    fun undo() {
        _engine.value?.let {
            val label = it.historyLabels().first
            val wasSession = _state.value.transforming || _state.value.liquifying
            if (it.undo()) {
                if (tool.value == Tool.Transform || tool.value == Tool.Liquify) tool.value = Tool.Brush
                afterEdit()
                showToast(if (wasSession) "Cancelado" else "Desfeito: ${label.ifEmpty { "ação" }}")
            }
        }
    }
    fun redo() {
        _engine.value?.let {
            val label = it.historyLabels().second
            if (it.redo()) { afterEdit(); showToast("Refeito: ${label.ifEmpty { "ação" }}") }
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
        if (layersPanelOpen) refreshThumbnails()
    }

    private fun afterEdit(changedPixels: Boolean = true) {
        refreshAll()
        _frame.value++
        markDirty()
        if (!changedPixels) return
    }

    /** Called after a stroke ends. */
    fun documentChanged() {
        refreshAll()
        markDirty()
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
    fun saveNow() {
        if (!dirty) return
        pendingSave?.cancel()
        viewModelScope.launch(NonCancellable) { save() }
    }

    private suspend fun save() {
        val e = _engine.value ?: return
        saveMutex.withLock {
            if (!dirty) return
            dirty = false
            _saveStatus.value = SaveStatus.Saving
            e.retain()  // the engine must outlive this save even if the screen closes
            val ok = try {
                withContext(Dispatchers.IO) { e.save(projectFile.absolutePath) }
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
        // First stages: one canvas size. New-canvas presets and a gallery come next.
        const val PREVIEW_W = 240
        const val LIVE_W = 256
        const val PREVIEW_H = 72
        val INK = 0xFFEFEDE8.toInt()     // stroke colour of brush icons (matches Dp.Text)
        val UNDER = 0xFFFF6B3D.toInt()   // base colour wet brushes mix into (brasa)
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
