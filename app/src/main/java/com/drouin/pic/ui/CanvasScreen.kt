@file:OptIn(androidx.compose.foundation.layout.ExperimentalLayoutApi::class)

package com.drouin.pic.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.animation.expandVertically
import androidx.compose.animation.shrinkVertically
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.verticalScroll
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectHorizontalDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.gestures.detectVerticalDragGestures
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
import androidx.compose.ui.layout.positionInRoot
import androidx.compose.ui.layout.onGloballyPositioned
import androidx.compose.animation.togetherWith
import androidx.compose.foundation.gestures.scrollBy
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.ui.input.pointer.PointerEventPass
import androidx.compose.ui.layout.onSizeChanged
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.zIndex
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.PathEffect
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.platform.LocalLifecycleOwner
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import com.drouin.pic.CanvasViewModel
import com.drouin.pic.SaveStatus
import com.drouin.pic.SelectShape
import com.drouin.pic.Tool
import com.drouin.pic.TransformMode
import com.drouin.pic.ShapeKind
import com.drouin.pic.TextFont
import com.drouin.pic.ExportFormat
import com.drouin.pic.engine.SymmetryMode
import com.drouin.pic.engine.LiquifyMode
import com.drouin.pic.canvas.CanvasView
import com.drouin.pic.canvas.PrimaryAction
import com.drouin.pic.engine.Engine
import com.drouin.pic.engine.SelectMode
import com.drouin.pic.engine.ViewAction
import kotlinx.coroutines.delay
import kotlin.math.roundToInt

private enum class Panel { None, Brush, Color, Layers, View, Tools, Symmetry, Text, Export, Record, AnimSettings, AnimFrame, Perspective, Comic }

