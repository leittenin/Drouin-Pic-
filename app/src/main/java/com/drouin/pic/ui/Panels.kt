package com.drouin.pic.ui

import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.gestures.awaitEachGesture
import androidx.compose.foundation.gestures.awaitFirstDown
import androidx.compose.foundation.Canvas
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectDragGestures
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberUpdatedState
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.foundation.layout.offset
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.draw.clip
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.ImageBitmap
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.unit.dp
import com.drouin.pic.CanvasViewModel
import com.drouin.pic.Hsv
import com.drouin.pic.Tool
import com.drouin.pic.engine.BLEND_MENU
import com.drouin.pic.engine.BlendMode
import com.drouin.pic.engine.BrushLibrary
import com.drouin.pic.engine.BrushSettings
import com.drouin.pic.engine.LayerInfo
import com.drouin.pic.engine.Rgb
import kotlin.math.exp
import kotlin.math.ln
import kotlin.math.roundToInt

// ---------------------------------------------------------------------------- shared bits

@Composable
fun Segmented(options: List<String>, selected: Int, onSelect: (Int) -> Unit, modifier: Modifier = Modifier) {
    val select by rememberUpdatedState(onSelect)
    // A raised pill slides under the chosen option.
    androidx.compose.foundation.layout.BoxWithConstraints(modifier.clip(RoundedCornerShape(12.dp)).background(Dp.Track).padding(3.dp)) {
        val n = options.size.coerceAtLeast(1)
        val w = (maxWidth - 3.dp * (n - 1)) / n
        val x by androidx.compose.animation.core.animateDpAsState((w + 3.dp) * selected.coerceIn(0, n - 1), Dp.dpSpring, label = "seg")
        Box(Modifier.offset(x = x).width(w).height(34.dp).clip(RoundedCornerShape(9.dp)).background(Dp.SurfaceRaised)
            .border(1.dp, Dp.GlassEdge, RoundedCornerShape(9.dp)))
        Row(horizontalArrangement = Arrangement.spacedBy(3.dp)) {
            options.forEachIndexed { i, label ->
                Box(
                    Modifier.weight(1f).height(34.dp).pressable(pressedScale = 0.95f) { select(i) },
                    contentAlignment = Alignment.Center,
                ) { BasicText(label, style = Dp.small.copy(color = if (i == selected) Dp.Text else Dp.TextMuted), maxLines = 1) }
            }
        }
    }
}

@Composable
fun IconAction(glyph: Glyph, label: String, enabled: Boolean = true, danger: Boolean = false, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    val tint = when { !enabled -> Dp.TextDisabled; danger -> Dp.Danger; else -> Dp.Text }
    Column(
        Modifier.width(64.dp).pressable(enabled) { click() }.clip(RoundedCornerShape(Dp.R.md))
            .padding(vertical = 6.dp),
        horizontalAlignment = Alignment.CenterHorizontally,
    ) {
        GlyphIcon(glyph, tint)
        Spacer(Modifier.height(3.dp))
        BasicText(label, style = Dp.small.copy(color = tint))
    }
}

@Composable
fun Checker(modifier: Modifier) {
    Canvas(modifier) {
        val s = 6.dp.toPx()
        drawRect(Color(0xFF3A3B42))
        var y = 0f
        var row = 0
        while (y < size.height) {
            var x = if (row % 2 == 0) 0f else s
            while (x < size.width) {
                drawRect(Color(0xFF4A4B53), Offset(x, y), androidx.compose.ui.geometry.Size(s, s))
                x += 2 * s
            }
            y += s
            row++
        }
    }
}

// ---------------------------------------------------------------------------- brushes

private const val MIN_SIZE = 1f
private const val MAX_SIZE = 500f
private fun sizeToSlider(s: Float) = (ln(s / MIN_SIZE) / ln(MAX_SIZE / MIN_SIZE)).coerceIn(0f, 1f)
private fun sliderToSize(v: Float) = MIN_SIZE * exp(v * ln(MAX_SIZE / MIN_SIZE))
fun pct(v: Float) = "${(v * 100).roundToInt()}%"

