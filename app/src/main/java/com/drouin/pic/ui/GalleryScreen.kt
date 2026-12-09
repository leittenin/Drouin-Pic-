package com.drouin.pic.ui

import android.graphics.BitmapFactory
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.fadeIn
import androidx.compose.animation.fadeOut
import androidx.compose.animation.slideInVertically
import androidx.compose.animation.slideOutVertically
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.gestures.detectTapGestures
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.BoxWithConstraints
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBarsPadding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicText
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.sp
import androidx.compose.ui.graphics.graphicsLayer
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.graphics.asImageBitmap
import androidx.compose.ui.input.pointer.pointerInput
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import com.drouin.pic.CanvasViewModel
import com.drouin.pic.ProjectMeta
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private data class CanvasPreset(val label: String, val w: Int, val h: Int, val dpi: Int)

private val PRESETS = listOf(
    CanvasPreset("Quadrado", 3000, 3000, 300),
    CanvasPreset("A4 (300 ppp)", 2480, 3508, 300),
    CanvasPreset("A5 (300 ppp)", 1748, 2480, 300),
    CanvasPreset("Retrato rede social", 1080, 1350, 72),
    CanvasPreset("Full HD", 1920, 1080, 72),
    CanvasPreset("4K", 3840, 2160, 72),
    CanvasPreset("Quadrinho (página)", 2650, 4100, 400),
    CanvasPreset("Tela grande", 6000, 4000, 300),
)

/** Project gallery: every drawing with its thumbnail, plus creating and importing. */
@Composable
fun GalleryScreen(vm: CanvasViewModel) {
    val projects by vm.projects.collectAsState()
    val busy by vm.busy.collectAsState()
    val message by vm.message.collectAsState()
    var creating by remember { mutableStateOf(false) }
    var menuFor by remember { mutableStateOf<ProjectMeta?>(null) }
    val importLauncher = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) vm.importProject(uri)
    }

    Box(Modifier.fillMaxSize().background(Dp.Workspace).background(Dp.Backdrop)) {
        Column(Modifier.fillMaxSize().statusBarsPadding().padding(horizontal = 16.dp)) {
            Row(Modifier.fillMaxWidth().padding(top = 18.dp, bottom = 14.dp), verticalAlignment = Alignment.CenterVertically) {
                Column(Modifier.weight(1f)) {
                    Row(verticalAlignment = Alignment.Bottom) {
                        BasicText("Drouin", style = Dp.display.copy(fontSize = 26.sp))
                        BasicText(" Pic", style = Dp.display.copy(fontSize = 26.sp, brush = Dp.AccentGradientH))
                    }
                    BasicText(if (projects.isEmpty()) "Seu estúdio de desenho" else "${projects.size} desenho" + if (projects.size == 1) "" else "s", style = Dp.small)
                }
                SmallButton("Importar", Modifier.width(96.dp)) { importLauncher.launch(arrayOf("*/*")) }
            }
            BoxWithConstraints(Modifier.fillMaxSize()) {
                val cols = (maxWidth / 170.dp).toInt().coerceIn(2, 6)
                // "New drawing" is always the first tile, then the drawings, newest first.
                val tiles: List<ProjectMeta?> = listOf<ProjectMeta?>(null) + projects
                Column(Modifier.fillMaxSize().verticalScroll(rememberScrollState()).navigationBarsPadding(), verticalArrangement = Arrangement.spacedBy(14.dp)) {
                    tiles.chunked(cols).forEachIndexed { r, row ->
                        Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                            row.forEachIndexed { c, p ->
                                val order = r * cols + c
                                Entrance(order, Modifier.weight(1f)) {
                                    if (p == null) NewTile { creating = true }
                                    else ProjectCard(vm, p, Modifier, onOpen = { vm.openProject(p) }, onMenu = { menuFor = p })
                                }
                            }
                            repeat(cols - row.size) { Spacer(Modifier.weight(1f)) }
                        }
                    }
                    if (projects.isEmpty()) {
                        Column(Modifier.fillMaxWidth().padding(top = 28.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                            Logo()
                            Spacer(Modifier.height(12.dp))
                            BasicText("Toque em \"Nova tela\" para começar.", style = Dp.small)
                        }
                    }
                    Spacer(Modifier.height(24.dp))
                }
            }
        }

        if (creating) NewCanvasSheet(vm) { creating = false }
        menuFor?.let { p -> ProjectMenu(vm, p) { menuFor = null } }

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
        message?.let { msg ->
            Box(
                Modifier.align(Alignment.BottomCenter).navigationBarsPadding().padding(16.dp)
                    .clip(RoundedCornerShape(16.dp)).background(Dp.SurfaceRaised)
                    .pointerInput(Unit) { detectTapGestures { vm.dismissMessage() } }.padding(16.dp),
            ) { BasicText(msg, style = Dp.label) }
        }
    }
}