@Composable
fun CanvasScreen(vm: CanvasViewModel, immersive: Boolean, onImmersiveChange: (Boolean) -> Unit) {
    val engine by vm.engine.collectAsState()
    val message by vm.message.collectAsState()
    var selectionPreview by remember { mutableStateOf<FloatArray?>(null) }
    var shapePreview by remember { mutableStateOf<Pair<FloatArray, Boolean>?>(null) }
    Box(Modifier.fillMaxSize().background(Dp.Workspace)) {
        val e = engine
        if (e == null) {
            Logo(Modifier.align(Alignment.Center))
        } else {
            CanvasHost(vm, e, { shapePreview = it }) { selectionPreview = it }
            SelectionPreview(selectionPreview)
            ShapePreview(shapePreview)
            GuideHandles(vm)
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
private fun CanvasHost(vm: CanvasViewModel, engine: Engine, onShape: (Pair<FloatArray, Boolean>?) -> Unit, onPreview: (FloatArray?) -> Unit) {
    val lifecycleOwner = LocalLifecycleOwner.current
    var viewRef by remember { mutableStateOf<CanvasView?>(null) }
    AndroidView(
        modifier = Modifier.fillMaxSize(),
        factory = { ctx ->
            CanvasView(ctx, engine, object : CanvasView.Listener {
                override fun primaryAction(): PrimaryAction = when {
                    vm.picking.value -> PrimaryAction.Pick
                    vm.guideEdit.value != CanvasViewModel.GuideEdit.None -> PrimaryAction.EditGuides
                    vm.tool.value == Tool.Select -> when (vm.selectShape.value) {
                        SelectShape.Rect -> PrimaryAction.SelectRect
                        SelectShape.Ellipse -> PrimaryAction.SelectEllipse
                        SelectShape.Lasso -> PrimaryAction.SelectLasso
                    }
                    vm.tool.value == Tool.Transform -> PrimaryAction.MoveContent
                    vm.tool.value == Tool.Liquify -> PrimaryAction.Liquify
                    vm.tool.value == Tool.Fill -> PrimaryAction.Fill
                    vm.tool.value == Tool.Shape -> when (vm.shapeKind.value) {
                        ShapeKind.Line -> PrimaryAction.ShapeLine
                        ShapeKind.Rect -> PrimaryAction.ShapeRect
                        ShapeKind.Ellipse -> PrimaryAction.ShapeEllipse
                    }
                    else -> PrimaryAction.Draw
                }
                override fun onPrepareStroke(eraserTip: Boolean) = vm.prepareStroke(eraserTip)
                override fun onDocumentChanged() = vm.documentChanged()
                override fun onViewChanged() { vm.refreshState(); vm.refreshTransformBox(); vm.refreshGuides() }
                override fun assistTargets(): FloatArray? = vm.assistTargets()
                override fun guideHandles(): FloatArray? = vm.guideHandles()
                override fun onGuideDown(x: Float, y: Float, handle: Int) = vm.onGuideDown(x, y, handle)
                override fun onGuideDrag(handle: Int, x: Float, y: Float) = vm.onGuideDrag(handle, x, y)
                override fun onGuideUp(x: Float, y: Float, moved: Boolean, handle: Int) = vm.onGuideUp(x, y, moved, handle)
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
                override fun onFill(x: Float, y: Float) { vm.fillAt(x, y); viewRef?.requestRender() }
                override fun onShapePreview(points: FloatArray?, closed: Boolean) = onShape(points?.let { it to closed })
                override fun onShapeDone(points: FloatArray, closed: Boolean, uptime: Long) { vm.drawShape(points, closed, uptime); viewRef?.requestRender() }
                override fun quickShapeMode(): Int = vm.quickShapeMode.value
                override fun onQuickShape(shape: com.drouin.pic.canvas.QuickShape, uptime: Long, replace: Boolean) {
                    vm.quickShape(shape, uptime, replace); viewRef?.requestRender()
                }
            }).also { v ->
                viewRef = v
                vm.attachCanvas(CanvasViewModel.CanvasHooks(
                    queue = { r -> v.queueEvent(r) },
                    drawn = { v.drawnFrames },
                    size = { v.width to v.height },
                ))
            }
        },
    )
    DisposableEffect(Unit) { onDispose { vm.attachCanvas(null) } }
    DisposableEffect(lifecycleOwner) {
        val obs = LifecycleEventObserver { _, event ->
            when (event) {
                Lifecycle.Event.ON_RESUME -> { viewRef?.onResume(); vm.setForeground(true) }
                Lifecycle.Event.ON_PAUSE -> { vm.setForeground(false); viewRef?.onPause() }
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

/** Line/rectangle/ellipse being dragged with the shape tool. */
@Composable
private fun ShapePreview(shape: Pair<FloatArray, Boolean>?) {
    val (pts, closed) = shape ?: return
    if (pts.size < 4) return
    Canvas(Modifier.fillMaxSize()) {
        val path = Path().apply {
            moveTo(pts[0], pts[1])
            var i = 2
            while (i + 1 < pts.size) { lineTo(pts[i], pts[i + 1]); i += 2 }
            if (closed) close()
        }
        drawPath(path, Color.Black.copy(alpha = 0.5f), style = Stroke(3.dp.toPx()))
        drawPath(path, Dp.Accent, style = Stroke(1.5.dp.toPx()))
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
    var guideCompact by remember { mutableStateOf(false) }
    var guidePanelTop by remember { mutableStateOf(0f) }
    // Perspective points / comic panels are editable on the canvas while their panel is open.
    LaunchedEffect(panel) {
        vm.setGuideEdit(when (panel) {
            Panel.Perspective -> CanvasViewModel.GuideEdit.Perspective
            Panel.Comic -> CanvasViewModel.GuideEdit.Panels
            else -> CanvasViewModel.GuideEdit.None
        })
    }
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
                val recScreen by vm.recordScreen.collectAsState()
                if (recScreen) TopChip("● Gravando tela", color = Dp.Danger) { panel = Panel.Record }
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
                    .heightIn(max = 560.dp)
                    .glass(RoundedCornerShape(Dp.R.lg))
                    .verticalScroll(rememberScrollState())
                    .padding(8.dp),
            ) {
                MenuGroup("Visualização", first = true)
                ActionRow("Ajustar à tela") { vm.viewAction(ViewAction.Fit); panel = Panel.None }
                ActionRow("Tamanho real (100%)") { vm.viewAction(ViewAction.Zoom100); panel = Panel.None }
                ActionRow("Zerar rotação", enabled = state.rotationRad != 0f) { vm.viewAction(ViewAction.ResetRotation) }
                ToggleRow("Espelhar visualização", state.mirrored) { vm.toggleMirror() }
                val grid by vm.gridSpacing.collectAsState()
                ToggleRow("Grade", grid > 0) { vm.setGrid(if (it) 200 else 0) }
                if (grid > 0) PillSlider("Espaço da grade", (grid - 25f) / 975f, "$grid px", { vm.setGrid((25 + it * 975).roundToInt()) })
                val dim by vm.paperDim.collectAsState()
                val warm by vm.paperWarm.collectAsState()
                MenuGroup("Conforto para os olhos")
                BasicText("Muda só o que aparece na tela, não o desenho.", style = Dp.small, modifier = Modifier.padding(start = 14.dp, bottom = 4.dp))
                PillSlider("Escurecer o papel", dim / 0.6f, if (dim < 0.01f) "desligado" else pct(dim / 0.6f), { vm.setPaperComfort(dim = it * 0.6f) })
                PillSlider("Papel morno", warm, if (warm < 0.01f) "desligado" else pct(warm), { vm.setPaperComfort(warm = it) })
                val qs by vm.quickShapeMode.collectAsState()
                MenuGroup("Traço")
                ToggleRow("Predição do traço", state.prediction) { vm.setPrediction(it) }
                BasicText("Correção de formas", style = Dp.small, modifier = Modifier.padding(start = 14.dp, top = 6.dp, bottom = 4.dp))
                Segmented(listOf("Desligada", "Segurar no fim", "Automática"), qs, { vm.setQuickShapeMode(it) }, Modifier.fillMaxWidth().padding(horizontal = 4.dp))
                BasicText(
                    when (qs) {
                        1 -> "Desenhe um círculo, elipse ou linha e segure o dedo parado no fim: vira uma forma perfeita. Com a elipse feita, toque com outro dedo para virar círculo."
                        2 -> "Círculos, elipses e linhas bem feitos viram perfeitos ao soltar, sem segurar; traços que não parecem claramente uma forma ficam como estão. Segurar no fim continua funcionando para os menos precisos."
                        else -> "Os traços ficam exatamente como foram desenhados."
                    },
                    style = Dp.small, modifier = Modifier.padding(horizontal = 12.dp, vertical = 4.dp),
                )
                MenuGroup("App")
                val hapticsOn by vm.haptics.collectAsState()
                ToggleRow("Vibração ao tocar", hapticsOn) { vm.setHaptics(it) }
                val right by vm.toolsOnRight.collectAsState()
                ToggleRow("Ferramentas à direita (tablet)", right) { vm.setToolsOnRight(it) }
                val statsOn by vm.showStats.collectAsState()
                ToggleRow("Mostrar desempenho", statsOn) { vm.setShowStats(it) }
                ActionRow("Tela cheia") { panel = Panel.None; onImmersiveChange(true) }
                MenuGroup("Projeto")
                ActionRow("Exportar…") { panel = Panel.Export }
                ActionRow("Gravação do processo…") { panel = Panel.Record }
                ActionRow("Voltar à galeria") { panel = Panel.None; vm.closeProject() }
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

        val busy by vm.busy.collectAsState()
        busy?.let {
            // Blocks touches while working (a second tap would start a second task).
            Box(Modifier.fillMaxSize().background(Dp.Scrim).pointerInput(Unit) {
                awaitPointerEventScope { while (true) awaitPointerEvent().changes.forEach { it.consume() } }
            }, contentAlignment = Alignment.Center) {
                Box(Modifier.clip(RoundedCornerShape(Dp.R.lg)).background(Dp.SurfaceRaised).padding(horizontal = 22.dp, vertical = 16.dp)) {
                    BasicText(it, style = Dp.label)
                }
            }
        }

        // ---- tip preview while quick-adjusting size/opacity
        val adjusting by vm.adjusting.collectAsState()
        if (adjusting != null) TipPreview(vm, Modifier.align(Alignment.Center))

        // ---- history toast ("Desfeito: Pincel")
        val toast by vm.toast.collectAsState()
        AnimatedVisibility(
            toast != null, Modifier.align(Alignment.TopCenter),
            enter = fadeIn() + slideInVertically { -it / 2 }, exit = fadeOut(),
        ) {
            Box(
                Modifier.statusBarsPadding().padding(top = 52.dp).clip(RoundedCornerShape(Dp.R.md))
                    .background(Dp.SurfaceRaised).border(1.dp, Dp.Hairline, RoundedCornerShape(Dp.R.md))
                    .padding(horizontal = 14.dp, vertical = 8.dp),
            ) { BasicText(toast ?: "", style = Dp.label) }
        }

        BoxWithConstraints(Modifier.fillMaxSize()) {
            // Tablets and wide windows: tools on the left edge, panels docked on the right.
            val wide = maxWidth >= 600.dp
            val showPanel = !immersive && panel in setOf(Panel.Brush, Panel.Color, Panel.Layers, Panel.Tools, Panel.Symmetry, Panel.Text, Panel.Export, Panel.Record, Panel.AnimSettings, Panel.AnimFrame, Panel.Perspective, Panel.Comic)
            val quick = !immersive && !picking && panel == Panel.None && (tool == Tool.Brush || tool == Tool.Eraser)
            // Perspective/comic editing on a phone: the page fits into the space above the
            // panel, so nothing being edited hides behind it.
            val editingGuides = panel == Panel.Perspective || panel == Panel.Comic
            val density = androidx.compose.ui.platform.LocalDensity.current
            LaunchedEffect(editingGuides, guideCompact, guidePanelTop > 0f, wide) {
                if (!editingGuides || wide || guidePanelTop <= 0f) return@LaunchedEffect
                delay(280)  // let the panel finish opening/resizing
                val top = with(density) { 96.dp.toPx() }
                vm.fitAbovePanel(top, guidePanelTop - with(density) { 12.dp.toPx() })
            }
            val panelBox: @Composable (Modifier, Boolean) -> Unit = { m, handle ->
                Column(
                    m.glass(RoundedCornerShape(Dp.R.lg))
                        .onGloballyPositioned { if (editingGuides) guidePanelTop = it.positionInRoot().y }
                        .padding(start = 14.dp, end = 14.dp, bottom = 14.dp, top = if (handle) 0.dp else 14.dp),
                ) {
                    // Phone sheets: a grab handle; tap it or pull it down to close the panel.
                    if (handle) {
                        var pulled by remember { mutableStateOf(0f) }
                        Box(
                            Modifier.fillMaxWidth().height(22.dp)
                                .pointerInput(Unit) { detectTapGestures { panel = Panel.None } }
                                .pointerInput(Unit) {
                                    detectVerticalDragGestures(
                                        onDragStart = { pulled = 0f },
                                        onDragEnd = { if (pulled > 40.dp.toPx()) panel = Panel.None; pulled = 0f },
                                        onDragCancel = { pulled = 0f },
                                    ) { ch, dy -> ch.consume(); pulled += dy }
                                },
                            contentAlignment = Alignment.Center,
                        ) { Box(Modifier.size(36.dp, 4.dp).clip(RoundedCornerShape(2.dp)).background(Dp.Hairline)) }
                    }
                    // Switching panels: the new one rises in while the old one fades out.
                    androidx.compose.animation.AnimatedContent(
                        targetState = panel,
                        transitionSpec = {
                            (fadeIn(androidx.compose.animation.core.tween(180)) + slideInVertically(androidx.compose.animation.core.tween(220)) { it / 10 }) togetherWith
                                fadeOut(androidx.compose.animation.core.tween(90)) using androidx.compose.animation.SizeTransform(clip = false)
                        },
                        label = "panel",
                    ) { shown ->
                    when (shown) {
                        Panel.Brush -> BrushPanel(vm)
                        Panel.Color -> ColorPanel(vm) { vm.startPicking() }
                        Panel.Layers -> LayersPanel(vm) { importLauncher.launch("image/*") }
                        Panel.Tools -> ToolsPanel(vm) { next -> panel = next }
                        Panel.Symmetry -> SymmetryPanel(vm)
                        Panel.Text -> TextPanel(vm) { panel = Panel.None }
                        Panel.Export -> ExportPanel(vm) { panel = Panel.None }
                        Panel.Record -> RecordPanel(vm)
                        Panel.AnimSettings -> AnimSettingsPanel(vm)
                        Panel.AnimFrame -> AnimFramePanel(vm) { panel = Panel.None }
                        Panel.Perspective -> PerspectivePanel(vm, guideCompact) { guideCompact = !guideCompact }
                        Panel.Comic -> ComicPanel(vm, guideCompact) { guideCompact = !guideCompact }
                        else -> Unit
                    }
                    }
                }
            }
            val toolbar: @Composable (Boolean) -> Unit = { vertical ->
                Toolbar(vm, tool, state, Color(color.rgb.toArgb()), panel, vertical) { panel = it }
            }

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
                if (!wide) {
                    AnimatedVisibility(
                        visible = showPanel,
                        enter = fadeIn() + slideInVertically(animationSpec = androidx.compose.animation.core.spring(dampingRatio = 0.85f, stiffness = 500f)) { it / 3 },
                        exit = fadeOut() + slideOutVertically { it / 3 },
                    ) { panelBox(Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp), true) }
                }
                if (!immersive && tool == Tool.Select && panel == Panel.None && !picking) SelectionBar(vm)
                if (!immersive && tool == Tool.Transform && state.transforming) TransformBar(vm)
                if (!immersive && tool == Tool.Liquify && state.liquifying) LiquifyBar(vm)
                if (!immersive && tool == Tool.Fill && panel == Panel.None) FillBar(vm)
                if (!immersive && tool == Tool.Shape && panel == Panel.None) ShapeBar(vm)
                val animOn = vm.anim.collectAsState().value.enabled
                if (!immersive && animOn) AnimTimeline(vm, panel) { panel = it }
                if (!wide) {
                    AnimatedVisibility(quick, enter = fadeIn() + expandVertically(), exit = fadeOut() + shrinkVertically()) {
                        QuickAdjust(vm, Modifier.padding(bottom = 8.dp)) { panel = Panel.Brush }
                    }
                    AnimatedVisibility(!immersive, enter = fadeIn() + slideInVertically { it }, exit = fadeOut() + slideOutVertically { it }) {
                        toolbar(false)
                    }
                }
            }
            if (wide) {
                val right by vm.toolsOnRight.collectAsState()
                AnimatedVisibility(!immersive, Modifier.align(if (right) Alignment.CenterEnd else Alignment.CenterStart), enter = fadeIn(), exit = fadeOut()) {
                    Column(Modifier.padding(horizontal = 12.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                        toolbar(true)
                        if (quick) {
                            Spacer(Modifier.height(10.dp))
                            QuickAdjust(vm, Modifier) { panel = Panel.Brush }
                        }
                    }
                }
                AnimatedVisibility(
                    showPanel, Modifier.align(if (right) Alignment.TopStart else Alignment.TopEnd),
                    enter = fadeIn() + slideInHorizontally { if (right) -it / 3 else it / 3 }, exit = fadeOut(),
                ) { panelBox(Modifier.statusBarsPadding().padding(top = 52.dp, start = 12.dp, end = 12.dp).width(380.dp), false) }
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
            .glass(RoundedCornerShape(20.dp))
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
            .glass(RoundedCornerShape(20.dp))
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
            .glass(RoundedCornerShape(20.dp))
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
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
            IconAction(Glyph.FlipH, "Espelhar") { vm.transformFlipH() }
            IconAction(Glyph.FlipV, "Virar") { vm.transformFlipV() }
            IconAction(Glyph.Undo, "Redefinir") { vm.transformReset() }
            IconAction(Glyph.Swirl, "Liquify") { vm.setTool(Tool.Liquify) }
        }
        // Own row, full width: on phones the buttons used to be pushed off the bar.
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Cancelar", Modifier.weight(1f)) { vm.transformCancel() }
            SmallButton("Aplicar", Modifier.weight(1f), accent = true) { vm.transformApply() }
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
            .glass(RoundedCornerShape(20.dp))
            .padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            LiquifyMode.entries.forEach { m -> Chip(m.label, selected = m == mode) { vm.liquifyMode.value = m } }
        }
        PillSlider("Tamanho", (size - 20f) / 580f, "${size.roundToInt()} px", { vm.liquifySize.value = 20f + it * 580f })
        PillSlider("Força", strength, pct(strength), { vm.liquifyStrength.value = it.coerceAtLeast(0.05f) })
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Cancelar", Modifier.weight(1f)) { vm.liquifyCancel() }
            SmallButton("Aplicar", Modifier.weight(1f), accent = true) { vm.liquifyApply() }
        }
    }
}

@Composable
private fun TopChip(text: String, color: Color = Dp.Text, onClick: (() -> Unit)? = null) {
    var m = Modifier.clip(RoundedCornerShape(12.dp)).background(Dp.Surface)
    if (onClick != null) m = m.pointerInput(onClick) { detectTapGestures { onClick() } }
    Box(m.padding(horizontal = 12.dp, vertical = 6.dp)) { BasicText(text, style = Dp.small.copy(color = color)) }
}

@Composable
private fun Toolbar(
    vm: CanvasViewModel, tool: Tool, state: com.drouin.pic.engine.EngineState, color: Color, panel: Panel,
    vertical: Boolean, setPanel: (Panel) -> Unit,
) {
    val content: @Composable () -> Unit = {
        ToolButton(Glyph.Undo, { vm.undo() }, enabled = state.canUndo || state.transforming || state.liquifying)
        ToolButton(Glyph.Redo, { vm.redo() }, enabled = state.canRedo)
        Divider(vertical)
        ToolButton(Glyph.Brush, {
            if (tool == Tool.Brush) setPanel(if (panel == Panel.Brush) Panel.None else Panel.Brush)
            else { vm.setTool(Tool.Brush); if (panel != Panel.None) setPanel(Panel.Brush) }
        }, active = tool == Tool.Brush)
        ToolButton(Glyph.Eraser, {
            if (tool == Tool.Eraser) setPanel(if (panel == Panel.Brush) Panel.None else Panel.Brush)
            else { vm.setTool(Tool.Eraser); if (panel != Panel.None) setPanel(Panel.Brush) }
        }, active = tool == Tool.Eraser)
        // One slot for every other tool: shows the one in use, opens the tool drawer.
        val slot = when (tool) {
            Tool.Select -> Glyph.Select
            Tool.Transform -> Glyph.Transform
            Tool.Liquify -> Glyph.Swirl
            Tool.Fill -> Glyph.Fill
            Tool.Shape -> Glyph.Shapes
            else -> Glyph.Tools
        }
        ToolButton(slot, { setPanel(if (panel == Panel.Tools) Panel.None else Panel.Tools) },
            active = panel == Panel.Tools || slot != Glyph.Tools)
        Divider(vertical)
        ToolButton(Glyph.Layers, { setPanel(if (panel == Panel.Layers) Panel.None else Panel.Layers) }, active = panel == Panel.Layers)
        ColorButton(color, active = panel == Panel.Color) { setPanel(if (panel == Panel.Color) Panel.None else Panel.Color) }
    }
    val shape = RoundedCornerShape(Dp.R.xl)
    val m = Modifier.glass(shape).padding(4.dp)
    if (vertical) Column(m, horizontalAlignment = Alignment.CenterHorizontally) { content() }
    else Row(m, verticalAlignment = Alignment.CenterVertically) { content() }
}

/**
 * Quick adjust: drag sideways on "size" or "opacity" to change it; the brush tip is
 * previewed at real scale in the middle of the screen while you drag. Tap opens the
 * brush panel.
 */
@Composable
private fun QuickAdjust(vm: CanvasViewModel, modifier: Modifier, onOpen: () -> Unit) {
    val tool by vm.tool.collectAsState()
    val brush by vm.brush.collectAsState()
    val eraser by vm.eraser.collectAsState()
    val s = if (tool == Tool.Eraser) eraser else brush
    val view = androidx.compose.ui.platform.LocalView.current
    val shape = RoundedCornerShape(Dp.R.lg)
    Row(
        modifier.glass(shape).padding(3.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        ScrubSegment(
            label = "${s.size.roundToInt()} px",
            fraction = (kotlin.math.ln(s.size) / kotlin.math.ln(500f)).coerceIn(0f, 1f),
            onStart = { vm.adjusting.value = "size" },
            onEnd = { vm.adjusting.value = null },
            onTap = onOpen,
        ) { dx ->
            vm.updateCurrent { it.copy(size = (it.size * kotlin.math.exp(dx / 140f)).coerceIn(1f, 500f)) }
        }
        Box(Modifier.size(1.dp, 20.dp).background(Dp.Hairline))
        ScrubSegment(
            label = pct(s.opacity),
            fraction = s.opacity,
            onStart = { vm.adjusting.value = "opacity" },
            onEnd = { vm.adjusting.value = null; Haptics.tick(view) },
            onTap = onOpen,
        ) { dx ->
            vm.updateCurrent { it.copy(opacity = (it.opacity + dx / 320f).coerceIn(0.01f, 1f)) }
        }
    }
}

@Composable
private fun ScrubSegment(
    label: String, fraction: Float, onStart: () -> Unit, onEnd: () -> Unit, onTap: () -> Unit, onDrag: (Float) -> Unit,
) {
    val drag by androidx.compose.runtime.rememberUpdatedState(onDrag)
    val start by androidx.compose.runtime.rememberUpdatedState(onStart)
    val end by androidx.compose.runtime.rememberUpdatedState(onEnd)
    Box(
        Modifier.width(96.dp).height(36.dp).clip(RoundedCornerShape(Dp.R.md))
            .pressable(pressedScale = 0.97f, onClick = onTap)
            .pointerInput(Unit) {
                detectHorizontalDragGestures(
                    onDragStart = { start() }, onDragEnd = { end() }, onDragCancel = { end() },
                ) { change, dx -> change.consume(); drag(dx) }
            },
        contentAlignment = Alignment.Center,
    ) {
        Canvas(Modifier.fillMaxSize()) {
            drawRect(Dp.AccentSoft, size = androidx.compose.ui.geometry.Size(size.width * fraction, size.height))
        }
        Row(verticalAlignment = Alignment.CenterVertically) {
            BasicText("‹ ", style = Dp.small.copy(color = Dp.TextDisabled))
            BasicText(label, style = Dp.label)
            BasicText(" ›", style = Dp.small.copy(color = Dp.TextDisabled))
        }
    }
}

/** The brush tip at its real on-screen size and opacity, shown while adjusting. */
@Composable
private fun TipPreview(vm: CanvasViewModel, modifier: Modifier) {
    val tool by vm.tool.collectAsState()
    val brush by vm.brush.collectAsState()
    val eraser by vm.eraser.collectAsState()
    val state by vm.state.collectAsState()
    val hsv by vm.color.collectAsState()
    val s = if (tool == Tool.Eraser) eraser else brush
    val diameterPx = (s.size * state.zoom).coerceIn(2f, 2400f)
    val ink = if (tool == Tool.Eraser) Color.White else Color(hsv.rgb.toArgb())
    Canvas(modifier.size(1.dp)) {
        val r = diameterPx / 2f
        drawCircle(Color.Black.copy(alpha = 0.35f), r + 3.dp.toPx(), center, style = Stroke(1.dp.toPx()))
        drawCircle(ink.copy(alpha = s.opacity), r, center)
        drawCircle(Color.White.copy(alpha = 0.9f), r, center, style = Stroke(1.5.dp.toPx()))
    }
}

/** Drawer with every tool that isn't brush/eraser. */
@Composable
private fun ToolsPanel(vm: CanvasViewModel, open: (Panel) -> Unit) {
    val tool by vm.tool.collectAsState()
    val sym by vm.symmetryMode.collectAsState()
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Ferramentas", style = Dp.title)
        val items = listOf(
            Triple(Glyph.Select, "Seleção", Tool.Select), Triple(Glyph.Transform, "Transformar", Tool.Transform),
            Triple(Glyph.Swirl, "Liquify", Tool.Liquify), Triple(Glyph.Fill, "Preencher", Tool.Fill),
            Triple(Glyph.Shapes, "Formas", Tool.Shape),
        )
        androidx.compose.foundation.layout.FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            items.forEach { (g, label, t) ->
                ToolTile(g, label, active = tool == t) { vm.setTool(t); open(Panel.None) }
            }
            ToolTile(Glyph.Text, "Texto", active = false) { open(Panel.Text) }
            ToolTile(Glyph.Symmetry, if (sym == SymmetryMode.None) "Simetria" else "Simetria: ${sym.label}", active = sym != SymmetryMode.None) { open(Panel.Symmetry) }
            ToolTile(Glyph.Picker, "Conta-gotas", active = false) { vm.startPicking(); open(Panel.None) }
            ToolTile(Glyph.Export, "Exportar", active = false) { open(Panel.Export) }
            val rec by vm.recordScreen.collectAsState()
            ToolTile(Glyph.Record, "Gravação", active = rec) { open(Panel.Record) }
            val persp by vm.perspective.collectAsState()
            ToolTile(Glyph.Perspective, "Perspectiva", active = persp.mode > 0) { open(Panel.Perspective) }
            ToolTile(Glyph.Comic, "Quadrinhos", active = false) { open(Panel.Comic) }
            ToolTile(Glyph.Comfort, "Conforto", active = vm.paperDim.collectAsState().value > 0.01f || vm.paperWarm.collectAsState().value > 0.01f) { open(Panel.View) }
            val animOn by vm.anim.collectAsState()
            ToolTile(Glyph.Film, "Animação", active = animOn.enabled) {
                if (!animOn.enabled) { vm.setAnimationEnabled(true); open(Panel.None) } else open(Panel.AnimSettings)
            }
        }
    }
}

@Composable
private fun ToolTile(glyph: Glyph, label: String, active: Boolean, onClick: () -> Unit) {
    Column(
        Modifier.width(96.dp).pressable(pressedScale = 0.94f, onClick = onClick).clip(RoundedCornerShape(Dp.R.md))
            .background(if (active) Dp.AccentSoft else Dp.Track).padding(vertical = 10.dp, horizontal = 6.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        GlyphIcon(glyph, if (active) Dp.Accent else Dp.Text)
        Spacer(Modifier.height(4.dp))
        BasicText(label, style = Dp.small.copy(color = if (active) Dp.Accent else Dp.Text), maxLines = 1)
    }
}

@Composable
private fun FillBar(vm: CanvasViewModel) {
    val tol by vm.fillTolerance.collectAsState()
    val all by vm.fillAllLayers.collectAsState()
    val gap by vm.fillGapClose.collectAsState()
    Column(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp).glass(RoundedCornerShape(20.dp)).padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        BasicText("Toque numa área para preencher com a cor atual.", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
        PillSlider("Tolerância", tol, pct(tol), { vm.fillTolerance.value = it })
        PillSlider("Fechar falhas", gap / 16f, if (gap == 0) "desligado" else "$gap px", { vm.fillGapClose.value = (it * 16).roundToInt() })
        ToggleRow("Usar todas as camadas como referência", all) { vm.fillAllLayers.value = it }
    }
}

@Composable
private fun ShapeBar(vm: CanvasViewModel) {
    val kind by vm.shapeKind.collectAsState()
    Column(
        Modifier.widthIn(max = 440.dp).fillMaxWidth().padding(bottom = 10.dp).glass(RoundedCornerShape(20.dp)).padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp),
    ) {
        Segmented(ShapeKind.entries.map { it.label }, kind.ordinal, { vm.shapeKind.value = ShapeKind.entries[it] }, Modifier.fillMaxWidth())
        BasicText("Arraste para desenhar; o traço usa o pincel e a cor atuais.", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
    }
}

@Composable
private fun SymmetryPanel(vm: CanvasViewModel) {
    val mode by vm.symmetryMode.collectAsState()
    val count by vm.symmetryCount.collectAsState()
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Simetria", style = Dp.title)
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            SymmetryMode.entries.forEach { m -> Chip(m.label, selected = m == mode) { vm.setSymmetry(m) } }
        }
        if (mode == SymmetryMode.Radial || mode == SymmetryMode.Kaleidoscope)
            PillSlider("Segmentos", (count - 2) / 22f, "$count", { vm.setSymmetry(mode, 2 + (it * 22).roundToInt()) })
        BasicText("O eixo aparece em rosa; o centro é o meio da tela. Vale para pincel, borracha e formas.", style = Dp.small)
    }
}

@Composable
private fun TextPanel(vm: CanvasViewModel, onDone: () -> Unit) {
    var text by remember { mutableStateOf("") }
    var size by remember { mutableStateOf(120f) }
    var font by remember { mutableStateOf(TextFont.Sans) }
    var bold by remember { mutableStateOf(false) }
    var align by remember { mutableStateOf(0) }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Texto", style = Dp.title)
        androidx.compose.foundation.text.BasicTextField(
            value = text, onValueChange = { text = it.take(2000) },
            textStyle = Dp.label, cursorBrush = androidx.compose.ui.graphics.SolidColor(Dp.Accent),
            modifier = Modifier.fillMaxWidth().heightIn(min = 72.dp).clip(RoundedCornerShape(Dp.R.sm)).background(Dp.Track).padding(12.dp),
        )
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            TextFont.entries.forEach { f -> Chip(f.label, selected = f == font) { font = f } }
        }
        PillSlider("Tamanho", (size - 12f) / 588f, "${size.roundToInt()} px", { size = 12f + it * 588f })
        Segmented(listOf("Esquerda", "Centro", "Direita"), align, { align = it }, Modifier.fillMaxWidth())
        ToggleRow("Negrito", bold) { bold = it }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Cancelar", Modifier.weight(1f)) { onDone() }
            SmallButton("Inserir", Modifier.weight(1f), enabled = text.isNotBlank(), accent = true) {
                vm.insertText(text, size, font, bold, align); onDone()
            }
        }
        BasicText("O texto entra como uma nova camada, na cor atual, já pronto para mover e girar.", style = Dp.small)
    }
}