@Composable
fun BrushPanel(vm: CanvasViewModel) {
    val tool by vm.tool.collectAsState()
    val brush by vm.brush.collectAsState()
    val eraser by vm.eraser.collectAsState()
    val brushId by vm.brushPresetId.collectAsState()
    val eraserId by vm.eraserPresetId.collectAsState()
    vm.libraryVersion.collectAsState().value  // recompose when the library changes
    val isEraser = tool == Tool.Eraser
    val s = if (isEraser) eraser else brush
    val presetId = if (isEraser) eraserId else brushId
    var tab by remember { mutableStateOf(0) }
    val preset = vm.library.find(presetId)

    val importBrush = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> if (uri != null) vm.importBrush(uri) }
    val exportBrush = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/json")) { uri -> if (uri != null) vm.exportBrush(uri) }
    Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                BasicText(if (isEraser) "Borracha" else "Pincel", style = Dp.title)
                BasicText(preset?.name ?: "Personalizado", style = Dp.small)
            }
            Segmented(listOf("Biblioteca", "Ajustes"), tab, { tab = it }, Modifier.width(190.dp))
        }
        if (tab == 0) {
            var cat by remember { mutableStateOf(preset?.category ?: BrushLibrary.CAT_INK) }
            val previews by vm.brushPreviews.collectAsState()
            Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                BrushLibrary.categories.forEach { c -> CategoryChip(c, selected = c == cat) { cat = c } }
            }
            val list = vm.library.all.filter { it.category == cat }
            Column(Modifier.heightIn(max = 340.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                if (list.isEmpty()) BasicText(
                    if (cat == BrushLibrary.CAT_IMPORTED) "Toque em \"Importar pincel\": aceita pincéis do Photoshop (.abr), do Clip Studio (.sut), do Procreate (.brush, .brushset), do Drouin Pic (.dpbrush) e imagens (vira a forma do pincel)."
                    else "Ajuste um pincel e toque em \"Salvar como novo\" para ele aparecer aqui.",
                    style = Dp.small, modifier = Modifier.padding(8.dp))
                list.chunked(2).forEach { row ->
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        row.forEach { p ->
                            BrushCard(p.name, previews[p.id], selected = p.id == presetId, custom = p.custom,
                                modifier = Modifier.weight(1f),
                                onDelete = { vm.deleteCustomBrush(p.id) }) { vm.applyPreset(p) }
                        }
                        if (row.size == 1) Spacer(Modifier.weight(1f))
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                SmallButton("Importar pincel", Modifier.weight(1f)) { importBrush.launch(arrayOf("*/*")) }
                SmallButton("Exportar este", Modifier.weight(1f)) {
                    exportBrush.launch((preset?.name ?: "pincel").replace(Regex("[^\\p{L}\\p{N} _-]"), "") + ".dpbrush")
                }
            }
        } else {
            val live by vm.livePreview.collectAsState()
            LaunchedEffect(presetId, isEraser) { vm.refreshLivePreview() }
            Box(
                Modifier.fillMaxWidth().height(64.dp).clip(RoundedCornerShape(Dp.R.md)).background(Dp.SurfaceSunken),
                contentAlignment = Alignment.Center,
            ) {
                live?.let { Image(it, "Prévia do pincel", Modifier.fillMaxSize(), contentScale = ContentScale.Fit) }
            }
            val tipPicker = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri -> if (uri != null) vm.setTipFromImage(uri) }
            BrushSettingsEditor(s, isEraser, onPickTip = { tipPicker.launch(arrayOf("image/*")) }, onClearTip = { vm.clearTip() }) { f -> vm.updateCurrent(f) }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                SmallButton("Salvar como novo", Modifier.weight(1f)) { vm.saveCurrentAsNewBrush() }
                if (preset?.custom == true) SmallButton("Atualizar", Modifier.weight(1f)) { vm.updateCustomBrush() }
                else SmallButton("Restaurar", Modifier.weight(1f), enabled = preset != null && preset.settings != s) { vm.resetToPreset() }
            }
        }
    }
}

/** A brush in the library: its icon is a sample stroke painted by the engine. */
@Composable
private fun BrushCard(
    name: String, preview: ImageBitmap?, selected: Boolean, custom: Boolean, modifier: Modifier,
    onDelete: () -> Unit, onClick: () -> Unit,
) {
    val border by androidx.compose.animation.animateColorAsState(if (selected) Dp.Accent else Dp.Hairline, label = "card")
    Column(
        modifier.pressable(pressedScale = 0.96f, onLongPress = if (custom) onDelete else null, onClick = onClick)
            .clip(RoundedCornerShape(Dp.R.md))
            .background(if (selected) Dp.AccentSoft else Dp.SurfaceSunken)
            .border(if (selected) 1.5.dp else 1.dp, border, RoundedCornerShape(Dp.R.md))
            .padding(bottom = 8.dp),
    ) {
        Box(Modifier.fillMaxWidth().height(58.dp), contentAlignment = Alignment.Center) {
            if (preview != null) Image(preview, null, Modifier.fillMaxSize().padding(horizontal = 4.dp), contentScale = ContentScale.Fit)
        }
        Row(Modifier.padding(horizontal = 10.dp), verticalAlignment = Alignment.CenterVertically) {
            BasicText(name, style = Dp.label.copy(color = if (selected) Dp.Text else Dp.TextMuted), maxLines = 1, modifier = Modifier.weight(1f))
            if (custom) BasicText("segure p/ excluir", style = Dp.small.copy(color = Dp.TextDisabled), maxLines = 1)
        }
    }
}

private fun categoryGlyph(c: String) = when (c) {
    BrushLibrary.CAT_IMPORTED -> Glyph.Export
    BrushLibrary.CAT_SKETCH -> Glyph.CatSketch
    BrushLibrary.CAT_INK -> Glyph.CatInk
    BrushLibrary.CAT_PAINT -> Glyph.CatPaint
    BrushLibrary.CAT_OIL -> Glyph.CatOil
    BrushLibrary.CAT_TEXTURE -> Glyph.CatTexture
    else -> Glyph.CatMine
}

