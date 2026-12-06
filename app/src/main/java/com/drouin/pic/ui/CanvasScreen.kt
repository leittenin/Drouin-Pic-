package com.drouin.pic.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.rememberScrollState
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
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import com.drouin.pic.CanvasViewModel
import com.drouin.pic.SaveStatus
import com.drouin.pic.SelectShape
import com.drouin.pic.Tool
import com.drouin.pic.TransformMode
import com.drouin.pic.engine.LiquifyMode
import com.drouin.pic.canvas.CanvasView
import com.drouin.pic.canvas.PrimaryAction
import com.drouin.pic.engine.Engine
import com.drouin.pic.engine.SelectMode
import com.drouin.pic.engine.ViewAction
import kotlinx.coroutines.delay
import kotlin.math.roundToInt

private enum class Panel { None, Brush, Color, Layers, View }

@Composable
fun CanvasScreen(vm: CanvasViewModel, immersive: Boolean, onImmersiveChange: (Boolean) -> Unit) {
    val engine by vm.engine.collectAsState()
    val message by vm.message.collectAsState()
    var selectionPreview by remember { mutableStateOf<FloatArray?>(null) }
    Box(Modifier.fillMaxSize().background(Dp.Workspace)) {
        val e = engine
        if (e == null) {
            BasicText("Abrindo…", style = Dp.value, modifier = Modifier.align(Alignment.Center))
        } else {
            CanvasHost(vm, e) { selectionPreview = it }
            SelectionPreview(selectionPreview)
            TransformOverlay(vm)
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
            LaunchedEffect(msg) { delay(6000); vm.dismissMessage() }
        }
    }
}

