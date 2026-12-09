package com.drouin.pic

import org.json.JSONArray
import org.json.JSONObject
import java.io.File

/** A project in the gallery. The drawing itself lives in "<id>.dpic". */
data class ProjectMeta(
    val id: String,
    val name: String,
    val width: Int,
    val height: Int,
    val dpi: Int,
    val created: Long,
    val modified: Long,
)

/**
 * Local project library: one native file per project plus a small JSON index and a
 * PNG thumbnail. Everything stays on the device; writes go through a temp file and
 * a rename so a crash never corrupts the index.
 *
 * (The index is a few dozen small records; a JSON file is simpler and sturdier here
 * than a database. If the gallery grows into search/tags/folders, Room is the step up.)
 */
class ProjectStore(val dir: File) {
    private val index = File(dir, "index.json")

    init {
        dir.mkdirs()
        migrateSingleProject()
    }

    fun file(id: String) = File(dir, "$id.dpic")
    fun thumb(id: String) = File(dir, "$id.png")
    fun recDir(id: String) = File(dir, "$id.rec")
    fun audioFile(id: String) = File(dir, "$id.audio")  // animation soundtrack (original file, any format)

    @Synchronized
    fun list(): List<ProjectMeta> = load().sortedByDescending { it.modified }

    @Synchronized
    fun create(name: String, width: Int, height: Int, dpi: Int): ProjectMeta {
        val now = System.currentTimeMillis()
        val p = ProjectMeta(newId(), name, width, height, dpi, now, now)
        save(load() + p)
        return p
    }

    // Index reads/writes are synchronized: autosave (background) and the gallery
    // (main thread) can touch it at the same moment.
    fun touch(id: String) = update(id) { it.copy(modified = System.currentTimeMillis()) }
    fun rename(id: String, name: String) = update(id) { it.copy(name = name.trim().ifEmpty { it.name }) }
    @Synchronized
    fun find(id: String) = load().firstOrNull { it.id == id }

    @Synchronized
    fun duplicate(id: String): ProjectMeta? {
        val src = find(id) ?: return null
        val now = System.currentTimeMillis()
        val copy = src.copy(id = newId(), name = src.name + " (cópia)", created = now, modified = now)
        if (file(id).exists()) file(id).copyTo(file(copy.id), overwrite = true)
        if (thumb(id).exists()) thumb(id).copyTo(thumb(copy.id), overwrite = true)
        if (recDir(id).exists()) runCatching { recDir(id).copyRecursively(recDir(copy.id), overwrite = true) }
        if (audioFile(id).exists()) runCatching { audioFile(id).copyTo(audioFile(copy.id), overwrite = true) }
        save(load() + copy)
        return copy
    }

    @Synchronized
    fun delete(id: String) {
        file(id).delete()
        thumb(id).delete()
        recDir(id).deleteRecursively()
        audioFile(id).delete()
        save(load().filter { it.id != id })
    }

    /** Adds an existing .dpic file (already validated) as a new project. */
    @Synchronized
    fun adopt(source: File, name: String, width: Int, height: Int): ProjectMeta {
        val p = create(name, width, height, 300)
        source.copyTo(file(p.id), overwrite = true)
        return p
    }

    /** Unique id even for two projects made in the same millisecond. */
    private fun newId(): String {
        var t = System.currentTimeMillis()
        val taken = load().map { it.id }.toSet()
        while ("p$t" in taken || file("p$t").exists()) t++
        return "p$t"
    }

    @Synchronized
    private fun update(id: String, f: (ProjectMeta) -> ProjectMeta) {
        save(load().map { if (it.id == id) f(it) else it })
    }

    @Synchronized
    private fun load(): List<ProjectMeta> {
        if (!index.exists()) return emptyList()
        return runCatching {
            val arr = JSONArray(index.readText())
            (0 until arr.length()).map { i ->
                val o = arr.getJSONObject(i)
                ProjectMeta(o.getString("id"), o.getString("name"), o.getInt("width"), o.getInt("height"),
                    o.optInt("dpi", 300), o.optLong("created"), o.optLong("modified"))
            }
        }.getOrDefault(emptyList())
    }

    @Synchronized
    private fun save(list: List<ProjectMeta>) {
        val arr = JSONArray()
        list.forEach { p ->
            arr.put(JSONObject().put("id", p.id).put("name", p.name).put("width", p.width).put("height", p.height)
                .put("dpi", p.dpi).put("created", p.created).put("modified", p.modified))
        }
        val tmp = File(dir, "index.json.tmp")
        tmp.writeText(arr.toString())
        tmp.renameTo(index)
    }

    /** Earlier versions kept one drawing in "atual.dpic": it becomes the first project. */
    private fun migrateSingleProject() {
        val old = File(dir, "atual.dpic")
        if (!old.exists() || index.exists()) return
        val now = System.currentTimeMillis()
        val p = ProjectMeta("p$now", "Meu primeiro desenho", 3000, 3000, 300, now, now)
        old.renameTo(file(p.id))
        save(listOf(p))
    }
}