@Composable
private fun CategoryChip(text: String, selected: Boolean, onClick: () -> Unit) {
    Row(
        Modifier.pressable(pressedScale = 0.93f, onClick = onClick).clip(RoundedCornerShape(Dp.R.md))
            .then(if (selected) Modifier.background(Dp.Accent) else Modifier.background(Dp.Track))
            .padding(start = 8.dp, end = 12.dp, top = 6.dp, bottom = 6.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        GlyphIcon(categoryGlyph(text), if (selected) Dp.OnAccent else Dp.TextMuted, Modifier.size(18.dp))
        Spacer(Modifier.width(6.dp))
        BasicText(text, style = Dp.small.copy(color = if (selected) Dp.OnAccent else Dp.Text))
    }
}

@Composable
fun BrushSettingsEditor(
    s: BrushSettings, isEraser: Boolean,
    onPickTip: () -> Unit = {}, onClearTip: () -> Unit = {},
    onChange: ((BrushSettings) -> BrushSettings) -> Unit,
) {
    Column(
        Modifier.heightIn(max = 340.dp).verticalScroll(rememberScrollState()),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        // Shape of the tip: round (with hardness) or a stamp image.
        val tipImage = remember(s.tipId) {
            com.drouin.pic.engine.BrushTips.load(s.tipId)?.let { (w, h, g) ->
                val px = IntArray(w * h) { i -> ((g[i].toInt() and 255) shl 24) or 0xEFEDE8 }
                android.graphics.Bitmap.createBitmap(px, w, h, android.graphics.Bitmap.Config.ARGB_8888).asImageBitmap()
            }
        }
        Row(
            Modifier.fillMaxWidth().clip(RoundedCornerShape(Dp.R.md)).background(Dp.Track).padding(8.dp),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            Box(Modifier.size(44.dp).clip(RoundedCornerShape(10.dp)).background(Dp.SurfaceSunken), contentAlignment = Alignment.Center) {
                if (tipImage != null) Image(tipImage, null, Modifier.fillMaxSize().padding(4.dp), contentScale = ContentScale.Fit)
                else Box(Modifier.size(22.dp).clip(CircleShape).background(Dp.Text))
            }
            Column(Modifier.weight(1f).padding(horizontal = 10.dp)) {
                BasicText("Forma da ponta", style = Dp.label)
                BasicText(if (tipImage != null) "Carimbo (imagem)" else "Redonda", style = Dp.small)
            }
            SmallButton(if (tipImage != null) "Trocar" else "Imagem…", Modifier.width(84.dp)) { onPickTip() }
            if (tipImage != null) { Spacer(Modifier.width(6.dp)); SmallButton("Redonda", Modifier.width(84.dp)) { onClearTip() } }
        }
        PillSlider("Tamanho", sizeToSlider(s.size), "${s.size.roundToInt()} px", { v -> onChange { it.copy(size = sliderToSize(v)) } })
        PillSlider("Opacidade", s.opacity, pct(s.opacity), { v -> onChange { it.copy(opacity = v.coerceAtLeast(0.01f)) } })
        PillSlider("Fluxo", s.flow, pct(s.flow), { v -> onChange { it.copy(flow = v.coerceAtLeast(0.01f)) } })
        PillSlider("Dureza", s.hardness, pct(s.hardness), { v -> onChange { it.copy(hardness = v) } })
        PillSlider("Estabilização", s.stabilization, pct(s.stabilization), { v -> onChange { it.copy(stabilization = v) } })
        PillSlider("Espaçamento", (s.spacing - 0.02f) / 1.98f, pct(s.spacing), { v -> onChange { it.copy(spacing = 0.02f + v * 1.98f) } })
        SectionLabel("Caneta")
        PillSlider("Pressão → tamanho", s.pressureSize, pct(s.pressureSize), { v -> onChange { it.copy(pressureSize = v) } })
        if (!isEraser) PillSlider("Pressão → opacidade", s.pressureOpacity, pct(s.pressureOpacity), { v -> onChange { it.copy(pressureOpacity = v) } })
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
        PillSlider("Pressão simulada no dedo", s.fingerPressure, if (s.fingerPressure < 0.01f) "desligada" else pct(s.fingerPressure),
            { v -> onChange { it.copy(fingerPressure = v) } })
        SectionLabel("Pontas do traço")
        PillSlider("Afinar no início", s.taperStart / 300f, if (s.taperStart < 1f) "desligado" else "${s.taperStart.roundToInt()} px",
            { v -> onChange { it.copy(taperStart = (v * 300f).let { x -> if (x < 3f) 0f else x }) } })
        PillSlider("Afinar no fim", s.taperEnd / 300f, if (s.taperEnd < 1f) "desligado" else "${s.taperEnd.roundToInt()} px",
            { v -> onChange { it.copy(taperEnd = (v * 300f).let { x -> if (x < 3f) 0f else x }) } })
        if (s.taperStart > 0f || s.taperEnd > 0f)
            PillSlider("Espessura da ponta", s.taperMin, pct(s.taperMin), { v -> onChange { it.copy(taperMin = v.coerceAtLeast(0.02f)) } })
        SectionLabel("Forma")
        PillSlider("Redondeza", s.roundness, pct(s.roundness), { v -> onChange { it.copy(roundness = v.coerceAtLeast(0.05f)) } })
        PillSlider("Ângulo", s.angle / 180f, "${s.angle.roundToInt()}°", { v -> onChange { it.copy(angle = v * 180f) } })
        SectionLabel("Textura e variação")
        PillSlider("Grão do papel", s.grain, pct(s.grain), { v -> onChange { it.copy(grain = v) } })
        PillSlider("Escala do grão", (s.grainScale - 0.25f) / 3.75f, "${"%.2f".format(s.grainScale)}×", { v -> onChange { it.copy(grainScale = 0.25f + v * 3.75f) } })
        PillSlider("Dispersão", s.scatter / 10f, "%.1f".format(s.scatter), { v -> onChange { it.copy(scatter = v * 10f) } })
        PillSlider("Variação de tamanho", s.sizeJitter, pct(s.sizeJitter), { v -> onChange { it.copy(sizeJitter = v) } })
        PillSlider("Variação de opacidade", s.opacityJitter, pct(s.opacityJitter), { v -> onChange { it.copy(opacityJitter = v) } })
        PillSlider("Variação de ângulo", s.angleJitter, pct(s.angleJitter), { v -> onChange { it.copy(angleJitter = v) } })
        PillSlider("Carimbos por passo", (s.dabsPerStep - 1) / 15f, "${s.dabsPerStep}", { v -> onChange { it.copy(dabsPerStep = 1 + (v * 15f).roundToInt()) } })
        if (!isEraser) {
            SectionLabel("Tinta úmida")
            ToggleRow("Modo borrar (arrasta a cor da tela)", s.smudge) { on -> onChange { it.copy(smudge = on) } }
            if (!s.smudge) {
                PillSlider("Mistura com a tela", s.wetMix, pct(s.wetMix), { v -> onChange { it.copy(wetMix = v) } })
                PillSlider("Duração da tinta", s.paintLoad, if (s.paintLoad >= 0.995f) "infinita" else pct(s.paintLoad), { v -> onChange { it.copy(paintLoad = v) } })
            }
        }
        if (!isEraser) {
            SectionLabel("Dinâmica de cor")
            PillSlider("Variação de matiz", s.hueJitter, pct(s.hueJitter), { v -> onChange { it.copy(hueJitter = v) } })
            PillSlider("Variação de saturação", s.satJitter, pct(s.satJitter), { v -> onChange { it.copy(satJitter = v) } })
            PillSlider("Variação de brilho", s.valJitter, pct(s.valJitter), { v -> onChange { it.copy(valJitter = v) } })
            ToggleRow("Variar uma vez por traço", s.colorJitterPerStroke) { on -> onChange { it.copy(colorJitterPerStroke = on) } }
        }
        PillSlider("Cerdas", s.bristles, pct(s.bristles), { v -> onChange { it.copy(bristles = v) } })
        ToggleRow("Ponta acompanha o traço", s.angleFollowsStroke) { on -> onChange { it.copy(angleFollowsStroke = on) } }
    }
}

@Composable
fun SectionLabel(text: String) {
    BasicText(text, style = Dp.small, modifier = Modifier.padding(top = 4.dp, start = 4.dp))
}

@Composable
fun SmallButton(label: String, modifier: Modifier = Modifier, enabled: Boolean = true, accent: Boolean = false, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    Box(
        modifier.height(40.dp).pressable(enabled, pressedScale = 0.95f) { click() }.clip(RoundedCornerShape(Dp.R.md))
            .then(if (accent && enabled) Modifier.background(Dp.Accent) else Modifier.background(Dp.Track)),
        contentAlignment = Alignment.Center,
    ) {
        BasicText(label, style = Dp.label.copy(color = when { !enabled -> Dp.TextDisabled; accent -> Dp.OnAccent; else -> Dp.Text }))
    }
}

@Composable
fun Chip(text: String, selected: Boolean, onClick: () -> Unit) {
    val click by rememberUpdatedState(onClick)
    Box(
        Modifier.pressable(pressedScale = 0.93f) { click() }.clip(RoundedCornerShape(10.dp))
            .then(if (selected) Modifier.background(Dp.Accent) else Modifier.background(Dp.Track))
            .padding(horizontal = 12.dp, vertical = 7.dp),
    ) { BasicText(text, style = Dp.small.copy(color = if (selected) Dp.OnAccent else Dp.Text)) }
}

// ---------------------------------------------------------------------------- colour

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun ColorPanel(vm: CanvasViewModel, onPick: () -> Unit) {
    val hsv by vm.color.collectAsState()
    val history by vm.colorHistory.collectAsState()
    val rgb = hsv.rgb
    var tab by remember { mutableStateOf(vm.colorTab) }
    // Compact on purpose: the panel stays short so the drawing remains visible above it.
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Box(Modifier.size(34.dp).clip(RoundedCornerShape(10.dp)).background(Color(rgb.toArgb())).border(1.dp, Dp.Hairline, RoundedCornerShape(10.dp)))
            Spacer(Modifier.width(8.dp))
            HexField(rgb) { vm.setColorRgb(it) }
            Spacer(Modifier.width(8.dp))
            Row(Modifier.weight(1f).horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                history.take(8).forEach { c -> Swatch(c, size = 26, onTap = { vm.setColorRgb(Rgb.fromArgb(c)) }) }
            }
            Spacer(Modifier.width(6.dp))
            Box(Modifier.size(36.dp).clip(CircleShape).background(Dp.Track).pointerInput(Unit) { detectTapGestures { onPick() } }, contentAlignment = Alignment.Center) {
                GlyphIcon(Glyph.Picker, Dp.Text, Modifier.size(20.dp))
            }
        }
        Segmented(listOf("Disco", "Clássico", "Valores", "Paletas"), tab, { tab = it; vm.colorTab = it }, Modifier.fillMaxWidth())
        Box(Modifier.fillMaxWidth().height(206.dp)) {
            when (tab) {
                0 -> Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    ColorWheel(hsv, 154) { h, sat -> vm.setColor(hsv.copy(h = h, s = sat, v = if (hsv.v < 0.2f) 1f else hsv.v)) }
                    PillSlider("Brilho", hsv.v, pct(hsv.v), { v -> vm.setColor(vm.color.value.copy(v = v)) },
                        track = Brush.horizontalGradient(listOf(Color.Black, Color(Rgb.fromHsv(hsv.h, hsv.s, 1f).toArgb()))))
                }
                1 -> Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    SatValSquare(hsv, Modifier.fillMaxWidth().height(150.dp)) { sat, v -> vm.setColor(hsv.copy(s = sat, v = v)) }
                    val hues = (0..6).map { Color(Rgb.fromHsv(it * 60f, 1f, 1f).toArgb()) }
                    PillSlider("Matiz", hsv.h / 360f, "${hsv.h.roundToInt()}°", { v -> vm.setHue(v * 360f) }, track = Brush.horizontalGradient(hues))
                }
                2 -> Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    val hues = (0..6).map { Color(Rgb.fromHsv(it * 60f, 1f, 1f).toArgb()) }
                    PillSlider("Matiz", hsv.h / 360f, "${hsv.h.roundToInt()}°", { v -> vm.setHue(v * 360f) }, track = Brush.horizontalGradient(hues))
                    PillSlider("Saturação", hsv.s, pct(hsv.s), { v -> vm.setColor(vm.color.value.copy(s = v)) },
                        track = Brush.horizontalGradient(listOf(Color(Rgb.fromHsv(hsv.h, 0f, hsv.v).toArgb()), Color(Rgb.fromHsv(hsv.h, 1f, hsv.v).toArgb()))))
                    PillSlider("Brilho", hsv.v, pct(hsv.v), { v -> vm.setColor(vm.color.value.copy(v = v)) },
                        track = Brush.horizontalGradient(listOf(Color.Black, Color(Rgb.fromHsv(hsv.h, hsv.s, 1f).toArgb()))))
                    val hsl = hslOf(rgb)
                    BasicText("RGB ${(rgb.r * 255).roundToInt()}, ${(rgb.g * 255).roundToInt()}, ${(rgb.b * 255).roundToInt()}  ·  HSB ${hsv.h.roundToInt()}°, ${pct(hsv.s)}, ${pct(hsv.v)}", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
                    BasicText("HSL ${hsl.first.roundToInt()}°, ${pct(hsl.second)}, ${pct(hsl.third)}", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
                }
                else -> PalettesTab(vm, hsv)
            }
        }
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun PalettesTab(vm: CanvasViewModel, hsv: Hsv) {
    val palette by vm.palette.collectAsState()
    val palIdx by vm.paletteIndex.collectAsState()
    val userIdx = vm.builtInPalettes.size
    Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            vm.builtInPalettes.forEachIndexed { i, (name, _) -> Chip(name, selected = i == palIdx) { vm.selectPalette(i) } }
            Chip("Minha paleta", selected = palIdx >= userIdx) { vm.selectPalette(userIdx) }
        }
        if (palIdx < userIdx) {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                vm.builtInPalettes[palIdx].second.forEach { c -> Swatch(c, onTap = { vm.setColorRgb(Rgb.fromArgb(c)) }) }
            }
        } else {
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                palette.forEach { c -> Swatch(c, onTap = { vm.setColorRgb(Rgb.fromArgb(c)) }, onLongPress = { vm.removeFromPalette(c) }) }
                Box(Modifier.size(32.dp).clip(RoundedCornerShape(9.dp)).border(1.dp, Dp.Hairline, RoundedCornerShape(9.dp))
                    .pointerInput(Unit) { detectTapGestures { vm.addToPalette() } }, contentAlignment = Alignment.Center) {
                    GlyphIcon(Glyph.Plus, Dp.TextMuted, Modifier.size(18.dp))
                }
            }
            BasicText("+ guarda a cor atual · segure uma cor para remover", style = Dp.small.copy(color = Dp.TextDisabled))
        }
        SectionLabel("Harmonias")
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            HarmonyGroup("Complementar", listOf(hsv.h + 180f), hsv) { vm.setColor(it) }
            HarmonyGroup("Análogas", listOf(hsv.h - 30f, hsv.h + 30f), hsv) { vm.setColor(it) }
            HarmonyGroup("Tríade", listOf(hsv.h + 120f, hsv.h + 240f), hsv) { vm.setColor(it) }
        }
    }
}