@Composable
private fun ExportPanel(vm: CanvasViewModel, onDone: () -> Unit) {
    var format by remember { mutableStateOf(ExportFormat.PNG) }
    var transparent by remember { mutableStateOf(false) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        if (uri != null) { vm.export(format, uri, transparent); onDone() }
    }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Exportar", style = Dp.title)
        androidx.compose.foundation.layout.FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
            ExportFormat.entries.forEach { f -> Chip(f.label, selected = f == format) { format = f } }
        }
        BasicText(
            when (format) {
                ExportFormat.PNG -> "Imagem sem perdas. Pode ter fundo transparente."
                ExportFormat.JPEG -> "Imagem compacta para compartilhar (sempre com fundo)."
                ExportFormat.WEBP -> "Sem perdas e menor que PNG. Pode ter fundo transparente."
                ExportFormat.TIFF -> "Para impressão e edição; guarda a resolução (ppp)."
                ExportFormat.PDF -> "Uma página no tamanho físico do desenho, conforme os ppp."
                ExportFormat.PSD -> "Abre em editores profissionais com camadas, grupos, máscaras, modos e opacidade."
                ExportFormat.DPIC -> "Cópia completa e editável do projeto, para backup ou outro aparelho."
            },
            style = Dp.small,
        )
        if (format == ExportFormat.PNG || format == ExportFormat.WEBP || format == ExportFormat.TIFF)
            ToggleRow("Fundo transparente", transparent || format == ExportFormat.TIFF) { transparent = it }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Cancelar", Modifier.weight(1f)) { onDone() }
            SmallButton("Escolher onde salvar", Modifier.weight(1.4f), accent = true) { launcher.launch(vm.exportFileName(format)) }
        }
    }
}

