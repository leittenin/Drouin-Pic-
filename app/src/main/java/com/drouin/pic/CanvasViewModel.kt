package com.drouin.pic

import android.app.Application
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.drouin.pic.engine.BrushSettings
import com.drouin.pic.engine.Engine
import com.drouin.pic.engine.EngineState
import com.drouin.pic.engine.EngineStats
import com.drouin.pic.engine.ViewAction
import kotlinx.coroutines.isActive
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import java.io.File

enum class Tool { Brush, Eraser }

enum class SaveStatus { Saved, Pending, Saving, Error }

/**
 * Holds the engine for the life of the screen and owns autosave.
 *
 * The project lives in one file, filesDir/projects/atual.dpic. Every change marks the
 * document dirty and schedules a save 3 s later; leaving the app saves immediately.
 * The native writer goes through a temp file + rename, so an interrupted save never
 * damages the previous version. (A gallery with multiple projects is a later stage.)
 */
class CanvasViewModel(app: Application) : AndroidViewModel(app) {

    private val projectDir = File(app.filesDir, "projects").apply { mkdirs() }
    private val projectFile = File(projectDir, "atual.dpic")

    private val _engine = MutableStateFlow<Engine?>(null)
    val engine: StateFlow<Engine?> = _engine

    private val _message = MutableStateFlow<String?>(null)
    val message: StateFlow<String?> = _message

    val tool = MutableStateFlow(Tool.Brush)
    val brush = MutableStateFlow(BrushSettings())
    val eraser = MutableStateFlow(BrushSettings(size = 40f, hardness = 0.6f, pressureSize = 0.5f))

    private val _state = MutableStateFlow(EngineState())
    val state: StateFlow<EngineState> = _state

    /** Bumped whenever the picture changes outside of touch input (undo, redo, fit). */
    private val _frame = MutableStateFlow(0)
    val frame: StateFlow<Int> = _frame

    private val prefs = app.getSharedPreferences("drouin_pic", android.content.Context.MODE_PRIVATE)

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

    init {
        viewModelScope.launch {
            val e = withContext(Dispatchers.IO) { openOrCreate() }
            e.setPrediction(prefs.getBoolean("prediction", true))
            _engine.value = e
            refreshState()
            if (showStats.value) startStats()
        }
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

    fun dismissMessage() { _message.value = null }

    fun currentSettings(): BrushSettings = if (tool.value == Tool.Eraser) eraser.value else brush.value

    fun updateCurrent(f: (BrushSettings) -> BrushSettings) {
        if (tool.value == Tool.Eraser) eraser.value = f(eraser.value) else brush.value = f(brush.value)
    }

    /** Pushes the right settings into the engine just before a stroke begins. */
    fun prepareStroke(eraserTip: Boolean) {
        val e = _engine.value ?: return
        val useEraser = eraserTip || tool.value == Tool.Eraser
        val settings = if (useEraser) eraser.value else brush.value
        // The eraser keeps its own size/softness; the colour is irrelevant to it.
        e.setBrush(settings.copy(hue = brush.value.hue, saturation = brush.value.saturation, value = brush.value.value), useEraser)
    }

    fun undo() { _engine.value?.let { if (it.undo()) { _frame.value++; documentChanged() } } }
    fun redo() { _engine.value?.let { if (it.redo()) { _frame.value++; documentChanged() } } }
    fun viewAction(a: ViewAction) { _engine.value?.viewAction(a); _frame.value++; refreshState() }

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

    fun refreshState() { _engine.value?.let { _state.value = it.state() } }

    fun documentChanged() {
        refreshState()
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
        // First stage: one canvas size. New-canvas presets and a gallery come next.
        const val DEFAULT_WIDTH = 3000
        const val DEFAULT_HEIGHT = 3000
    }
}