private fun hslOf(c: Rgb): Triple<Float, Float, Float> {
    val mx = maxOf(c.r, c.g, c.b); val mn = minOf(c.r, c.g, c.b)
    val l = (mx + mn) / 2f
    val d = mx - mn
    if (d < 1e-6f) return Triple(0f, 0f, l)
    val sat = d / (1f - kotlin.math.abs(2f * l - 1f))
    val h = when (mx) {
        c.r -> 60f * (((c.g - c.b) / d) % 6f)
        c.g -> 60f * ((c.b - c.r) / d + 2f)
        else -> 60f * ((c.r - c.g) / d + 4f)
    }.let { if (it < 0) it + 360f else it }
    return Triple(h, sat.coerceIn(0f, 1f), l)
}

/** Hue around the circle, saturation from the centre out (brightness on its own slider). */
@Composable
private fun ColorWheel(hsv: Hsv, sizeDp: Int = 220, onChange: (Float, Float) -> Unit) {
    val cb by rememberUpdatedState(onChange)
    Box(Modifier.fillMaxWidth(), contentAlignment = Alignment.Center) {
        androidx.compose.foundation.Canvas(
            Modifier.size(sizeDp.dp).pointerInput(Unit) {
                fun pick(o: androidx.compose.ui.geometry.Offset) {
                    val cx = size.width / 2f; val cy = size.height / 2f
                    val dx = o.x - cx; val dy = o.y - cy
                    val r = kotlin.math.sqrt(dx * dx + dy * dy) / (minOf(cx, cy))
                    var h = Math.toDegrees(kotlin.math.atan2(dy.toDouble(), dx.toDouble())).toFloat()
                    if (h < 0) h += 360f
                    cb(h, r.coerceIn(0f, 1f))
                }
                awaitEachGesture {
                    val down = awaitFirstDown(); pick(down.position); down.consume()
                    while (true) {
                        val ev = awaitPointerEvent()
                        val ch = ev.changes.firstOrNull() ?: break
                        if (!ch.pressed) break
                        pick(ch.position); ch.consume()
                    }
                }
            },
        ) {
            val r = size.minDimension / 2f
            val sweep = (0..12).map { Color(Rgb.fromHsv(it * 30f, 1f, hsv.v).toArgb()) }
            drawCircle(Brush.sweepGradient(sweep, center), r)
            val grey = Color(Rgb.fromHsv(0f, 0f, hsv.v).toArgb())
            drawCircle(Brush.radialGradient(listOf(grey, grey.copy(alpha = 0f)), center, r), r)
            val a = Math.toRadians(hsv.h.toDouble())
            val p = androidx.compose.ui.geometry.Offset(center.x + (kotlin.math.cos(a) * hsv.s * r).toFloat(), center.y + (kotlin.math.sin(a) * hsv.s * r).toFloat())
            drawCircle(Color.Black.copy(alpha = 0.5f), 11.dp.toPx(), p, style = androidx.compose.ui.graphics.drawscope.Stroke(4.dp.toPx()))
            drawCircle(Color.White, 11.dp.toPx(), p, style = androidx.compose.ui.graphics.drawscope.Stroke(2.dp.toPx()))
        }
    }
}

