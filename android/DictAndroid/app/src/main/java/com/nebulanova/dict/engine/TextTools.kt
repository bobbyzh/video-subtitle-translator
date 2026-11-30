package com.nebulanova.dict.engine

import android.icu.text.Transliterator
import com.nebulanova.dict.data.DictException
import java.util.Locale

/**
 * 文本判定与清洗，逐条移植自 Windows 版 native/dict_tool.cpp，
 * 保证同一个模型、同样的输入在两端得到一致的方向判断与排版。
 */
object TextTools {

    private val t2s: Transliterator? by lazy {
        runCatching { Transliterator.getInstance("Traditional-Simplified") }.getOrNull()
    }

    private val reLabel = Regex(
        """^(译文|翻译|中文译文|英文译文|Translation|English|Chinese)\s*[:：]\s*""",
        RegexOption.IGNORE_CASE
    )
    private val reQuoteEcho = Regex(
        """^[「『"'“][^」』"'”\n]{1,40}[」』"'”]\s*(?:的)?(?:常见|最常用|中文|英文|中文意思|释义|意思|翻译)?\s*[:：]?\s*"""
    )
    private val reCnEcho = Regex(
        """^(?:最常用的|常见)(?:三个|3 个)?(?:中文|英文)?(?:意思|释义|表达)?\s*[:：]?\s*"""
    )
    private val reEnEcho = Regex(
        """^(?:The\s+)?(?:two|three|3)\s+most\s+common\s+(?:English\s+)?(?:equivalents|translations|words|expressions)[^:：]{0,40}[:：]\s*""",
        RegexOption.IGNORE_CASE
    )
    private val reNum = Regex("""^\d+\s*[.、)]\s*""")
    private val reBullet = Regex("""^[-•·*\s]+\s*""")
    private val reInlineNum = Regex("""\s+\d{1,2}\s*[.、)）]\s+""")
    private val rePos = Regex("""^(?:词性|词类|part of speech)\s*[:：]\s*""", RegexOption.IGNORE_CASE)

    fun countCjk(s: String): Int {
        var n = 0
        var i = 0
        while (i < s.length) {
            val cp = s.codePointAt(i)
            if (cp in 0x4E00..0x9FFF || cp in 0x3400..0x4DBF || cp in 0xF900..0xFAFF) n++
            i += Character.charCount(cp)
        }
        return n
    }

    fun countLatin(s: String): Int {
        var n = 0
        for (c in s) {
            if (c in 'a'..'z' || c in 'A'..'Z') n++
        }
        return n
    }

    fun detectZh(s: String): Boolean = countCjk(s) > 0

    /** 输入是一个词/短语，还是整句。 */
    fun isWordText(text: String, zh: Boolean): Boolean {
        val t = text.trim()
        if (t.isEmpty() || t.length > 40) return false
        if (hasSentencePunct(t)) return false
        return if (!zh) {
            countWords(t) <= 3 && t.length <= 32
        } else {
            t.filterNot { it.isWhitespace() }.length <= 4
        }
    }

    /** 把模型输出整理成一条干净译文。 */
    fun cleanSentence(raw: String, targetZh: Boolean): String {
        var t = stripLabelPrefix(raw.trim())
        t = trimQuotes(t)
        val lines = t.lines().map { it.trim() }.filter { it.isNotEmpty() }
        var out = if (targetZh) lines.joinToString("") else lines.joinToString(" ")
        if (targetZh) out = toSimplified(out)
        val sb = StringBuilder()
        for (c in out) {
            if (c.isWhitespace()) {
                if (sb.isNotEmpty() && sb.last() != ' ') sb.append(' ')
            } else {
                sb.append(c)
            }
        }
        return sb.toString().trim()
    }

    /** 单词释义：切分义项、去重、过滤明显跑偏的内容。 */
    fun splitSenses(raw: String, targetZh: Boolean): List<String> {
        var t = if (targetZh) toSimplified(raw) else raw
        t = flatten(t)
        t = stripLabelPrefix(t)
        t = reInlineNum.replace(t, "；")
        if (t.startsWith("*")) t = t.substring(1)

        var parts = splitOn(t) { c -> c == '；' || c == ';' || c == '、' || c == '|' }
        if (parts.size == 1 && t.contains(", ")) {
            parts = splitOn(t) { c -> c == ',' }.map { p ->
                var x = p.trim()
                if (x.startsWith("and ", ignoreCase = true)) x = x.substring(4).trim()
                x
            }
        }

        val out = mutableListOf<String>()
        val seen = mutableSetOf<String>()
        for (rawPart in parts) {
            var p = rawPart.trim()
            p = reNum.replace(p, "")
            p = rePos.replace(p, "")
            p = p.trim()
            while (p.isNotEmpty() && (p.last() == '。' || p.last() == '.' || p.last() == '，' ||
                    p.last() == ',' || p.last() == ' ')) {
                p = p.dropLast(1)
            }
            p = p.trim()
            if (p.isEmpty() || p.length > 24) continue
            if (targetZh) {
                val cjk = countCjk(p)
                val lat = countLatin(p)
                if (cjk == 0 || lat > cjk * 2) continue
            } else {
                if (countCjk(p) > 0 || countLatin(p) == 0) continue
            }
            val key = p.lowercase(Locale.ROOT)
            if (!seen.add(key)) continue
            out.add(p)
            if (out.size >= 4) break
        }
        return out
    }

