package com.nebulanova.dict.data

import android.content.Context
import java.io.File

/** 最近 50 条翻译记录，格式与 Windows 版 data\dict_history.tsv 相同。 */
class HistoryStore(context: Context) {

    private val file = File(context.filesDir, "dict_history.tsv")

    fun load(): List<HistoryEntry> {
        if (!file.exists()) return emptyList()
        return runCatching {
            val list = mutableListOf<HistoryEntry>()
            file.readText(Charsets.UTF_8).lineSequence().forEach { line ->
                if (line.isBlank()) return@forEach
                val fields = line.split('\t')
                if (fields.size < 5) return@forEach
                list.add(
                    HistoryEntry(
                        dir = fields[0],
                        word = fields[1] == "1",
                        source = fields[2],
                        output = fields[3],
                        senses = fields[4].split('\u001F').filter { it.isNotBlank() },
                        engine = if (fields.size > 5) fields[5] else ""
                    )
                )
            }
            list.take(50)
        }.getOrDefault(emptyList())
    }

    fun save(history: List<HistoryEntry>) {
        runCatching {
            val sb = StringBuilder()
            for (h in history) {
                val src = sanitize(h.source)
                val out = sanitize(h.output)
                val senses = h.senses.joinToString("\u001F") { sanitize(it) }
                sb.append(h.dir).append('\t')
                    .append(if (h.word) "1" else "0").append('\t')
                    .append(src).append('\t')
                    .append(out).append('\t')
                    .append(senses).append('\t')
                    .append(sanitize(h.engine)).append('\n')
            }
            val tmp = File(file.parentFile, "${file.name}.tmp")
            tmp.writeText(sb.toString(), Charsets.UTF_8)
            if (!tmp.renameTo(file)) {
                file.writeText(sb.toString(), Charsets.UTF_8)
                tmp.delete()
            }
        }
    }

    private fun sanitize(s: String): String =
        s.replace('\t', ' ').replace('\r', ' ').replace('\n', ' ')
}