/** Process recording: timelapse of the steps and/or the screen with its movements. */
@Composable
private fun RecordPanel(vm: CanvasViewModel) {
    val steps by vm.recordSteps.collectAsState()
    val screen by vm.recordScreen.collectAsState()
    val info by vm.recInfo.collectAsState()
    var exportKind by remember { mutableStateOf(0) }
    var confirmDelete by remember { mutableStateOf(false) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("video/mp4")) { uri ->
        if (uri != null) vm.exportRecording(exportKind, uri)
    }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Gravação do processo", style = Dp.title)
        ToggleRow("Gravar cada passo (timelapse)", steps) { vm.setRecordSteps(it) }
        BasicText("Depois de cada traço ou edição, guarda uma imagem do desenho inteiro, sempre no mesmo enquadramento.", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
        ToggleRow("Gravar a tela com os movimentos", screen) { vm.setRecordScreen(it) }
        BasicText("Grava o que a tela mostra enquanto você desenha, com zoom, giro e deslocamento (sem os menus). O tempo parado é pulado.", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
        val mb = info.bytes / (1024f * 1024f)
        BasicText("${info.steps} passos gravados · ${if (mb < 0.1f) "menos de 0,1" else "%.1f".format(mb)} MB neste desenho", style = Dp.small.copy(color = Dp.Text), modifier = Modifier.padding(start = 4.dp, top = 4.dp))
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Exportar timelapse", Modifier.weight(1f), enabled = info.steps > 0, accent = true) {
                exportKind = 0; launcher.launch(vm.recordingFileName(0))
            }
            SmallButton("Exportar tela", Modifier.weight(1f), enabled = info.hasScreen) {
                exportKind = 1; launcher.launch(vm.recordingFileName(1))
            }
        }
        if (!confirmDelete) SmallButton("Apagar gravações deste desenho…", Modifier.fillMaxWidth(), enabled = info.bytes > 0) { confirmDelete = true }
        else Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Manter", Modifier.weight(1f)) { confirmDelete = false }
            SmallButton("Apagar", Modifier.weight(1f), accent = true) { vm.deleteRecordings(); confirmDelete = false }
        }
    }
}