@Composable
private fun HarmonyGroup(label: String, hues: List<Float>, base: Hsv, onPick: (Hsv) -> Unit) {
    Column(horizontalAlignment = Alignment.CenterHorizontally) {
        Row(horizontalArrangement = Arrangement.spacedBy(4.dp)) {
            hues.forEach { h ->
                val c = base.copy(h = ((h % 360f) + 360f) % 360f)
                Swatch(c.rgb.toArgb(), size = 28, onTap = { onPick(c) })
            }
        }
        BasicText(label, style = Dp.small.copy(color = Dp.TextDisabled))
    }
}

@Composable
private fun Swatch(argb: Int, size: Int = 32, onTap: () -> Unit, onLongPress: (() -> Unit)? = null) {
    val tap by rememberUpdatedState(onTap)
    val long by rememberUpdatedState(onLongPress)
    Box(
        Modifier.size(size.dp).clip(RoundedCornerShape(9.dp)).background(Color(argb))
            .border(1.dp, Dp.Hairline, RoundedCornerShape(9.dp))
            .pointerInput(argb) { detectTapGestures(onTap = { tap() }, onLongPress = { long?.invoke() }) },
    )
}

@Composable
private fun SatValSquare(hsv: Hsv, modifier: Modifier = Modifier.fillMaxWidth().aspectRatio(1.9f), onChange: (Float, Float) -> Unit) {
    val change by rememberUpdatedState(onChange)
    val pure = Color(Rgb.fromHsv(hsv.h, 1f, 1f).toArgb())
    Box(
        modifier.clip(RoundedCornerShape(14.dp))
            .pointerInput(Unit) {
                fun set(o: Offset) = change((o.x / size.width).coerceIn(0f, 1f), 1f - (o.y / size.height).coerceIn(0f, 1f))
                detectTapGestures { set(it) }
            }
            .pointerInput(Unit) {
                fun set(o: Offset) = change((o.x / size.width).coerceIn(0f, 1f), 1f - (o.y / size.height).coerceIn(0f, 1f))
                detectDragGestures(onDragStart = { set(it) }) { c, _ -> c.consume(); set(c.position) }
            },
    ) {
        Canvas(Modifier.fillMaxSize()) {
            drawRect(Brush.horizontalGradient(listOf(Color.White, pure)))
            drawRect(Brush.verticalGradient(listOf(Color.Transparent, Color.Black)))
            val c = Offset(hsv.s * size.width, (1 - hsv.v) * size.height)
            drawCircle(Color.Black.copy(alpha = 0.4f), 11.dp.toPx(), c, style = Stroke(4.dp.toPx()))
            drawCircle(Color.White, 10.dp.toPx(), c, style = Stroke(2.5.dp.toPx()))
        }
    }
}

