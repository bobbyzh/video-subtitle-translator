package com.nebulanova.dict.data

/** 一台远程 llama-server 配置，与 Windows 版 [server:名字] 段一一对应。 */
data class RemoteProfile(
    val name: String,
    val url: String,
    val apiKey: String
)

/** 一条历史记录，对应 Windows 版 dict_history.tsv 的一行。 */
data class HistoryEntry(
    val dir: String,          // en2zh / zh2en
    val word: Boolean,
    val source: String,
    val output: String,
    val senses: List<String> = emptyList(),
    val engine: String = ""
)

/** 一次翻译结果。 */
data class TranslateResult(
    val source: String,
    val output: String,
    val senses: List<String>,
    val zhToEn: Boolean,
    val word: Boolean,
    val engine: String,
    val seconds: Double
)

/**
 * 翻译过程中的可预期错误。fatal=true 表示重试也没有意义（鉴权失败、输入不合法等）。
 */
class DictException(message: String, val fatal: Boolean = false) : Exception(message)
