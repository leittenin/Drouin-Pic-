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
        // Esboço
        BrushPreset("graf-hb", "Grafite HB", CAT_SKETCH, BrushSettings(
            size = 6f, hardness = 0.9f, pressureSize = 0.6f, pressureOpacity = 0.6f, grain = 0.45f, grainScale = 0.6f,
            tiltRoundness = 0.7f, stabilization = 0.1f, spacing = 0.08f)),
        BrushPreset("graf-6b", "Grafite 6B", CAT_SKETCH, BrushSettings(
            size = 14f, opacity = 0.9f, hardness = 0.7f, pressureSize = 0.5f, pressureOpacity = 0.8f, grain = 0.7f,
            grainScale = 0.8f, tiltRoundness = 0.9f, stabilization = 0.1f, spacing = 0.06f)),
        BrushPreset("lapis-cor", "Lápis de cor", CAT_SKETCH, BrushSettings(
            size = 12f, flow = 0.7f, hardness = 0.8f, pressureSize = 0.4f, pressureOpacity = 0.7f, grain = 0.55f,
            tiltRoundness = 0.6f, stabilization = 0.1f, spacing = 0.07f)),
        // Tinta
        BrushPreset("caneta-fina", "Caneta fina", CAT_INK, BrushSettings(
            size = 4f, hardness = 1f, pressureSize = 0.3f, stabilization = 0.3f, tiltRoundness = 0f, spacing = 0.08f)),
        BrushPreset("caneta-tec", "Caneta técnica", CAT_INK, BrushSettings(
            size = 8f, hardness = 1f, pressureSize = 0f, stabilization = 0.35f, tiltRoundness = 0f, spacing = 0.08f)),
        BrushPreset("nanquim", "Nanquim", CAT_INK, BrushSettings(
            size = 16f, hardness = 0.95f, pressureSize = 1f, velocitySize = 0.5f, stabilization = 0.25f,
            tiltRoundness = 0f, spacing = 0.06f)),
        BrushPreset("caligrafica", "Caligráfica", CAT_INK, BrushSettings(
            size = 24f, roundness = 0.18f, angle = 45f, hardness = 0.95f, pressureSize = 0.6f, stabilization = 0.2f,
            tiltRoundness = 0f, spacing = 0.04f)),
        // Pintura
        BrushPreset("macio", "Redondo macio", CAT_PAINT, BrushSettings(
            size = 60f, hardness = 0.2f, flow = 0.5f, pressureSize = 0.4f, pressureOpacity = 0.6f, spacing = 0.08f)),
        BrushPreset("firme", "Redondo firme", CAT_PAINT, BrushSettings(
            size = 40f, hardness = 0.8f, pressureSize = 0.5f, pressureOpacity = 0.4f, spacing = 0.08f)),
        BrushPreset("marcador", "Marcador", CAT_PAINT, BrushSettings(
            size = 30f, opacity = 0.6f, roundness = 0.4f, angle = 30f, hardness = 0.9f, pressureSize = 0f,
            tiltRoundness = 0f, spacing = 0.05f)),
        BrushPreset("aerografo", "Aerógrafo", CAT_PAINT, BrushSettings(
            size = 160f, hardness = 0f, flow = 0.08f, pressureSize = 0.2f, pressureOpacity = 0.8f, spacing = 0.05f,
            tiltRoundness = 0f, stabilization = 0.1f)),
        // Óleo (tinta úmida: o pincel pega a cor da tela)
        BrushPreset("oleo-redondo", "Óleo redondo", CAT_OIL, BrushSettings(
            size = 40f, hardness = 0.8f, wetMix = 0.45f, paintLoad = 0.85f, bristles = 0.6f, angleFollowsStroke = true,
            grain = 0.15f, pressureSize = 0.5f, pressureOpacity = 0.3f, spacing = 0.06f, stabilization = 0.15f, tiltRoundness = 0f)),
        BrushPreset("oleo-chato", "Óleo chato", CAT_OIL, BrushSettings(
            size = 50f, hardness = 0.85f, roundness = 0.3f, angle = 90f, angleFollowsStroke = true, bristles = 0.8f,
            wetMix = 0.5f, paintLoad = 0.8f, pressureSize = 0.3f, spacing = 0.05f, stabilization = 0.15f, tiltRoundness = 0f)),
        BrushPreset("mistura", "Pincel de mistura", CAT_OIL, BrushSettings(
            size = 60f, hardness = 0.5f, opacity = 0.7f, wetMix = 0.9f, paintLoad = 0.6f, bristles = 0.4f,
            angleFollowsStroke = true, pressureOpacity = 0.6f, spacing = 0.06f, tiltRoundness = 0f)),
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
            spacing = 0.1f)),
        BrushPreset("giz", "Giz", CAT_TEXTURE, BrushSettings(
            size = 26f, hardness = 0.85f, grain = 0.9f, grainScale = 1f, roundness = 0.7f, opacityJitter = 0.2f,
            angleJitter = 1f, pressureSize = 0.4f, pressureOpacity = 0.5f, spacing = 0.1f)),
        BrushPreset("spray", "Spray", CAT_TEXTURE, BrushSettings(
            size = 3f, hardness = 0.9f, scatter = 8f, dabsPerStep = 12, sizeJitter = 0.5f, opacityJitter = 0.5f,
            spacing = 0.5f, pressureSize = 0f, pressureOpacity = 0.6f, tiltRoundness = 0f, stabilization = 0f)),
        BrushPreset("pontilhado", "Pontilhado", CAT_TEXTURE, BrushSettings(
            size = 8f, hardness = 1f, spacing = 1.6f, sizeJitter = 0.6f, scatter = 0.4f, pressureSize = 0.5f,
            tiltRoundness = 0f)),
    )

    private val _custom = mutableListOf<BrushPreset>()
    val custom: List<BrushPreset> get() = _custom

    init {
        load()
    }

    val all: List<BrushPreset> get() = builtIn + _custom

    fun find(id: String): BrushPreset? = all.firstOrNull { it.id == id }

    fun addCustom(name: String, settings: BrushSettings): BrushPreset {
        val p = BrushPreset("custom-${System.currentTimeMillis()}", name, CAT_CUSTOM, settings, custom = true)
        _custom.add(p)
        save()
        return p
    }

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
                _custom.add(BrushPreset(o.getString("id"), o.getString("name"), CAT_CUSTOM,
                    BrushSettings.fromJson(o.getJSONObject("settings")), custom = true))
            }
        }
    }

    private fun save() {
        val arr = JSONArray()
        _custom.forEach { p ->
            arr.put(JSONObject().put("id", p.id).put("name", p.name).put("settings", p.settings.toJson()))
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
        val categories = listOf(CAT_SKETCH, CAT_INK, CAT_PAINT, CAT_OIL, CAT_TEXTURE, CAT_CUSTOM)
    }
}