@Composable
private fun HexField(rgb: Rgb, onValid: (Rgb) -> Unit) {
    var text by remember { mutableStateOf(rgb.hex()) }
    var editing by remember { mutableStateOf(false) }
    LaunchedEffect(rgb) { if (!editing) text = rgb.hex() }
    val valid = Rgb.parseHex(text) != null
    BasicTextField(
        value = text,
        onValueChange = { t ->
            editing = true
            text = t.take(7).uppercase()
            Rgb.parseHex(text)?.let(onValid)
        },
        singleLine = true,
        textStyle = Dp.title.copy(color = if (valid) Dp.Text else Dp.Danger),
        cursorBrush = SolidColor(Dp.Accent),
        keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
        keyboardActions = KeyboardActions(onDone = { editing = false; text = rgb.hex() }),
        modifier = Modifier.width(110.dp).clip(RoundedCornerShape(10.dp)).background(Dp.Track).padding(horizontal = 10.dp, vertical = 9.dp),
    )
}

// ---------------------------------------------------------------------------- layers

@Composable
fun LayersPanel(vm: CanvasViewModel, onImport: () -> Unit) {
    val layers by vm.layers.collectAsState()
    val thumbs by vm.thumbnails.collectAsState()
    val state by vm.state.collectAsState()
    var expanded by remember { mutableStateOf<Int?>(null) }
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Row(verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                BasicText("Camadas", style = Dp.title)
                BasicText("${layers.size} de 100", style = Dp.small)
            }
            ToolButton(Glyph.Image, onImport)
            ToolButton(Glyph.Plus, { vm.newLayer() }, enabled = layers.size < 100)
        }
        val byId = layers.associateBy { it.id }
        fun hidden(l: LayerInfo): Boolean {  // inside a collapsed group?
            var p = l.parent
            var guard = 0
            while (p != 0 && guard++ < 32) {
                val g = byId[p] ?: return false
                if (g.collapsed) return true
                p = g.parent
            }
            return false
        }
        Column(Modifier.heightIn(max = 420.dp).verticalScroll(rememberScrollState()), verticalArrangement = Arrangement.spacedBy(4.dp)) {
            layers.forEachIndexed { i, l ->
                if (hidden(l)) return@forEachIndexed
                LayerRow(l, thumbs[l.id], expanded == l.id,
                    onTap = { vm.selectLayer(l.id) },
                    onEye = { vm.setLayerVisible(l.id, !l.visible) },
                    onMore = { expanded = if (expanded == l.id) null else l.id; vm.selectLayer(l.id) },
                    onToggleGroup = { vm.toggleCollapsed(l) })
                if (expanded == l.id) LayerOptions(vm, l, isTop = i == 0, isBottom = i == layers.size - 1, paintingMask = state.paintingMask)
            }
        }
    }
}