// ------------------------------------------------------------------ animation

/** Timeline above the toolbar: play, frames (tap = select, tap again = options), add, settings. */
@Composable
private fun AnimTimeline(vm: CanvasViewModel, panel: Panel, setPanel: (Panel) -> Unit) {
    val frames by vm.frames.collectAsState()
    val current by vm.currentFrame.collectAsState()
    val playing by vm.playing.collectAsState()
    val thumbs by vm.thumbnails.collectAsState()
    val scroll = rememberScrollState()
    val density = androidx.compose.ui.platform.LocalDensity.current
    var dragFrom by remember { mutableStateOf<Int?>(null) }
    val hostView = androidx.compose.ui.platform.LocalView.current
    var dragDx by remember { mutableStateOf(0f) }
    // Drag in the strip's own coordinates (they don't move when it scrolls).
    var dragStartX by remember { mutableStateOf(0f) }
    var dragStartScroll by remember { mutableStateOf(0) }
    var dragX by remember { mutableStateOf(0f) }
    var stripW by remember { mutableStateOf(0) }
    // Near either edge while dragging, the strip scrolls by itself (faster closer to the edge).
    LaunchedEffect(dragFrom) {
        if (dragFrom == null) return@LaunchedEffect
        val edge = with(density) { 56.dp.toPx() }
        while (true) {
            val speed = when {
                dragX < edge -> -(edge - dragX) / edge * 22f
                dragX > stripW - edge -> (dragX - (stripW - edge)) / edge * 22f
                else -> 0f
            }
            if (speed != 0f) {
                scroll.scrollBy(speed)
                dragDx = dragX + scroll.value - dragStartX - dragStartScroll
            }
            delay(16)
        }
    }
    LaunchedEffect(current, frames.size) {
        val cell = with(density) { 60.dp.toPx() }
        val target = (current * cell - scroll.viewportSize / 2f + cell / 2f).roundToInt().coerceIn(0, scroll.maxValue.coerceAtLeast(0))
        if (playing) scroll.scrollTo(target) else scroll.animateScrollTo(target)
    }
    Row(
        Modifier.widthIn(max = 640.dp).fillMaxWidth().padding(bottom = 8.dp).glass(RoundedCornerShape(20.dp)).padding(6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        Box(
            Modifier.size(48.dp).clip(CircleShape).background(Dp.Accent).pressable(onClick = { vm.togglePlayback() }),
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(if (playing) Glyph.Pause else Glyph.Play, Dp.OnAccent) }
        Spacer(Modifier.width(6.dp))
        val cellPx = with(density) { 60.dp.toPx() }  // 56 dp cell + 4 dp gap
        Row(
            Modifier.weight(1f)
                .onSizeChanged { stripW = it.width }
                // Hold a frame, then drag it sideways. Before the hold completes nothing is
                // consumed, so taps and normal scrolling work as usual; after it, every
                // move goes to the drag (Initial pass) and the strip doesn't scroll under it.
                .pointerInput(frames.size, playing) {
                    if (playing) return@pointerInput
                    awaitEachGesture {
                        val down = awaitFirstDown(requireUnconsumed = false, pass = PointerEventPass.Initial)
                        val early = withTimeoutOrNull(viewConfiguration.longPressTimeoutMillis) {
                            while (true) {
                                val ev = awaitPointerEvent(PointerEventPass.Initial)
                                val c = ev.changes.firstOrNull { it.id == down.id } ?: return@withTimeoutOrNull true
                                if (!c.pressed || (c.position - down.position).getDistance() > viewConfiguration.touchSlop) return@withTimeoutOrNull true
                            }
                            true
                        }
                        if (early != null) return@awaitEachGesture
                        val idx = ((down.position.x + scroll.value) / cellPx).toInt()
                        if (idx !in frames.indices) return@awaitEachGesture
                        dragStartX = down.position.x
                        dragStartScroll = scroll.value
                        dragX = down.position.x
                        dragDx = 0f
                        dragFrom = idx
                        Haptics.tick(hostView)
                        while (true) {
                            val ev = awaitPointerEvent(PointerEventPass.Initial)
                            val c = ev.changes.firstOrNull { it.id == down.id } ?: break
                            c.consume()
                            if (!c.pressed) break
                            dragX = c.position.x
                            dragDx = dragX + scroll.value - dragStartX - dragStartScroll
                        }
                        val to = (idx + (dragDx / cellPx).roundToInt()).coerceIn(0, frames.size - 1)
                        dragFrom = null
                        dragDx = 0f
                        if (to != idx) vm.moveFrame(idx, to)
                    }
                }
                .horizontalScroll(scroll),
            horizontalArrangement = Arrangement.spacedBy(4.dp), verticalAlignment = Alignment.CenterVertically,
        ) {
            // Hold a frame and drag it sideways to move it; the others make room.
            val dragTarget = dragFrom?.let { from -> (from + (dragDx / cellPx).roundToInt()).coerceIn(0, frames.size - 1) }
            frames.forEach { f ->
                val sel = f.index == current
                val dragged = dragFrom == f.index
                val shift = when {
                    dragFrom == null || dragged || dragTarget == null -> 0f
                    f.index in (dragFrom!! + 1)..dragTarget -> -cellPx
                    f.index in dragTarget until dragFrom!! -> cellPx
                    else -> 0f
                }
                Column(
                    Modifier.width(56.dp)
                        .zIndex(if (dragged) 1f else 0f)
                        .graphicsLayer {
                            translationX = if (dragged) dragDx else shift
                            val k = if (dragged) 1.1f else 1f
                            scaleX = k; scaleY = k
                        }
                        .pressable(pressedScale = 0.94f, onClick = {
                            if (sel && !playing) setPanel(if (panel == Panel.AnimFrame) Panel.None else Panel.AnimFrame) else vm.selectFrame(f.index)
                        }),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    Box(
                        Modifier.size(56.dp, 42.dp).clip(RoundedCornerShape(8.dp)).background(Color.White)
                            .border(if (sel || dragged) 2.dp else 1.dp, if (sel || dragged) Dp.Accent else Dp.Hairline, RoundedCornerShape(8.dp)),
                        contentAlignment = Alignment.Center,
                    ) {
                        thumbs[f.id]?.let { androidx.compose.foundation.Image(it, null, Modifier.fillMaxSize().padding(2.dp)) }
                        if (f.pinned) Box(Modifier.align(Alignment.TopStart).padding(2.dp).size(16.dp).clip(CircleShape).background(Dp.Accent), contentAlignment = Alignment.Center) {
                            Box(Modifier.size(6.dp).clip(CircleShape).background(Dp.OnAccent))
                        }
                        if (f.hold > 1) Box(Modifier.align(Alignment.TopEnd).padding(2.dp).clip(RoundedCornerShape(5.dp)).background(Dp.Accent).padding(horizontal = 4.dp)) {
                            BasicText("×${f.hold}", style = Dp.small.copy(color = Dp.OnAccent))
                        }
                    }
                    BasicText("${f.index + 1}", style = Dp.small.copy(color = if (sel) Dp.Accent else Dp.TextMuted))
                }
            }
            Box(
                Modifier.size(56.dp, 42.dp).clip(RoundedCornerShape(8.dp)).border(1.dp, Dp.Hairline, RoundedCornerShape(8.dp))
                    .pressable(onClick = { vm.addFrame() }),
                contentAlignment = Alignment.Center,
            ) { GlyphIcon(Glyph.Plus, Dp.Text) }
        }
        Spacer(Modifier.width(6.dp))
        Box(
            Modifier.size(44.dp).clip(CircleShape).background(if (panel == Panel.AnimSettings) Dp.AccentSoft else Dp.Track)
                .pressable(onClick = { setPanel(if (panel == Panel.AnimSettings) Panel.None else Panel.AnimSettings) }),
            contentAlignment = Alignment.Center,
        ) { GlyphIcon(Glyph.More, if (panel == Panel.AnimSettings) Dp.Accent else Dp.Text) }
    }
}

@Composable
private fun AnimFramePanel(vm: CanvasViewModel, onDone: () -> Unit) {
    val frames by vm.frames.collectAsState()
    val current by vm.currentFrame.collectAsState()
    val fps = vm.anim.collectAsState().value.fps
    val f = frames.getOrNull(current) ?: return
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        BasicText("Quadro ${f.index + 1} de ${frames.size}" + if (f.isGroup) " · grupo" else "", style = Dp.title)
        ToggleRow("Fixar como referência (aparece apagado nos seguintes)", f.pinned) { vm.setPinned(f.index, it) }
        PillSlider("Duração", (f.hold - 1) / 23f, if (f.hold == 1) "1 quadro" else "${f.hold} quadros · %.2f s".format(f.hold.toFloat() / fps),
            { vm.setHold(f.index, 1 + (it * 23).roundToInt()) })
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("◀ Antes", Modifier.weight(1f), enabled = f.index > 0) { vm.moveFrame(f.index, f.index - 1) }
            SmallButton("Depois ▶", Modifier.weight(1f), enabled = f.index < frames.size - 1) { vm.moveFrame(f.index, f.index + 1) }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            SmallButton("Duplicar", Modifier.weight(1f)) { vm.duplicateFrame(f.index) }
            SmallButton("Limpar", Modifier.weight(1f)) { vm.clearFrame(f.index) }
            SmallButton("Excluir", Modifier.weight(1f), enabled = frames.size > 1) { vm.deleteFrame(f.index); onDone() }
        }
        BasicText("Cada camada ou grupo do topo da lista de camadas é um quadro. Use um grupo para desenhar um quadro em várias camadas.", style = Dp.small)
    }
}

