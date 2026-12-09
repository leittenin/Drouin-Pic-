package com.drouin.pic.engine

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

data class BrushPreset(
    val id: String,
    val name: String,
    val category: String,
    val settings: BrushSettings,
    val custom: Boolean = false,
)

/**
 * Built-in brushes (original presets tuned for this engine) plus the user's own,
 * stored as JSON in the app's private folder.
 *
 * Categories only list what the engine renders well. Oil brushes use the wet engine
 * (colour pickup, paint load, bristles); watercolour (pigment flow/diffusion) is not done yet.
 */
class BrushLibrary(private val file: File) {

    val builtIn: List<BrushPreset> = listOf(
        // Esboço — granulado, opacidade pela pressão, pontas levemente afinadas
        BrushPreset("graf-hb", "Lápis HB", CAT_SKETCH, BrushSettings(
            size = 5f, opacity = 0.85f, hardness = 0.85f, pressureSize = 0.35f, pressureOpacity = 0.75f,
            grain = 0.55f, grainScale = 0.5f, tiltRoundness = 0.7f, stabilization = 0.08f, spacing = 0.06f,
            taperStart = 30f, taperEnd = 24f, taperMin = 0.35f, fingerPressure = 0.75f)),
        BrushPreset("graf-6b", "Grafite 6B", CAT_SKETCH, BrushSettings(
            size = 16f, opacity = 0.95f, hardness = 0.7f, roundness = 0.75f, angleJitter = 0.25f, pressureSize = 0.4f,
            pressureOpacity = 0.85f, grain = 0.8f, grainScale = 0.9f, tiltRoundness = 0.9f, stabilization = 0.08f,
            spacing = 0.05f, taperStart = 40f, taperEnd = 30f, taperMin = 0.3f, fingerPressure = 0.8f)),
        BrushPreset("lapis-cor", "Lápis de cor", CAT_SKETCH, BrushSettings(
            size = 11f, opacity = 0.8f, flow = 0.6f, hardness = 0.8f, pressureSize = 0.3f, pressureOpacity = 0.75f,
            grain = 0.65f, grainScale = 0.7f, tiltRoundness = 0.6f, stabilization = 0.08f, spacing = 0.06f,
            taperStart = 25f, taperEnd = 20f, taperMin = 0.4f)),
        BrushPreset("esboco-solto", "Esboço solto", CAT_SKETCH, BrushSettings(
            size = 3.5f, opacity = 0.55f, hardness = 0.75f, pressureSize = 0.5f, pressureOpacity = 0.6f, grain = 0.3f,
            grainScale = 0.5f, stabilization = 0.04f, spacing = 0.08f, taperStart = 60f, taperEnd = 60f, taperMin = 0.05f,
            fingerPressure = 0.8f)),
        // Tinta — traço limpo; a maioria afina na entrada e na saída
        BrushPreset("caneta-fina", "Caneta fina", CAT_INK, BrushSettings(
            size = 4f, hardness = 1f, pressureSize = 0.5f, stabilization = 0.35f, tiltRoundness = 0f, spacing = 0.06f,
            taperStart = 40f, taperEnd = 40f, taperMin = 0.25f)),
        BrushPreset("caneta-tec", "Caneta técnica", CAT_INK, BrushSettings(
            size = 6f, hardness = 1f, pressureSize = 0f, stabilization = 0.4f, tiltRoundness = 0f, spacing = 0.06f,
            fingerPressure = 0f)),
        BrushPreset("nanquim", "Nanquim", CAT_INK, BrushSettings(
            size = 18f, hardness = 0.97f, pressureSize = 1f, velocitySize = 0.5f, stabilization = 0.3f,
            tiltRoundness = 0f, spacing = 0.05f, taperStart = 90f, taperEnd = 120f, taperMin = 0.05f, fingerPressure = 0.9f)),
        BrushPreset("brush-pen", "Pincel de tinta", CAT_INK, BrushSettings(
            size = 28f, hardness = 0.95f, roundness = 0.7f, angle = 30f, pressureSize = 0.9f, velocitySize = 0.3f,
            stabilization = 0.25f, tiltRoundness = 0f, spacing = 0.04f, taperStart = 120f, taperEnd = 160f,
            taperMin = 0.04f, fingerPressure = 1f)),
        BrushPreset("caligrafica", "Caligráfica", CAT_INK, BrushSettings(
            size = 26f, roundness = 0.15f, angle = 45f, hardness = 0.95f, pressureSize = 0.6f, stabilization = 0.2f,
            tiltRoundness = 0f, spacing = 0.04f, taperStart = 20f, taperEnd = 30f, taperMin = 0.3f)),
        // Pintura
        BrushPreset("macio", "Redondo macio", CAT_PAINT, BrushSettings(
            size = 60f, hardness = 0.2f, flow = 0.5f, pressureSize = 0.4f, pressureOpacity = 0.6f, spacing = 0.08f)),
        BrushPreset("firme", "Redondo firme", CAT_PAINT, BrushSettings(
            size = 40f, hardness = 0.85f, pressureSize = 0.5f, pressureOpacity = 0.4f, spacing = 0.06f,
            taperStart = 30f, taperEnd = 40f, taperMin = 0.3f)),
        BrushPreset("guache", "Guache", CAT_PAINT, BrushSettings(
            size = 36f, hardness = 0.95f, flow = 0.85f, roundness = 0.8f, angleFollowsStroke = true, grain = 0.25f,
            grainScale = 1.2f, bristles = 0.25f, wetMix = 0.15f, pressureSize = 0.5f, pressureOpacity = 0.3f,
            spacing = 0.04f, tiltRoundness = 0f, taperStart = 40f, taperEnd = 50f, taperMin = 0.3f)),
        BrushPreset("pincel-seco", "Pincel seco", CAT_PAINT, BrushSettings(
            size = 44f, hardness = 0.9f, roundness = 0.45f, angleFollowsStroke = true, angle = 90f, bristles = 0.9f,
            grain = 0.6f, grainScale = 1.4f, opacityJitter = 0.25f, paintLoad = 0.55f, pressureSize = 0.3f,
            pressureOpacity = 0.5f, spacing = 0.04f, tiltRoundness = 0f)),
        BrushPreset("marcador", "Marcador", CAT_PAINT, BrushSettings(
            size = 30f, opacity = 0.5f, roundness = 0.4f, angle = 30f, hardness = 0.9f, pressureSize = 0f,
            tiltRoundness = 0f, spacing = 0.04f, fingerPressure = 0f)),
        BrushPreset("aerografo", "Aerógrafo", CAT_PAINT, BrushSettings(
            size = 160f, hardness = 0f, flow = 0.08f, pressureSize = 0.2f, pressureOpacity = 0.8f, spacing = 0.05f,
            tiltRoundness = 0f, stabilization = 0.1f)),
        // Óleo (tinta úmida: o pincel pega a cor da tela)
        BrushPreset("oleo-redondo", "Óleo redondo", CAT_OIL, BrushSettings(
            size = 40f, hardness = 0.8f, wetMix = 0.45f, paintLoad = 0.85f, bristles = 0.6f, angleFollowsStroke = true,
            grain = 0.15f, pressureSize = 0.5f, pressureOpacity = 0.3f, spacing = 0.05f, stabilization = 0.15f,
            tiltRoundness = 0f, taperEnd = 40f, taperMin = 0.4f)),
        BrushPreset("oleo-chato", "Óleo chato", CAT_OIL, BrushSettings(
            size = 50f, hardness = 0.85f, roundness = 0.3f, angle = 90f, angleFollowsStroke = true, bristles = 0.8f,
            wetMix = 0.5f, paintLoad = 0.8f, pressureSize = 0.3f, spacing = 0.04f, stabilization = 0.15f, tiltRoundness = 0f)),
        BrushPreset("mistura", "Pincel de mistura", CAT_OIL, BrushSettings(
            size = 60f, hardness = 0.5f, opacity = 0.7f, wetMix = 0.9f, paintLoad = 0.6f, bristles = 0.4f,
            angleFollowsStroke = true, pressureOpacity = 0.6f, spacing = 0.05f, tiltRoundness = 0f)),
        BrushPreset("espatula", "Espátula", CAT_OIL, BrushSettings(
            size = 46f, hardness = 1f, roundness = 0.15f, angle = 90f, angleFollowsStroke = true, wetMix = 0.7f,
            paintLoad = 0.7f, pressureSize = 0.2f, spacing = 0.03f, tiltRoundness = 0f)),
        BrushPreset("borrar", "Borrar", CAT_OIL, BrushSettings(
            size = 40f, hardness = 0.4f, flow = 0.6f, smudge = true, pressureOpacity = 0.6f, pressureSize = 0.3f,
            spacing = 0.05f, tiltRoundness = 0f)),
        BrushPreset("borrar-cerdas", "Borrar com cerdas", CAT_OIL, BrushSettings(
            size = 44f, hardness = 0.7f, flow = 0.5f, smudge = true, bristles = 0.7f, angleFollowsStroke = true,
            pressureOpacity = 0.5f, spacing = 0.05f, tiltRoundness = 0f)),
        // Texturas
        BrushPreset("carvao", "Carvão", CAT_TEXTURE, BrushSettings(
            size = 30f, hardness = 0.7f, grain = 0.85f, grainScale = 1.5f, scatter = 0.1f, sizeJitter = 0.3f,
            opacityJitter = 0.3f, angleJitter = 1f, roundness = 0.6f, pressureOpacity = 0.7f, pressureSize = 0.5f,
            spacing = 0.1f, taperStart = 30f, taperEnd = 30f, taperMin = 0.4f)),
        BrushPreset("giz", "Giz", CAT_TEXTURE, BrushSettings(
            size = 26f, hardness = 0.85f, grain = 0.9f, grainScale = 1f, roundness = 0.7f, opacityJitter = 0.2f,
            angleJitter = 1f, pressureSize = 0.4f, pressureOpacity = 0.5f, spacing = 0.1f)),
        BrushPreset("spray", "Spray", CAT_TEXTURE, BrushSettings(
            size = 3f, hardness = 0.9f, scatter = 8f, dabsPerStep = 12, sizeJitter = 0.5f, opacityJitter = 0.5f,
            spacing = 0.5f, pressureSize = 0f, pressureOpacity = 0.6f, tiltRoundness = 0f, stabilization = 0f)),
        BrushPreset("pontilhado", "Pontilhado", CAT_TEXTURE, BrushSettings(
            size = 8f, hardness = 1f, spacing = 1.6f, sizeJitter = 0.6f, scatter = 0.4f, pressureSize = 0.5f,
            tiltRoundness = 0f)),
        BrushPreset("folhagem", "Folhagem", CAT_TEXTURE, BrushSettings(
            size = 22f, hardness = 0.9f, roundness = 0.35f, angleJitter = 1f, sizeJitter = 0.7f, scatter = 1.4f,
            spacing = 0.6f, dabsPerStep = 2, hueJitter = 0.05f, valJitter = 0.25f, pressureSize = 0.4f,
            tiltRoundness = 0f, stabilization = 0f)),
        BrushPreset("nuvem", "Nuvem", CAT_TEXTURE, BrushSettings(
            size = 90f, hardness = 0f, flow = 0.12f, scatter = 0.6f, sizeJitter = 0.6f, dabsPerStep = 3, spacing = 0.3f,
            pressureSize = 0.3f, pressureOpacity = 0.4f, tiltRoundness = 0f, stabilization = 0f)),
    )