@Composable
private fun LayerRow(
    l: LayerInfo, thumb: ImageBitmap?, expanded: Boolean, onTap: () -> Unit, onEye: () -> Unit, onMore: () -> Unit,
    onToggleGroup: () -> Unit,
) {
    val tap by rememberUpdatedState(onTap)
    val toggle by rememberUpdatedState(onToggleGroup)
    Row(
        Modifier.fillMaxWidth().height(60.dp).clip(RoundedCornerShape(14.dp))
            .background(if (l.active) Dp.AccentSoft else Color.Transparent)
            .pointerInput(l.id) { detectTapGestures { tap() } }
            .padding(start = (8 + l.depth * 18 + if (l.clipped) 14 else 0).dp, end = 4.dp),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (l.isGroup) {
            Box(Modifier.size(28.dp).pointerInput(l.id) { detectTapGestures { toggle() } }, contentAlignment = Alignment.Center) {
                GlyphIcon(if (l.collapsed) Glyph.ChevronRight else Glyph.ChevronDown, Dp.TextMuted, Modifier.size(18.dp))
            }
        }
        if (l.clipped) GlyphIcon(Glyph.Clip, Dp.TextMuted, Modifier.size(16.dp))
        Box(Modifier.size(46.dp).clip(RoundedCornerShape(8.dp)).border(1.dp, Dp.Hairline, RoundedCornerShape(8.dp))) {
            Checker(Modifier.fillMaxSize())
            Box(Modifier.fillMaxSize().background(Color.White.copy(alpha = 0.06f)))
            if (thumb != null) Image(thumb, null, Modifier.fillMaxSize(), contentScale = ContentScale.Fit)
            if (l.isGroup) Box(Modifier.align(Alignment.BottomEnd).padding(2.dp).clip(RoundedCornerShape(5.dp)).background(Dp.Surface).padding(2.dp)) {
                GlyphIcon(Glyph.Folder, Dp.Text, Modifier.size(14.dp))
            }
        }
        Spacer(Modifier.width(10.dp))
        Column(Modifier.weight(1f)) {
            BasicText(l.name, style = Dp.label.copy(color = if (l.visible) Dp.Text else Dp.TextMuted), maxLines = 1)
            val info = buildList {
                if (l.blend != BlendMode.Normal) add(l.blend.label)
                if (l.opacity < 0.999f) add(pct(l.opacity))
                if (l.isGroup) add(if (l.collapsed) "grupo · recolhido" else "grupo")
                if (l.hasMask) add("máscara")
                if (l.alphaLock) add("transparência bloqueada")
            }.joinToString(" · ")
            if (info.isNotEmpty()) BasicText(info, style = Dp.small, maxLines = 1)
        }
        Box(Modifier.size(40.dp).pointerInput(l.id) { detectTapGestures { onEye() } }, contentAlignment = Alignment.Center) {
            GlyphIcon(if (l.visible) Glyph.Eye else Glyph.EyeOff, if (l.visible) Dp.Text else Dp.TextMuted)
        }
        Box(Modifier.size(40.dp).pointerInput(l.id) { detectTapGestures { onMore() } }, contentAlignment = Alignment.Center) {
            GlyphIcon(Glyph.More, if (expanded) Dp.Accent else Dp.Text)
        }
    }
}