@Composable
private fun CanvasHost(vm: CanvasViewModel, engine: Engine, onPreview: (FloatArray?) -> Unit) {
    val lifecycleOwner = LocalLifecycleOwner.current
    var viewRef by remember { mutableStateOf<CanvasView?>(null) }
    AndroidView(
        modifier = Modifier.fillMaxSize(),
        factory = { ctx ->
            CanvasView(ctx, engine, object : CanvasView.Listener {
                override fun primaryAction(): PrimaryAction = when {
                    vm.picking.value -> PrimaryAction.Pick
                    vm.tool.value == Tool.Select -> when (vm.selectShape.value) {
                        SelectShape.Rect -> PrimaryAction.SelectRect
                        SelectShape.Ellipse -> PrimaryAction.SelectEllipse
                        SelectShape.Lasso -> PrimaryAction.SelectLasso
                    }
                    vm.tool.value == Tool.Transform -> PrimaryAction.MoveContent
                    vm.tool.value == Tool.Liquify -> PrimaryAction.Liquify
                    else -> PrimaryAction.Draw
                }
                override fun onPrepareStroke(eraserTip: Boolean) = vm.prepareStroke(eraserTip)
                override fun onDocumentChanged() = vm.documentChanged()
                override fun onViewChanged() { vm.refreshState(); vm.refreshTransformBox() }
                override fun onUndoGesture() = vm.undo()
                override fun onRedoGesture() = vm.redo()
                override fun onSelectionPreview(points: FloatArray?) = onPreview(points)
                override fun onSelectionDone(points: FloatArray) = vm.commitSelection(points)
                override fun onTransformGesture(fx: Float, fy: Float, tx: Float, ty: Float, scale: Float, dRot: Float) =
                    vm.transformGesture(fx, fy, tx, ty, scale, dRot)
                override fun onPick(x: Float, y: Float) = vm.pickAt(x, y)
                override fun transformHandles(): FloatArray? =
                    if (vm.tool.value == Tool.Transform && vm.transformMode.value != TransformMode.Uniform) vm.transformBox.value else null
                override fun onTransformCorner(corner: Int, x: Float, y: Float) = vm.transformCorner(corner, x, y)
                override fun onLiquifyDab(x: Float, y: Float, dx: Float, dy: Float) = vm.liquifyDab(x, y, dx, dy)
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
    // Edits made outside touch input (undo, layers, panels...) need a new frame.
    val frame by vm.frame.collectAsState()
    DisposableEffect(frame) {
        viewRef?.requestRender()
        onDispose { }
    }
    // Animate the selection outline ("marching ants") while a selection exists.
    val state by vm.state.collectAsState()
    if (state.hasSelection) {
        LaunchedEffect(Unit) {
            while (true) { viewRef?.requestRender(); delay(120) }
        }
    }
}

/** Shape being drawn with the selection tool (before it is committed). */
@Composable
private fun SelectionPreview(points: FloatArray?) {
    if (points == null || points.size < 4) return
    Canvas(Modifier.fillMaxSize()) {
        val path = Path().apply {
            moveTo(points[0], points[1])
            var i = 2
            while (i + 1 < points.size) { lineTo(points[i], points[i + 1]); i += 2 }
            close()
        }
        drawPath(path, Color.Black, style = Stroke(1.5.dp.toPx()))
        drawPath(path, Color.White, style = Stroke(1.5.dp.toPx(), pathEffect = PathEffect.dashPathEffect(floatArrayOf(6.dp.toPx(), 6.dp.toPx()))))
    }
}

/** Box around the content being transformed. */
@Composable
private fun TransformOverlay(vm: CanvasViewModel) {
    val box by vm.transformBox.collectAsState()
    val mode by vm.transformMode.collectAsState()
    val b = box ?: return
    val handle = if (mode == TransformMode.Uniform) 6 else 11
    Canvas(Modifier.fillMaxSize()) {
        val path = Path().apply { moveTo(b[0], b[1]); lineTo(b[2], b[3]); lineTo(b[4], b[5]); lineTo(b[6], b[7]); close() }
        drawPath(path, Color.Black.copy(alpha = 0.5f), style = Stroke(3.dp.toPx()))
        drawPath(path, Dp.Accent, style = Stroke(1.5.dp.toPx()))
        for (i in 0 until 4) {
            val c = Offset(b[i * 2], b[i * 2 + 1])
            drawCircle(Color.White, handle.dp.toPx(), c)
            drawCircle(Dp.Accent, handle.dp.toPx(), c, style = Stroke(2.dp.toPx()))
        }
    }
}

@Composable
private fun Chrome(vm: CanvasViewModel, immersive: Boolean, onImmersiveChange: (Boolean) -> Unit) {
    val tool by vm.tool.collectAsState()
    val color by vm.color.collectAsState()
    val state by vm.state.collectAsState()
    val saveStatus by vm.saveStatus.collectAsState()
    val picking by vm.picking.collectAsState()
    var panel by remember { mutableStateOf(Panel.None) }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.GetContent()) { uri ->
        if (uri != null) vm.importImage(uri)
    }
    LaunchedEffect(panel) { vm.layersPanelOpen = panel == Panel.Layers }
    LaunchedEffect(picking) { if (picking) panel = Panel.None }

    Box(Modifier.fillMaxSize()) {
        // ---- top: zoom readout (opens view menu), save status, mask indicator
        AnimatedVisibility(!immersive, Modifier.align(Alignment.TopCenter), enter = fadeIn(), exit = fadeOut()) {
            Row(
                Modifier.statusBarsPadding().padding(top = 10.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.spacedBy(8.dp),
            ) {
                val deg = Math.toDegrees(state.rotationRad.toDouble()).roundToInt()
                val label = "${(state.zoom * 100).roundToInt()}%" +
                    (if (deg != 0) "  ·  $deg°" else "") + (if (state.mirrored) "  ·  espelhado" else "")
                TopChip(label, color = if (panel == Panel.View) Dp.Accent else Dp.Text) {
                    panel = if (panel == Panel.View) Panel.None else Panel.View
                }
                if (state.paintingMask) TopChip("Pintando na máscara", color = Dp.Accent) { vm.setPaintMask(false) }
                TopChip(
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
                ActionRow("Tela cheia") { panel = Panel.None; onImmersiveChange(true) }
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

        // ---- bottom: contextual bar + panel + toolbar
        Column(
            Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(bottom = 12.dp, start = 12.dp, end = 12.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            if (!immersive && picking) {
                ContextBar {
                    GlyphIcon(Glyph.Picker, Dp.Accent)
                    Spacer(Modifier.width(10.dp))
                    BasicText("Toque na tela para pegar a cor", style = Dp.label, modifier = Modifier.weight(1f))
                    SmallButton("Cancelar", Modifier.width(100.dp)) { vm.picking.value = false }
                }
            }
            AnimatedVisibility(
                visible = !immersive && panel in setOf(Panel.Brush, Panel.Color, Panel.Layers),
                enter = fadeIn() + slideInVertically { it / 3 },
                exit = fadeOut() + slideOutVertically { it / 3 },
            ) {
                Box(
                    Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp)
                        .clip(RoundedCornerShape(22.dp)).background(Dp.Surface)
                        .border(1.dp, Dp.Hairline, RoundedCornerShape(22.dp))
                        .padding(14.dp),
                ) {
                    when (panel) {
                        Panel.Brush -> BrushPanel(vm)
                        Panel.Color -> ColorPanel(vm) { vm.startPicking() }
                        Panel.Layers -> LayersPanel(vm) { importLauncher.launch("image/*") }
                        else -> Unit
                    }
                }
            }
            if (!immersive && tool == Tool.Select && panel == Panel.None && !picking) SelectionBar(vm)
            if (!immersive && tool == Tool.Transform && state.transforming) TransformBar(vm)
            if (!immersive && tool == Tool.Liquify && state.liquifying) LiquifyBar(vm)
            AnimatedVisibility(!immersive, enter = fadeIn() + slideInVertically { it }, exit = fadeOut() + slideOutVertically { it }) {
                Row(
                    Modifier.clip(RoundedCornerShape(28.dp)).background(Dp.Surface)
                        .border(1.dp, Dp.Hairline, RoundedCornerShape(28.dp))
                        .padding(horizontal = 4.dp, vertical = 4.dp),
                    verticalAlignment = Alignment.CenterVertically,
                ) {
                    ToolButton(Glyph.Undo, { vm.undo() }, enabled = state.canUndo || state.transforming || state.liquifying)
                    ToolButton(Glyph.Redo, { vm.redo() }, enabled = state.canRedo)
                    Divider()
                    ToolButton(Glyph.Brush, {
                        if (tool == Tool.Brush) panel = if (panel == Panel.Brush) Panel.None else Panel.Brush
                        else { vm.setTool(Tool.Brush); if (panel != Panel.None) panel = Panel.Brush }
                    }, active = tool == Tool.Brush)
                    ToolButton(Glyph.Eraser, {
                        if (tool == Tool.Eraser) panel = if (panel == Panel.Brush) Panel.None else Panel.Brush
                        else { vm.setTool(Tool.Eraser); if (panel != Panel.None) panel = Panel.Brush }
                    }, active = tool == Tool.Eraser)
                    ToolButton(Glyph.Select, { vm.setTool(Tool.Select); panel = Panel.None }, active = tool == Tool.Select)
                    ToolButton(Glyph.Transform, { vm.setTool(Tool.Transform); panel = Panel.None }, active = tool == Tool.Transform || tool == Tool.Liquify)
                    Divider()
                    ToolButton(Glyph.Layers, { panel = if (panel == Panel.Layers) Panel.None else Panel.Layers }, active = panel == Panel.Layers)
                    ColorButton(Color(color.rgb.toArgb()), active = panel == Panel.Color) {
                        panel = if (panel == Panel.Color) Panel.None else Panel.Color
                    }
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
private fun ContextBar(content: @Composable androidx.compose.foundation.layout.RowScope.() -> Unit) {
    Row(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp)
            .clip(RoundedCornerShape(20.dp)).background(Dp.Surface)
            .border(1.dp, Dp.Hairline, RoundedCornerShape(20.dp))
            .padding(horizontal = 12.dp, vertical = 8.dp),
        verticalAlignment = Alignment.CenterVertically,
        content = content,
    )
}

@Composable
private fun SelectionBar(vm: CanvasViewModel) {
    val shape by vm.selectShape.collectAsState()
    val mode by vm.selectMode.collectAsState()
    val state by vm.state.collectAsState()
    Column(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp)
            .clip(RoundedCornerShape(20.dp)).background(Dp.Surface)
            .border(1.dp, Dp.Hairline, RoundedCornerShape(20.dp))
            .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Segmented(SelectShape.entries.map { it.label }, shape.ordinal, { vm.selectShape.value = SelectShape.entries[it] }, Modifier.fillMaxWidth())
        Segmented(SelectMode.entries.map { it.label }, mode.ordinal, { vm.selectMode.value = SelectMode.entries[it] }, Modifier.fillMaxWidth())
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Tudo", Modifier.weight(1f)) { vm.selectAll() }
            SmallButton("Inverter", Modifier.weight(1f), enabled = state.hasSelection) { vm.invertSelection() }
            SmallButton("Limpar", Modifier.weight(1f), enabled = state.hasSelection) { vm.clearSelection() }
        }
    }
}

@Composable
private fun TransformBar(vm: CanvasViewModel) {
    val mode by vm.transformMode.collectAsState()
    Column(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp)
            .clip(RoundedCornerShape(20.dp)).background(Dp.Surface)
            .border(1.dp, Dp.Hairline, RoundedCornerShape(20.dp))
            .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Segmented(TransformMode.entries.map { it.label }, mode.ordinal, { vm.transformMode.value = TransformMode.entries[it] }, Modifier.fillMaxWidth())
        BasicText(
            when (mode) {
                TransformMode.Uniform -> "Arraste para mover; com dois dedos, escale e gire."
                TransformMode.Free -> "Arraste um canto para esticar; o canto oposto fica parado."
                TransformMode.Distort -> "Arraste cada canto livremente para criar perspectiva."
            },
            style = Dp.small, modifier = Modifier.padding(start = 4.dp),
        )
        Row(verticalAlignment = Alignment.CenterVertically) {
            IconAction(Glyph.FlipH, "Espelhar") { vm.transformFlipH() }
            IconAction(Glyph.FlipV, "Virar") { vm.transformFlipV() }
            IconAction(Glyph.Undo, "Redefinir") { vm.transformReset() }
            IconAction(Glyph.Swirl, "Liquify") { vm.setTool(Tool.Liquify) }
            Spacer(Modifier.weight(1f))
            SmallButton("Cancelar", Modifier.width(84.dp)) { vm.transformCancel() }
            Spacer(Modifier.width(6.dp))
            SmallButton("Aplicar", Modifier.width(84.dp), accent = true) { vm.transformApply() }
        }
    }
}

@Composable
private fun LiquifyBar(vm: CanvasViewModel) {
    val mode by vm.liquifyMode.collectAsState()
    val size by vm.liquifySize.collectAsState()
    val strength by vm.liquifyStrength.collectAsState()
    Column(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp)
            .clip(RoundedCornerShape(20.dp)).background(Dp.Surface)
            .border(1.dp, Dp.Hairline, RoundedCornerShape(20.dp))
            .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            LiquifyMode.entries.forEach { m -> Chip(m.label, selected = m == mode) { vm.liquifyMode.value = m } }
        }
        PillSlider("Tamanho", (size - 20f) / 580f, "${size.roundToInt()} px", { vm.liquifySize.value = 20f + it * 580f })
        PillSlider("Força", strength, pct(strength), { vm.liquifyStrength.value = it.coerceAtLeast(0.05f) })
        Row(verticalAlignment = Alignment.CenterVertically) {
            GlyphIcon(Glyph.Swirl, Dp.Accent)
            Spacer(Modifier.width(8.dp))
            BasicText("Liquify", style = Dp.label, modifier = Modifier.weight(1f))
            SmallButton("Cancelar", Modifier.width(84.dp)) { vm.liquifyCancel() }
            Spacer(Modifier.width(6.dp))
            SmallButton("Aplicar", Modifier.width(84.dp), accent = true) { vm.liquifyApply() }
        }
    }
}

@Composable
private fun TopChip(text: String, color: Color = Dp.Text, onClick: (() -> Unit)? = null) {
    var m = Modifier.clip(RoundedCornerShape(12.dp)).background(Dp.Surface)
    if (onClick != null) m = m.pointerInput(onClick) { detectTapGestures { onClick() } }
    Box(m.padding(horizontal = 12.dp, vertical = 6.dp)) { BasicText(text, style = Dp.small.copy(color = color)) }
}
