package com.drouin.pic.ui

import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import com.drouin.pic.CanvasViewModel
import com.drouin.pic.SaveStatus
import com.drouin.pic.Tool
import com.drouin.pic.canvas.CanvasView
import com.drouin.pic.engine.BrushSettings
import com.drouin.pic.engine.Engine
import com.drouin.pic.engine.Rgb
import com.drouin.pic.engine.ViewAction
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.roundToInt

private enum class Panel { None, Brush, Color, View }

@Composable
fun CanvasScreen(vm: CanvasViewModel, immersive: Boolean, onImmersiveChange: (Boolean) -> Unit) {
    val engine by vm.engine.collectAsState()
    val message by vm.message.collectAsState()
    Box(Modifier.fillMaxSize().background(Dp.Workspace)) {
        val e = engine
        if (e == null) {
            BasicText("Abrindo…", style = Dp.value, modifier = Modifier.align(Alignment.Center))
        } else {
            CanvasHost(vm, e)
            Chrome(vm, immersive, onImmersiveChange)
        }
        message?.let { msg ->
            Box(
                Modifier.align(Alignment.TopCenter).statusBarsPadding().padding(16.dp)
                    .clip(RoundedCornerShape(16.dp)).background(Dp.SurfaceRaised)
                    .pointerInput(Unit) { detectTapGestures { vm.dismissMessage() } }
                    .padding(16.dp),
            ) {
                Column {
                    BasicText(msg, style = Dp.label)
                    Spacer(Modifier.height(6.dp))
                    BasicText("Toque para fechar", style = Dp.small)
                }
            }
        }
    }
}

@Composable
private fun CanvasHost(vm: CanvasViewModel, engine: Engine) {
    val lifecycleOwner = LocalLifecycleOwner.current
    var viewRef by remember { mutableStateOf<CanvasView?>(null) }
    AndroidView(
        modifier = Modifier.fillMaxSize(),
        factory = { ctx ->
            CanvasView(ctx, engine, object : CanvasView.Listener {
                override fun onPrepareStroke(eraserTip: Boolean) = vm.prepareStroke(eraserTip)
                override fun onDocumentChanged() = vm.documentChanged()
                override fun onViewChanged() = vm.refreshState()
                override fun onUndoGesture() = vm.undo()
                override fun onRedoGesture() = vm.redo()
            }).also { viewRef = it }
        },
    )
    DisposableEffect(lifecycleOwner) {
        val obs = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> viewRef?.onResume()
                Lifecycle.Event.ON_PAUSE -> viewRef?.onPause()
                Lifecycle.Event.ON_STOP -> vm.saveNow()
                else -> Unit
            }
        }
        lifecycleOwner.lifecycle.addObserver(obs)
        onDispose { lifecycleOwner.lifecycle.removeObserver(obs) }
    }
    // Undo, redo and fit change the picture without touch input: ask for a frame.
    val frame by vm.frame.collectAsState()
    DisposableEffect(frame) {
        viewRef?.requestRender()
        onDispose { }
    }
}