@Composable
private fun AnimSettingsPanel(vm: CanvasViewModel) {
    val a by vm.anim.collectAsState()
    var tab by remember { mutableStateOf(0) }
    var exportFmt by remember { mutableStateOf(CanvasViewModel.AnimExport.GIF) }
    var gifSize by remember { mutableStateOf(720) }
    val launcher = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("*/*")) { uri ->
        if (uri != null) vm.exportAnimation(exportFmt, gifSize, uri)
    }
    // Short on purpose: the drawing stays visible above, so every change shows right away.
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            BasicText("Animação", style = Dp.title, modifier = Modifier.weight(1f))
            ToggleRow("Ligada", a.enabled, Modifier.width(150.dp)) { vm.setAnimationEnabled(it) }
        }
        Segmented(listOf("Tocar", "Papel vegetal", "Som", "Exportar"), tab, { tab = it }, Modifier.fillMaxWidth())
        Column(
            Modifier.fillMaxWidth().heightIn(max = 210.dp).verticalScroll(rememberScrollState()),
            verticalArrangement = Arrangement.spacedBy(8.dp),
        ) {
            when (tab) {
                0 -> {
                    Segmented(CanvasViewModel.PlayMode.entries.map { it.label }, a.mode.ordinal, { i -> vm.updateAnimation { it.copy(mode = CanvasViewModel.PlayMode.entries[i]) } }, Modifier.fillMaxWidth())
                    PillSlider("Velocidade", (a.fps - 1) / 59f, "${a.fps} quadros/s", { v -> vm.updateAnimation { it.copy(fps = 1 + (v * 59).roundToInt()) } })
                    ToggleRow("Primeiro quadro é o fundo", a.background) { on -> vm.updateAnimation { it.copy(background = on) } }
                    ToggleRow("Último quadro fica na frente", a.foreground) { on -> vm.updateAnimation { it.copy(foreground = on) } }
                    BasicText("Para usar um quadro como referência nos seguintes, toque nele na linha do tempo e use \"Fixar como referência\": ele aparece apagado, como o papel vegetal, enquanto você desenha.", style = Dp.small)
                }
                1 -> {
                    PillSlider("Opacidade da referência", (a.pinnedOpacity - 0.05f) / 0.95f, pct(a.pinnedOpacity),
                        { v -> vm.updateAnimation { it.copy(pinnedOpacity = 0.05f + v * 0.95f) } })
                    PillSlider("Quadros vizinhos", a.onionCount / 12f, if (a.onionCount == 0) "desligado" else "${a.onionCount} antes e depois",
                        { v -> vm.updateAnimation { it.copy(onionCount = (v * 12).roundToInt()) } })
                    if (a.onionCount > 0) {
                        PillSlider("Opacidade", a.onionOpacity, pct(a.onionOpacity), { v -> vm.updateAnimation { it.copy(onionOpacity = v) } })
                        ToggleRow("Cores (antes vermelho, depois verde)", a.onionTint) { on -> vm.updateAnimation { it.copy(onionTint = on) } }
                    }
                }
                2 -> {
                    val audioMs by vm.audioDurationMs.collectAsState()
                    val audioPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> if (uri != null) vm.importAudio(uri) }
                    if (a.audioName.isEmpty()) {
                        SmallButton("Adicionar som (MP3, M4A, WAV…)", Modifier.fillMaxWidth()) { audioPicker.launch(arrayOf("audio/*")) }
                    } else {
                        BasicText(a.audioName + if (audioMs > 0) " · %d:%02d".format(audioMs / 60000, (audioMs / 1000) % 60) else "", style = Dp.label, maxLines = 1, modifier = Modifier.padding(start = 4.dp))
                        if (audioMs > 0) PillSlider("Começar o som em", a.audioOffsetMs.toFloat() / audioMs, "%.1f s".format(a.audioOffsetMs / 1000f),
                            { v -> vm.updateAnimation { it.copy(audioOffsetMs = (v * audioMs).roundToInt()) } })
                        ToggleRow("Silenciar", a.audioMuted) { on -> vm.updateAnimation { it.copy(audioMuted = on) } }
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            SmallButton("Trocar som", Modifier.weight(1f)) { audioPicker.launch(arrayOf("audio/*")) }
                            SmallButton("Remover som", Modifier.weight(1f)) { vm.removeAudio() }
                        }
                    }
                    BasicText("Toca junto ao reproduzir (recomeça a cada volta) e entra no MP4. GIF não tem som.", style = Dp.small)
                }
                else -> {
                    Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        CanvasViewModel.AnimExport.entries.forEach { f -> Chip(f.label, selected = f == exportFmt) { exportFmt = f } }
                    }
                    if (exportFmt == CanvasViewModel.AnimExport.GIF) {
                        Segmented(listOf("480 px", "720 px", "1080 px"), when (gifSize) { 480 -> 0; 1080 -> 2; else -> 1 }, { gifSize = listOf(480, 720, 1080)[it] }, Modifier.fillMaxWidth())
                        ToggleRow("Suavizar degradês (pontilhado)", a.gifDither) { on -> vm.updateAnimation { it.copy(gifDither = on) } }
                    }
                    BasicText(
                        when (exportFmt) {
                            CanvasViewModel.AnimExport.GIF -> "Repete sozinho em qualquer lugar (redes, mensagens). Até 256 cores."
                            CanvasViewModel.AnimExport.MP4 -> "Vídeo nítido e leve. Em modo repetir, repete até durar uns 6 segundos."
                            CanvasViewModel.AnimExport.PNG -> "Cada quadro em tamanho cheio, para editar em outro programa."
                        }, style = Dp.small,
                    )
                    SmallButton("Exportar animação", Modifier.fillMaxWidth(), accent = true) { launcher.launch(vm.animationFileName(exportFmt)) }
                    val st by vm.state.collectAsState()
                    val frameCount = vm.frames.collectAsState().value.size
                    val perFrameMb = st.canvasWidth.toLong() * st.canvasHeight * 4 / (1024f * 1024f)
                    val heavy = perFrameMb > 30f || perFrameMb * frameCount > 1200f
                    BasicText(
                        "Cada quadro todo pintado ocupa até %.0f MB de memória (traços finos ocupam bem menos).".format(perFrameMb) +
                            if (heavy) " Tela grande para animar: para muitos quadros, prefira até Full HD (1920×1080)." else "",
                        style = Dp.small.copy(color = if (heavy) Dp.Danger else Dp.TextMuted),
                    )
                }
            }
        }
    }
}