/** Tiles appear one after another: a short rise and fade, staggered by position. */
@Composable
private fun Entrance(order: Int, modifier: Modifier, content: @Composable () -> Unit) {
    val anim = remember { androidx.compose.animation.core.Animatable(0f) }
    androidx.compose.runtime.LaunchedEffect(Unit) {
        kotlinx.coroutines.delay(40L * order.coerceAtMost(12))
        anim.animateTo(1f, androidx.compose.animation.core.spring(dampingRatio = 0.75f, stiffness = 300f))
    }
    Box(modifier.graphicsLayer {
        alpha = anim.value.coerceIn(0f, 1f)
        translationY = (1f - anim.value) * 40f
        val k = 0.92f + 0.08f * anim.value
        scaleX = k; scaleY = k
    }) { content() }
}

/** The "new drawing" tile: aurora gradient with a plus. */
@Composable
private fun NewTile(onClick: () -> Unit) {
    Column(Modifier.pressable(pressedScale = 0.95f, onClick = onClick)) {
        Box(
            Modifier.fillMaxWidth().aspectRatio(1f).clip(RoundedCornerShape(Dp.R.lg)).background(Dp.AccentGradient),
            contentAlignment = Alignment.Center,
        ) {
            Box(Modifier.size(54.dp).clip(androidx.compose.foundation.shape.CircleShape).background(Color(0x33FFFFFF)), contentAlignment = Alignment.Center) {
                GlyphIcon(Glyph.Plus, Color.White)
            }
        }
        Column(Modifier.padding(top = 6.dp, start = 2.dp)) {
            BasicText("Nova tela", style = Dp.label)
            BasicText("tamanho à sua escolha", style = Dp.small)
        }
    }
}

@Composable
private fun ProjectCard(vm: CanvasViewModel, p: ProjectMeta, modifier: Modifier, onOpen: () -> Unit, onMenu: () -> Unit) {
    val file = vm.store.thumb(p.id)
    // Decoded off the main thread, so a long gallery scrolls smoothly.
    val thumb by androidx.compose.runtime.produceState<androidx.compose.ui.graphics.ImageBitmap?>(null, p.id, p.modified) {
        value = kotlinx.coroutines.withContext(kotlinx.coroutines.Dispatchers.IO) {
            if (file.exists()) runCatching { BitmapFactory.decodeFile(file.absolutePath)?.asImageBitmap() }.getOrNull() else null
        }
    }
    Column(modifier.pressable(pressedScale = 0.96f, onLongPress = onMenu, onClick = onOpen)) {
        Box(
            Modifier.fillMaxWidth().aspectRatio(1f).clip(RoundedCornerShape(Dp.R.lg)).background(Dp.SurfaceSunken)
                .border(1.dp, Dp.GlassEdge, RoundedCornerShape(Dp.R.lg)),
            contentAlignment = Alignment.Center,
        ) {
            val t = thumb
            if (t != null) Image(t, p.name, Modifier.fillMaxSize().padding(8.dp), contentScale = ContentScale.Fit)
            else BasicText("${p.width} × ${p.height}", style = Dp.small)
        }
        Row(Modifier.padding(top = 6.dp, start = 2.dp), verticalAlignment = Alignment.CenterVertically) {
            Column(Modifier.weight(1f)) {
                BasicText(p.name, style = Dp.label, maxLines = 1)
                BasicText("${p.width}×${p.height} · ${SimpleDateFormat("dd/MM HH:mm", Locale("pt", "BR")).format(Date(p.modified))}", style = Dp.small, maxLines = 1)
            }
            Box(Modifier.size(34.dp).pressable(onClick = onMenu), contentAlignment = Alignment.Center) { GlyphIcon(Glyph.More, Dp.TextMuted) }
        }
    }
}

@Composable
private fun Sheet(onDismiss: () -> Unit, content: @Composable () -> Unit) {
    Box(Modifier.fillMaxSize().background(Dp.Scrim).pointerInput(Unit) { detectTapGestures { onDismiss() } }, contentAlignment = Alignment.BottomCenter) {
        AnimatedVisibility(true, enter = fadeIn() + slideInVertically { it / 3 }, exit = fadeOut() + slideOutVertically { it / 3 }) {
            Box(
                Modifier.navigationBarsPadding().padding(12.dp).widthIn(max = 480.dp).fillMaxWidth()
                    .glass(RoundedCornerShape(Dp.R.lg))
                    .pointerInput(Unit) { detectTapGestures { } }  // taps inside don't dismiss
                    .padding(16.dp),
            ) { content() }
        }
    }
}