@Composable
private fun Chrome(vm: CanvasViewModel, immersive: Boolean, onImmersiveChange: (Boolean) -> Unit) {
    val tool by vm.tool.collectAsState()
    val brush by vm.brush.collectAsState()
    val eraser by vm.eraser.collectAsState()
    val state by vm.state.collectAsState()
    val saveStatus by vm.saveStatus.collectAsState()
    var panel by remember { mutableStateOf(Panel.None) }

    Box(Modifier.fillMaxSize()) {
        // Top: zoom/rotation readout (tap = fit canvas to screen) and save status.
        AnimatedVisibility(!immersive, Modifier.align(Alignment.TopCenter), enter = fadeIn(), exit = fadeOut()) {
            Row(
                Modifier.statusBarsPadding().padding(top = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val deg = Math.toDegrees(state.rotationRad.toDouble()).roundToInt()
                val label = "${(state.zoom * 100).roundToInt()}%" +
                    (if (deg != 0) "  ·  $deg°" else "") + (if (state.mirrored) "  ·  espelhado" else "")
                Chip(label, color = if (panel == Panel.View) Dp.Accent else Dp.Text) {
                    panel = if (panel == Panel.View) Panel.None else Panel.View
                }
                Chip(
                    when (saveStatus) {
                        SaveStatus.Saved -> "Salvo"
                        SaveStatus.Pending -> "Alterado"
                        SaveStatus.Saving -> "Salvando…"
                        SaveStatus.Error -> "Erro ao salvar"
                    },
                    color = if (saveStatus == SaveStatus.Error) Dp.Danger else Dp.TextMuted,
                )
            }
        }

        AnimatedVisibility(
            !immersive && panel == Panel.View,
            Modifier.align(Alignment.TopCenter),
            enter = fadeIn() + slideInVertically { -it / 4 },
            exit = fadeOut() + slideOutVertically { -it / 4 },
        ) {
            Column(
                Modifier.statusBarsPadding().padding(top = 52.dp, start = 12.dp, end = 12.dp)
                    .widthIn(max = 360.dp).fillMaxWidth()
                    .clip(RoundedCornerShape(22.dp)).background(Dp.Surface)
                    .border(1.dp, Dp.Hairline, RoundedCornerShape(22.dp))
                    .padding(8.dp),
            ) {
                ActionRow("Ajustar à tela") { vm.viewAction(ViewAction.Fit); panel = Panel.None }
                ActionRow("Tamanho real (100%)") { vm.viewAction(ViewAction.Zoom100); panel = Panel.None }
                ActionRow("Zerar rotação", enabled = state.rotationRad != 0f) { vm.viewAction(ViewAction.ResetRotation) }
                ToggleRow("Espelhar visualização", state.mirrored) { vm.toggleMirror() }
                ToggleRow("Predição do traço", state.prediction) { vm.setPrediction(it) }
                val statsOn by vm.showStats.collectAsState()
                ToggleRow("Mostrar desempenho", statsOn) { vm.setShowStats(it) }
            }
        }

        val showStats by vm.showStats.collectAsState()
        if (showStats) {
            val st by vm.stats.collectAsState()
            Box(
                Modifier.align(Alignment.TopStart).statusBarsPadding().padding(top = 52.dp, start = 10.dp)
                    .clip(RoundedCornerShape(10.dp)).background(Color(0xCC111215)).padding(horizontal = 10.dp, vertical = 6.dp),
            ) {
                BasicText(
                    "${st.fps.roundToInt()} fps\n" +
                        "quadro ${"%.1f".format(st.frameMs)} ms\n" +
                        "pintura ${"%.1f".format(st.paintMs)} ms\n" +
                        "envios ${"%.1f".format(st.uploadsPerFrame)}/quadro\n" +
                        "atraso ${st.latencyMs.roundToInt()} ms",
                    style = Dp.small.copy(color = Color(0xFFB8F5C8)),
                )
            }
        }

        Column(
            Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 12.dp, start = 12.dp, end = 12.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            AnimatedVisibility(
                visible = !immersive && (panel == Panel.Brush || panel == Panel.Color),
                enter = fadeIn() + slideInVertically { it / 3 },
                exit = fadeOut() + slideOutVertically { it / 3 },
            ) {
                Box(
                    Modifier.widthIn(max = 420.dp).fillMaxWidth().padding(bottom = 10.dp)
                        .clip(RoundedCornerShape(22.dp)).background(Dp.Surface)
                        .border(1.dp, Dp.Hairline, RoundedCornerShape(22.dp))
                        .padding(14.dp),
                ) {
                    when (panel) {
                        Panel.Brush -> BrushPanel(
                            title = if (tool == Tool.Eraser) "Borracha" else "Pincel",
                            s = if (tool == Tool.Eraser) eraser else brush,
                            isEraser = tool == Tool.Eraser,
                            onChange = { f -> vm.updateCurrent(f) },
                        )
                        Panel.Color -> ColorPanel(brush) { f -> vm.brush.value = f(vm.brush.value) }
                        Panel.None, Panel.View -> Unit
                    }
                }
            }
            AnimatedVisibility(!immersive, enter = fadeIn() + slideInVertically { it }, exit = fadeOut() + slideOutVertically { it }) {
                Row(
                    Modifier.clip(RoundedCornerShape(28.dp)).background(Dp.Surface)
                        .border(1.dp, Dp.Hairline, RoundedCornerShape(28.dp))
                        .padding(horizontal = 6.dp, vertical = 5.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    ToolButton(Glyph.Undo, { vm.undo() }, enabled = state.canUndo)
                    ToolButton(Glyph.Redo, { vm.redo() }, enabled = state.canRedo)
                    Divider()
                    ToolButton(Glyph.Brush, {
                        if (tool == Tool.Brush) panel = if (panel == Panel.Brush) Panel.None else Panel.Brush
                        vm.tool.value = Tool.Brush
                    }, active = tool == Tool.Brush)
                    ToolButton(Glyph.Eraser, {
                        if (tool == Tool.Eraser) panel = if (panel == Panel.Brush) Panel.None else Panel.Brush
                        vm.tool.value = Tool.Eraser
                    }, active = tool == Tool.Eraser)
                    Divider()
                    ColorButton(Color(brush.color.toArgb()), active = panel == Panel.Color) {
                        panel = if (panel == Panel.Color) Panel.None else Panel.Color
                    }
                    ToolButton(Glyph.Sliders, {
                        panel = if (panel == Panel.Brush) Panel.None else Panel.Brush
                    }, active = panel == Panel.Brush)
                    Divider()
                    ToolButton(Glyph.Hide, { panel = Panel.None; onImmersiveChange(true) })
                }
            }
        }

        // In full-screen mode a single discreet button brings the interface back.
        AnimatedVisibility(immersive, Modifier.align(Alignment.BottomEnd), enter = fadeIn(), exit = fadeOut()) {
            Box(
                Modifier.navigationBarsPadding().padding(14.dp).size(44.dp).clip(CircleShape)
                    .background(Color(0x66232429))
                    .pointerInput(Unit) { detectTapGestures { onImmersiveChange(false) } },
                contentAlignment = Alignment.Center,
            ) { GlyphIcon(Glyph.Show, Dp.TextMuted) }
        }
    }
}

@Composable
private fun Chip(text: String, color: Color = Dp.Text, onClick: (() -> Unit)? = null) {
    var m = Modifier.clip(RoundedCornerShape(12.dp)).background(Dp.Surface)
    if (onClick != null) m = m.pointerInput(Unit) { detectTapGestures { onClick() } }
    Box(m.padding(horizontal = 12.dp, vertical = 6.dp)) { BasicText(text, style = Dp.small.copy(color = color)) }
}

// Size uses a logarithmic scale so 1 px and 500 px are both reachable precisely.
private const val MIN_SIZE = 1f
private const val MAX_SIZE = 500f
private fun sizeToSlider(s: Float) = (ln(s / MIN_SIZE) / ln(MAX_SIZE / MIN_SIZE)).coerceIn(0f, 1f)
private fun sliderToSize(v: Float) = MIN_SIZE * exp(v * ln(MAX_SIZE / MIN_SIZE))
private fun pct(v: Float) = "${(v * 100).roundToInt()}%"

@Composable
private fun BrushPanel(title: String, s: BrushSettings, isEraser: Boolean, onChange: ((BrushSettings) -> BrushSettings) -> Unit) {
    Column(
        Modifier.heightIn(max = 430.dp).verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            BasicText(title, style = Dp.title, modifier = Modifier.weight(1f))
            BasicText("deslize para mais ajustes", style = Dp.small)
        }
        PillSlider("Tamanho", sizeToSlider(s.size), "${s.size.roundToInt()} px", { v -> onChange { it.copy(size = sliderToSize(v)) } })
        PillSlider("Opacidade", s.opacity, pct(s.opacity), { v -> onChange { it.copy(opacity = v.coerceAtLeast(0.01f)) } })
        PillSlider("Fluxo", s.flow, pct(s.flow), { v -> onChange { it.copy(flow = v.coerceAtLeast(0.01f)) } })
        PillSlider("Dureza", s.hardness, pct(s.hardness), { v -> onChange { it.copy(hardness = v) } })
        PillSlider("Estabilização", s.stabilization, pct(s.stabilization), { v -> onChange { it.copy(stabilization = v) } })
        PillSlider("Pressão → tamanho", s.pressureSize, pct(s.pressureSize), { v -> onChange { it.copy(pressureSize = v) } })
        if (!isEraser) {
            PillSlider("Pressão → opacidade", s.pressureOpacity, pct(s.pressureOpacity), { v -> onChange { it.copy(pressureOpacity = v) } })
        }
        PillSlider("Espaçamento", (s.spacing - 0.02f) / 0.98f, pct(s.spacing), { v -> onChange { it.copy(spacing = 0.02f + v * 0.98f) } })
        BasicText("Forma e caneta", style = Dp.small, modifier = Modifier.padding(top = 6.dp, start = 4.dp))
        PillSlider("Redondeza", s.roundness, pct(s.roundness), { v -> onChange { it.copy(roundness = v.coerceAtLeast(0.05f)) } })
        PillSlider("Ângulo", s.angle / 180f, "${s.angle.roundToInt()}°", { v -> onChange { it.copy(angle = v * 180f) } })
        PillSlider("Inclinação → forma", s.tiltRoundness, pct(s.tiltRoundness), { v -> onChange { it.copy(tiltRoundness = v) } })
        PillSlider(
            "Velocidade → tamanho", (s.velocitySize + 1f) / 2f,
            when {
                s.velocitySize > 0.02f -> "afina ${pct(s.velocitySize)}"
                s.velocitySize < -0.02f -> "engrossa ${pct(-s.velocitySize)}"
                else -> "desligado"
            },
            { v -> onChange { it.copy(velocitySize = (v * 2f - 1f).let { x -> if (kotlin.math.abs(x) < 0.04f) 0f else x }) } },
        )
    }
}

@Composable
private fun ColorPanel(s: BrushSettings, onChange: ((BrushSettings) -> BrushSettings) -> Unit) {
    val rgb = s.color
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(36.dp).clip(RoundedCornerShape(10.dp)).background(Color(rgb.toArgb())).border(1.dp, Dp.Hairline, RoundedCornerShape(10.dp)))
            Spacer(Modifier.size(12.dp))
            Column(Modifier.weight(1f)) {
                BasicText("Cor", style = Dp.title)
                BasicText(
                    "${rgb.hex()}   RGB ${(rgb.r * 255).roundToInt()}, ${(rgb.g * 255).roundToInt()}, ${(rgb.b * 255).roundToInt()}", style = Dp.small,
                )
            }
        }
        val hues = (0..6).map { Color(Rgb.fromHsv(it * 60f, 1f, 1f).toArgb()) }
        PillSlider("Matiz", s.hue / 360f, "${s.hue.roundToInt()}°", { v -> onChange { it.copy(hue = v * 360f) } },
            track = Brush.horizontalGradient(hues))
        PillSlider("Saturação", s.saturation, pct(s.saturation), { v -> onChange { it.copy(saturation = v) } },
            track = Brush.horizontalGradient(listOf(Color(Rgb.fromHsv(s.hue, 0f, s.value).toArgb()), Color(Rgb.fromHsv(s.hue, 1f, s.value).toArgb()))))
        PillSlider("Brilho", s.value, pct(s.value), { v -> onChange { it.copy(value = v) } },
            track = Brush.horizontalGradient(listOf(Color.Black, Color(Rgb.fromHsv(s.hue, s.saturation, 1f).toArgb()))))
    }
}