@Composable
private fun GuideHandles(vm: CanvasViewModel) {
    val tick by vm.guideTick.collectAsState()
    val mode by vm.guideEdit.collectAsState()
    if (mode == CanvasViewModel.GuideEdit.None) return
    val pts = remember(tick, mode) { vm.guideHandles() } ?: return
    val colors = listOf(Color(0xFF4DBFFF), Color(0xFFA673FF), Color(0xFF59E699))
    Canvas(Modifier.fillMaxSize()) {
        var k = 0
        while (k + 1 < pts.size) {
            val c = Offset(pts[k], pts[k + 1])
            val i = k / 2
            val fill = if (mode == CanvasViewModel.GuideEdit.Perspective) colors[i % 3] else Dp.Accent
            val r = if (mode == CanvasViewModel.GuideEdit.Panels && i >= 4) 7.dp.toPx() else 10.dp.toPx()
            drawCircle(Color.Black.copy(alpha = 0.35f), r + 3.dp.toPx(), c)
            drawCircle(Color.White, r + 1.5.dp.toPx(), c)
            drawCircle(fill, r, c)
            k += 2
        }
    }
}

@Composable
private fun PerspectivePanel(vm: CanvasViewModel, compact: Boolean, onToggleCompact: () -> Unit) {
    val p by vm.perspective.collectAsState()
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        GuideHeader("Perspectiva", compact, onToggleCompact)
        if (compact) {
            if (p.mode > 0) ToggleRow("Assistência de desenho", p.assist) { vm.setPerspectiveAssist(it) }
            return@Column
        }
        Segmented(listOf("Desligada", "1 ponto", "2 pontos", "3 pontos"), p.mode, { vm.setPerspectiveMode(it) }, Modifier.fillMaxWidth())
        if (p.mode > 0) {
            ToggleRow("Assistência de desenho", p.assist) { vm.setPerspectiveAssist(it) }
            BasicText(
                "Arraste os pontos coloridos na tela para mudar os pontos de fuga (com dois dedos você continua movendo e dando zoom). " +
                    when (p.mode) {
                        1 -> "Com a assistência, cada traço segue a linha até o ponto de fuga, a horizontal ou a vertical — a mais próxima da direção em que você começa."
                        2 -> "Com a assistência, cada traço segue uma linha até um dos dois pontos de fuga ou a vertical."
                        else -> "Com a assistência, cada traço segue uma linha até um dos três pontos de fuga."
                    } + " A linha laranja é o horizonte.",
                style = Dp.small,
            )
        } else BasicText("Escolha quantos pontos de fuga quer usar. As guias aparecem por cima do desenho e não saem na exportação.", style = Dp.small)
    }
}