@Composable
private fun NewCanvasSheet(vm: CanvasViewModel, onDone: () -> Unit) {
    var name by remember { mutableStateOf("Sem título") }
    var w by remember { mutableStateOf("3000") }
    var h by remember { mutableStateOf("3000") }
    var dpi by remember { mutableStateOf("300") }
    val wi = w.toIntOrNull() ?: 0
    val hi = h.toIntOrNull() ?: 0
    val px = wi.toLong() * hi
    val valid = wi in 16..16384 && hi in 16..16384 && px <= vm.maxCanvasPixels && (dpi.toIntOrNull() ?: 0) in 36..1200
    Sheet(onDone) {
        Column(verticalArrangement = Arrangement.spacedBy(10.dp)) {
            BasicText("Nova tela", style = Dp.title)
            Field("Nome", name) { name = it.take(60) }
            BasicText("Tamanhos prontos", style = Dp.small)
            Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                PRESETS.chunked(2).forEach { row ->
                    Row(horizontalArrangement = Arrangement.spacedBy(6.dp)) {
                        row.forEach { p ->
                            val sel = wi == p.w && hi == p.h
                            val fits = p.w.toLong() * p.h <= vm.maxCanvasPixels
                            Column(
                                Modifier.weight(1f).pressable(enabled = fits, pressedScale = 0.96f) { w = p.w.toString(); h = p.h.toString(); dpi = p.dpi.toString() }
                                    .clip(RoundedCornerShape(Dp.R.sm)).background(if (sel) Dp.AccentSoft else Dp.Track).padding(10.dp),
                            ) {
                                BasicText(p.label, style = Dp.label.copy(color = if (fits) Dp.Text else Dp.TextDisabled))
                                BasicText("${p.w} × ${p.h} · ${p.dpi} ppp", style = Dp.small)
                            }
                        }
                    }
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                Field("Largura (px)", w, Modifier.weight(1f), numeric = true) { w = it.filter(Char::isDigit).take(5) }
                Field("Altura (px)", h, Modifier.weight(1f), numeric = true) { h = it.filter(Char::isDigit).take(5) }
                Field("ppp", dpi, Modifier.width(80.dp), numeric = true) { dpi = it.filter(Char::isDigit).take(4) }
            }
            BasicText(
                if (px > vm.maxCanvasPixels) "Grande demais para este aparelho (máx. ${vm.maxCanvasPixels / 1_000_000} megapixels)."
                else "Até ${vm.maxCanvasPixels / 1_000_000} megapixels neste aparelho.",
                style = Dp.small.copy(color = if (px > vm.maxCanvasPixels) Dp.Danger else Dp.TextMuted),
            )
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                SmallButton("Cancelar", Modifier.weight(1f)) { onDone() }
                SmallButton("Criar", Modifier.weight(1f), enabled = valid, accent = true) {
                    vm.createProject(name, wi, hi, dpi.toInt()); onDone()
                }
            }
        }
    }
}

@Composable
private fun ProjectMenu(vm: CanvasViewModel, p: ProjectMeta, onDone: () -> Unit) {
    var renaming by remember { mutableStateOf(false) }
    var confirmDelete by remember { mutableStateOf(false) }
    var name by remember { mutableStateOf(p.name) }
    Sheet(onDone) {
        Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
            BasicText(p.name, style = Dp.title)
            BasicText("${p.width} × ${p.height} px · ${p.dpi} ppp", style = Dp.small)
            if (renaming) {
                Field("Novo nome", name) { name = it.take(60) }
                SmallButton("Salvar nome", Modifier.fillMaxWidth(), accent = true) { vm.renameProject(p.id, name); onDone() }
            } else {
                ActionRow("Abrir") { onDone(); vm.openProject(p) }
                ActionRow("Renomear") { renaming = true }
                ActionRow("Duplicar") { vm.duplicateProject(p.id); onDone() }
                if (!confirmDelete) ActionRow("Excluir…") { confirmDelete = true }
                else SmallButton("Excluir definitivamente", Modifier.fillMaxWidth(), accent = true) { vm.deleteProject(p.id); onDone() }
            }
        }
    }
}

@Composable
fun Field(label: String, value: String, modifier: Modifier = Modifier, numeric: Boolean = false, onChange: (String) -> Unit) {
    Column(modifier) {
        BasicText(label, style = Dp.small)
        Spacer(Modifier.height(4.dp))
        BasicTextField(
            value = value, onValueChange = onChange, singleLine = true,
            textStyle = Dp.label, cursorBrush = SolidColor(Dp.Accent),
            keyboardOptions = KeyboardOptions(keyboardType = if (numeric) KeyboardType.Number else KeyboardType.Text),
            modifier = Modifier.fillMaxWidth().clip(RoundedCornerShape(Dp.R.sm)).background(Dp.Track).padding(12.dp),
        )
    }
}