    /** 译文质量检查，避免模型原样返回、语言串台或空结果。 */
    fun validate(out: String, targetZh: Boolean, source: String) {
        if (targetZh) {
            if (out.isEmpty() || countCjk(out) == 0) throw DictException("模型没有返回中文，请重试")
            if (normalizeForCompare(out) == normalizeForCompare(source)) {
                throw DictException("模型原样返回了原文，请重试或换个说法")
            }
            val cjk = countCjk(out)
            val lat = countLatin(out)
            if (lat > cjk * 1.6) throw DictException("译文里英文过多，请重试")
        } else {
            if (out.isEmpty() || countLatin(out) == 0) throw DictException("模型没有返回英文，请重试")
            if (countCjk(out) > 0) throw DictException("英文译文里混入了中文，请重试")
            if (normalizeForCompare(out) == normalizeForCompare(source)) {
                throw DictException("模型原样返回了原文，请重试或换个说法")
            }
        }
    }

    fun truncate(s: String, maxLen: Int): String {
        val t = s.replace('\r', ' ').replace('\n', ' ').replace('\t', ' ')
        return if (t.length <= maxLen) t else t.take(maxLen - 1) + "…"
    }

    fun toSimplified(s: String): String = t2s?.transliterate(s) ?: s

    // ---------------- 内部工具 ----------------

    private fun hasSentencePunct(s: String): Boolean {
        for (c in s) {
            if (c == '。' || c == '.' || c == '!' || c == '?' || c == '！' || c == '？' ||
                c == ',' || c == '，' || c == ';' || c == '；' || c == ':' || c == '：' ||
                c == '\n' || c == '\r' || c == '…' || c == '、'
            ) return true
        }
        return false
    }

    private fun countWords(s: String): Int {
        var n = 0
        var inside = false
        for (c in s) {
            if (c.isWhitespace()) {
                inside = false
            } else if (!inside) {
                inside = true
                n++
            }
        }
        return n
    }

    private fun flatten(s: String): String =
        s.lines().map { it.trim() }.filter { it.isNotEmpty() }.joinToString(" ")

    private fun stripLabelPrefix(input: String): String {
        var t = input.trim()
        t = reLabel.replace(t, "")
        t = reQuoteEcho.replace(t, "")
        t = reCnEcho.replace(t, "")
        t = reEnEcho.replace(t, "")
        t = reNum.replace(t, "")
        t = reBullet.replace(t, "")
        return trimQuotes(t.trim())
    }

    private fun trimQuotes(input: String): String {
        var start = 0
        var end = input.length
        while (start < end && isEdgeQuote(input[start])) start++
        while (end > start && isEdgeQuote(input[end - 1])) end--
        return input.substring(start, end).trim()
    }

    private fun isEdgeQuote(c: Char): Boolean =
        c == '"' || c == '\'' || c == '“' || c == '”' || c == '‘' || c == '’'

    private inline fun splitOn(s: String, isSep: (Char) -> Boolean): List<String> {
        val parts = mutableListOf<String>()
        val cur = StringBuilder()
        for (c in s) {
            if (isSep(c)) {
                val piece = cur.toString().trim()
                if (piece.isNotEmpty()) parts.add(piece)
                cur.clear()
            } else {
                cur.append(c)
            }
        }
        val piece = cur.toString().trim()
        if (piece.isNotEmpty()) parts.add(piece)
        return parts
    }

    private fun normalizeForCompare(s: String): String {
        val sb = StringBuilder()
        for (c in s) {
            if (c.isWhitespace()) continue
            if (c == '。' || c == '.' || c == '，' || c == ',' || c == '！' || c == '!' ||
                c == '？' || c == '?' || c == '；' || c == ';' || c == '：' || c == ':' ||
                c == '"' || c == '\'' || c == '“' || c == '”'
            ) continue
            sb.append(c.lowercaseChar())
        }
        return sb.toString()
    }
}