    private val _custom = mutableListOf<BrushPreset>()
    val custom: List<BrushPreset> get() = _custom

    init {
        load()
    }

    val all: List<BrushPreset> get() = builtIn + _custom

    fun find(id: String): BrushPreset? = all.firstOrNull { it.id == id }

    private var idCounter = 0
    private fun newId() = "custom-${System.currentTimeMillis()}-${idCounter++}"

    fun addCustom(name: String, settings: BrushSettings, category: String = CAT_CUSTOM): BrushPreset {
        val p = BrushPreset(newId(), name, category, settings, custom = true)
        _custom.add(p)
        save()
        return p
    }

    /** Many brushes at once (an imported set): one write. */
    fun addCustomAll(items: List<Pair<String, BrushSettings>>, category: String): List<BrushPreset> {
        val added = items.map { (n, st) -> BrushPreset(newId(), n, category, st, custom = true) }
        _custom.addAll(added)
        save()
        return added
    }

    /** Tip ids still used by some brush (so unused tip files can be deleted). */
    fun usedTips(): Set<String> = all.map { it.settings.tipId }.filter { it.isNotEmpty() }.toSet()

    fun updateCustom(id: String, settings: BrushSettings) {
        val i = _custom.indexOfFirst { it.id == id }
        if (i >= 0) { _custom[i] = _custom[i].copy(settings = settings); save() }
    }