@Composable
private fun ComicPanel(vm: CanvasViewModel, compact: Boolean, onToggleCompact: () -> Unit) {
    val p by vm.panels.collectAsState()
    val sel by vm.selectedPanel.collectAsState()
    val st by vm.state.collectAsState()
    val short = minOf(st.canvasWidth, st.canvasHeight).toFloat().coerceAtLeast(1f)
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        GuideHeader("Quadrinhos", compact, onToggleCompact)
        if (compact) {
            Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                SmallButton("Dividir ↔", Modifier.weight(1f), enabled = sel >= 0) { vm.splitPanel(vertical = true) }
                SmallButton("Dividir ↕", Modifier.weight(1f), enabled = sel >= 0) { vm.splitPanel(vertical = false) }
                SmallButton(if (p.bordersLayer == 0) "Aplicar" else "Atualizar", Modifier.weight(1f), accent = true) { vm.applyPanels() }
            }
            return@Column
        }
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            vm.panelTemplates.forEachIndexed { i, name -> Chip(name, selected = p.template == i) { vm.applyPanelTemplate(i) } }
        }
        PillSlider("Espaço entre quadros", (p.gutter / (short * 0.08f)).coerceIn(0f, 1f), "${p.gutter.roundToInt()} px",
            { vm.setPanelSpacing(gutter = it * short * 0.08f, margin = p.margin) })
        PillSlider("Margem da página", (p.margin / (short * 0.15f)).coerceIn(0f, 1f), "${p.margin.roundToInt()} px",
            { vm.setPanelSpacing(gutter = p.gutter, margin = it * short * 0.15f) })
        PillSlider("Espessura da borda", (p.border / 40f).coerceIn(0f, 1f), "${p.border.roundToInt()} px", { vm.setPanelStyle(border = it * 40f) })
        BasicText(if (sel >= 0) "Quadro ${sel + 1} selecionado: arraste os pontos para redimensionar ou o meio para mover." else "Toque num quadro para editar.", style = Dp.small)
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            SmallButton("Dividir ↔", Modifier.weight(1f), enabled = sel >= 0) { vm.splitPanel(vertical = true) }
            SmallButton("Dividir ↕", Modifier.weight(1f), enabled = sel >= 0) { vm.splitPanel(vertical = false) }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            SmallButton("Novo quadro", Modifier.weight(1f)) { vm.addPanel() }
            SmallButton("Excluir", Modifier.weight(1f), enabled = sel >= 0) { vm.deletePanel() }
        }
        val first = p.bordersLayer == 0
        ToggleRow("Uma camada por quadro (o desenho não passa da borda)", p.layerPerPanel) { vm.setPanelStyle(layerPerPanel = it) }
        SmallButton(if (first) "Aplicar na página" else "Atualizar quadros", Modifier.fillMaxWidth(), accent = true) { vm.applyPanels() }
        BasicText(
            if (first) "As bordas vão para a camada \"Bordas dos quadros\", no topo. Dá para voltar aqui, mudar os quadros e atualizar."
            else "Atualizar redesenha as bordas e leva o recorte de cada quadro para o novo formato; o que você já desenhou fica. Quadros novos ganham camada; os excluídos mantêm a camada (apague-a se quiser).",
            style = Dp.small,
        )
    }
}

/** Title of a guide panel with the minimise/expand button. */
@Composable
private fun GuideHeader(title: String, compact: Boolean, onToggle: () -> Unit) {
    Row(verticalAlignment = Alignment.CenterVertically) {
        BasicText(title, style = Dp.title, modifier = Modifier.weight(1f))
        SmallButton(if (compact) "Expandir ▴" else "Minimizar ▾", Modifier.width(118.dp)) { onToggle() }
    }
}

/** Heading for a group of rows in a menu; a hairline separates it from the group above. */
@Composable
private fun MenuGroup(title: String, first: Boolean = false) {
    Column(Modifier.fillMaxWidth()) {
        if (!first) Box(Modifier.padding(horizontal = 10.dp, vertical = 6.dp).fillMaxWidth().height(1.dp).background(Dp.Hairline))
        BasicText(title, style = Dp.title.copy(fontSize = 14.sp, color = Dp.TextMuted), modifier = Modifier.padding(start = 14.dp, top = 6.dp, bottom = 2.dp))
    }
}