@Composable
private fun LayerOptions(vm: CanvasViewModel, l: LayerInfo, isTop: Boolean, isBottom: Boolean, paintingMask: Boolean) {
    var renaming by remember(l.id) { mutableStateOf(false) }
    var name by remember(l.id) { mutableStateOf(l.name) }
    Column(
        Modifier.fillMaxWidth().clip(RoundedCornerShape(14.dp)).background(Dp.Track).padding(10.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp),
    ) {
        if (renaming) {
            BasicTextField(
                value = name, onValueChange = { name = it.take(64) }, singleLine = true,
                textStyle = Dp.label, cursorBrush = SolidColor(Dp.Accent),
                keyboardOptions = KeyboardOptions(imeAction = ImeAction.Done),
                keyboardActions = KeyboardActions(onDone = { vm.renameLayer(l.id, name); renaming = false }),
                modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(10.dp)).background(Dp.SurfaceRaised).padding(12.dp),
            )
        }
        PillSlider("Opacidade", l.opacity, pct(l.opacity), { v -> vm.setLayerOpacity(l.id, v) })
        Row(Modifier.horizontalScroll(rememberScrollState()), horizontalArrangement = Arrangement.spacedBy(6.dp)) {
            BLEND_MENU.forEach { m -> Chip(m.label, selected = l.blend == m) { vm.setLayerBlend(l.id, m) } }
        }
        if (l.isGroup) {
            Row(Modifier.horizontalScroll(rememberScrollState())) {
                IconAction(Glyph.Check, "Renomear") { if (renaming) { vm.renameLayer(l.id, name); renaming = false } else { name = l.name; renaming = true } }
                IconAction(Glyph.Copy, "Duplicar") { vm.duplicateLayer(l.id) }
                IconAction(Glyph.Up, "Subir", enabled = !isTop) { vm.moveLayer(l.id, up = true) }
                IconAction(Glyph.Down, "Descer") { vm.moveLayer(l.id, up = false) }
                IconAction(Glyph.Merge, "Achatar") { vm.flattenGroup(l.id) }
                IconAction(Glyph.Folder, "Desagrupar") { vm.ungroup(l.id) }
                IconAction(Glyph.Trash, "Excluir", danger = true) { vm.deleteLayer(l.id) }
            }
            BasicText("Excluir um grupo apaga tudo o que está dentro dele (dá para desfazer).", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
            return@Column
        }
        ToggleRow("Bloquear transparência", l.alphaLock) { vm.setLayerAlphaLock(l.id, it) }
        if (!isBottom) ToggleRow("Máscara de recorte (usar camada de baixo)", l.clipped) { vm.setLayerClipped(l.id, it) }
        if (l.hasMask) {
            ToggleRow("Pintar na máscara", paintingMask && l.active) { vm.setPaintMask(it) }
            BasicText("Na máscara, preto esconde e branco revela; a borracha revela.", style = Dp.small, modifier = Modifier.padding(start = 4.dp))
        }
        Row(Modifier.horizontalScroll(rememberScrollState())) {
            IconAction(Glyph.Check, "Renomear") { if (renaming) { vm.renameLayer(l.id, name); renaming = false } else { name = l.name; renaming = true } }
            IconAction(Glyph.Copy, "Duplicar") { vm.duplicateLayer(l.id) }
            IconAction(Glyph.Group, "Agrupar") { vm.newGroup(l.id) }
            IconAction(Glyph.Merge, "Mesclar", enabled = !isBottom) { vm.mergeDown(l.id) }
            IconAction(Glyph.Up, "Subir", enabled = !isTop || l.parent != 0) { vm.moveLayer(l.id, up = true) }
            IconAction(Glyph.Down, "Descer", enabled = !isBottom || l.parent != 0) { vm.moveLayer(l.id, up = false) }
            if (l.hasMask) {
                IconAction(Glyph.Mask, "Aplicar") { vm.applyMask(l.id) }
                IconAction(Glyph.Close, "Sem másc.") { vm.deleteMask(l.id) }
            } else {
                IconAction(Glyph.Mask, "Máscara") { vm.addMask(l.id) }
            }
            IconAction(Glyph.Eraser, "Limpar") { vm.clearLayer(l.id) }
            IconAction(Glyph.Trash, "Excluir", danger = true) { vm.deleteLayer(l.id) }
        }
    }
}