    fun deleteCustom(id: String) {
        if (_custom.removeAll { it.id == id }) save()
    }

    private fun load() {
        if (!file.exists()) return
        runCatching {
            val arr = JSONArray(file.readText())
            for (i in 0 until arr.length()) {
                val o = arr.getJSONObject(i)
                val cat = o.optString("category", CAT_CUSTOM).takeIf { it == CAT_IMPORTED } ?: CAT_CUSTOM
                _custom.add(BrushPreset(o.getString("id"), o.getString("name"), cat,
                    BrushSettings.fromJson(o.getJSONObject("settings")), custom = true))
            }
        }
    }

    private fun save() {
        val arr = JSONArray()
        _custom.forEach { p ->
            arr.put(JSONObject().put("id", p.id).put("name", p.name).put("category", p.category).put("settings", p.settings.toJson()))
        }
        val tmp = File(file.parentFile, file.name + ".tmp")
        tmp.writeText(arr.toString())
        tmp.renameTo(file)
    }

    companion object {
        const val CAT_SKETCH = "Esboço"
        const val CAT_INK = "Tinta"
        const val CAT_PAINT = "Pintura"
        const val CAT_OIL = "Óleo"
        const val CAT_TEXTURE = "Texturas"
        const val CAT_CUSTOM = "Meus pincéis"
        const val CAT_IMPORTED = "Importados"
        val categories = listOf(CAT_SKETCH, CAT_INK, CAT_PAINT, CAT_OIL, CAT_TEXTURE, CAT_CUSTOM, CAT_IMPORTED)
    }
}
