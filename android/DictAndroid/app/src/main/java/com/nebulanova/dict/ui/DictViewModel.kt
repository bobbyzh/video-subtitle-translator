package com.nebulanova.dict.ui

import android.app.Application
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.nebulanova.dict.data.DictException
import com.nebulanova.dict.data.HistoryEntry
import com.nebulanova.dict.data.HistoryStore
import com.nebulanova.dict.data.RemoteProfile
import com.nebulanova.dict.data.SettingsStore
import com.nebulanova.dict.data.TranslateResult
import com.nebulanova.dict.engine.DictionaryEngine
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

data class DictUiState(
    val input: String = "",
    val mode: Int = 0,
    val busy: Boolean = false,
    val outputText: String = PLACEHOLDER,
    val outputMeta: String = "",
    val outputError: Boolean = false,
    val hasOutput: Boolean = false,
    val status: String = "正在连接远程引擎…",
    val engineReady: Boolean = false,
    val engineFailed: Boolean = false,
    val engineLabel: String = "",
    val history: List<HistoryEntry> = emptyList(),
    val historyIndex: Int = -1,
    val settingsOpen: Boolean = false,
    val profiles: List<RemoteProfile> = emptyList(),
    val activeProfile: String = "",
    val keepAwake: Boolean = false
) {
    companion object {
        const val PLACEHOLDER = "翻译结果会显示在这里。\n输入中文自动译成英文，输入英文自动译成中文。"
    }
}

class DictViewModel(app: Application) : AndroidViewModel(app) {

    private val settings = SettingsStore(app)
    private val historyStore = HistoryStore(app)
    private val engine = DictionaryEngine()

    var state by mutableStateOf(DictUiState())
        private set

    private var flashJob: Job? = null

    init {
        val profiles = settings.loadProfiles()
        val savedActive = settings.activeProfile
        val active = profiles.firstOrNull { it.name == savedActive }?.name
            ?: profiles.firstOrNull { it.name == "公网" }?.name
            ?: profiles.firstOrNull()?.name.orEmpty()
        state = DictUiState(
            profiles = profiles,
            activeProfile = active,
            mode = settings.mode,
            keepAwake = settings.keepAwake,
            history = historyStore.load()
        )
        probe()
    }

    // ---------------- 翻译 ----------------

    fun setInput(value: String) {
        state = state.copy(input = value)
    }

    fun setMode(value: Int) {
        settings.mode = value
        state = state.copy(mode = value)
    }

    fun translate() {
        if (state.busy) return
        val snapshot = state
        val text = snapshot.input.trim()
        if (text.isEmpty()) {
            flash("请先输入要翻译的内容")
            return
        }
        if (text.length > 1000) {
            flash("内容太长（${text.length} 字），请控制在 1000 字以内")
            return
        }
        val profile = currentProfile() ?: run {
            flash("请先在引擎设置里配置服务器")
            return
        }

        state = state.copy(
            busy = true,
            outputText = "正在翻译…",
            outputMeta = "",
            outputError = false,
            hasOutput = false,
            historyIndex = -1,
            status = "正在翻译…"
        )

        viewModelScope.launch {
            try {
                val result = withContext(Dispatchers.IO) {
                    engine.translate(text, snapshot.mode, profile)
                }
                val history = addHistory(result, profile.name)
                state = state.copy(
                    busy = false,
                    outputText = render(result),
                    outputMeta = meta(result),
                    outputError = false,
                    hasOutput = true,
                    history = history,
                    engineReady = true,
                    engineFailed = false,
                    engineLabel = "远程 · ${profile.name}",
                    status = "引擎就绪 · 远程 · ${profile.name}"
                )
            } catch (e: Exception) {
                val message = (e as? DictException)?.message ?: e.message ?: "翻译失败"
                state = state.copy(
                    busy = false,
                    outputText = message,
                    outputMeta = "",
                    outputError = true,
                    hasOutput = false,
                    status = message,
                    engineFailed = (e as? DictException)?.fatal == true
                )
            }
        }
    }

    fun clearInput() {
        state = state.copy(
            input = "",
            outputText = DictUiState.PLACEHOLDER,
            outputMeta = "",
            outputError = false,
            hasOutput = false,
            historyIndex = -1,
            status = readyStatus()
        )
    }

    // ---------------- 历史 ----------------

    fun loadHistory(index: Int) {
        val h = state.history.getOrNull(index) ?: return
        val text = if (h.word && h.senses.isNotEmpty()) {
            h.senses.joinToString("\n") { "•  $it" }
        } else {
            h.output
        }
        val meta = buildString {
            append(if (h.dir == "zh2en") "中文 → 英文" else "英文 → 中文")
            append(if (h.word) " · 单词释义" else " · 整句译文")
            if (h.engine.isNotEmpty()) append(" · ${h.engine}")
        }
        state = state.copy(
            outputText = text,
            outputMeta = meta,
            outputError = false,
            hasOutput = true,
            historyIndex = index,
            status = "已载入这条历史记录"
        )
        scheduleStatusRestore("已载入这条历史记录")
    }

    fun refillHistory(index: Int) {
        val h = state.history.getOrNull(index) ?: return
        state = state.copy(input = h.source, historyIndex = index)
        flash("已回填原文，点「翻译」即可重新翻译")
    }

    fun clearHistory() {
        historyStore.save(emptyList())
        state = state.copy(history = emptyList(), historyIndex = -1)
        flash("历史记录已清空")
    }

    private fun addHistory(result: TranslateResult, profileName: String): List<HistoryEntry> {
        val entry = HistoryEntry(
            dir = if (result.zhToEn) "zh2en" else "en2zh",
            word = result.word,
            source = result.source,
            output = result.output,
            senses = result.senses,
            engine = "远程 · $profileName"
        )
        val list = state.history.toMutableList()
        list.removeAll { it.source == entry.source && it.dir == entry.dir }
        list.add(0, entry)
        val trimmed = list.take(50)
        historyStore.save(trimmed)
        return trimmed
    }

    // ---------------- 引擎状态 ----------------

    private fun currentProfile(): RemoteProfile? =
        state.profiles.firstOrNull { it.name == state.activeProfile }

    fun probe() {
        val profile = currentProfile()
        if (profile == null) {
            state = state.copy(status = "请先在引擎设置里配置服务器", engineReady = false)
            return
        }
        state = state.copy(
            status = "正在连接远程引擎（${profile.name} · ${profile.url}）…",
            engineReady = false,
            engineFailed = false
        )
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) { engine.probe(profile) }
            state = state.copy(
                engineReady = result.ok,
                engineFailed = !result.ok,
                engineLabel = if (result.ok) "远程 · ${profile.name}" else "",
                status = if (result.ok) "引擎就绪 · 远程 · ${profile.name}" else result.message
            )
        }
    }

    fun testConnection(profile: RemoteProfile, onResult: (String, Boolean) -> Unit) {
        viewModelScope.launch {
            val result = withContext(Dispatchers.IO) { engine.probe(profile) }
            onResult(result.message, result.ok)
        }
    }

    // ---------------- 设置 ----------------

    fun openSettings() {
        if (state.busy) {
            flash("正在翻译，稍后再打开设置")
            return
        }
        state = state.copy(settingsOpen = true)
    }

    fun closeSettings() {
        state = state.copy(settingsOpen = false)
    }

    fun saveSettings(profiles: List<RemoteProfile>, active: String, keepAwake: Boolean) {
        val clean = profiles
            .map { it.copy(name = it.name.trim(), url = it.url.trim(), apiKey = it.apiKey.trim()) }
            .filter { it.name.isNotEmpty() }
        val chosen = clean.firstOrNull { it.name == active }?.name
            ?: clean.firstOrNull()?.name.orEmpty()
        settings.saveProfiles(clean)
        settings.activeProfile = chosen
        settings.keepAwake = keepAwake
        state = state.copy(
            profiles = clean,
            activeProfile = chosen,
            keepAwake = keepAwake,
            settingsOpen = false
        )
        probe()
    }

    // ---------------- 文案 ----------------

    private fun render(result: TranslateResult): String =
        if (result.word && result.senses.isNotEmpty()) {
            result.senses.joinToString("\n") { "•  $it" }
        } else {
            result.output
        }

    private fun meta(result: TranslateResult): String = buildString {
        append(if (result.zhToEn) "中文 → 英文" else "英文 → 中文")
        append(if (result.word) " · 单词释义" else " · 整句译文")
    }

    private fun readyStatus(): String =
        if (state.engineReady && state.engineLabel.isNotEmpty()) "引擎就绪 · ${state.engineLabel}" else state.status

    fun flash(message: String) {
        flashJob?.cancel()
        val fallback = readyStatus()
        state = state.copy(status = message)
        flashJob = viewModelScope.launch {
            delay(2600)
            state = state.copy(status = fallback)
        }
    }

    private fun scheduleStatusRestore(message: String) {
        flashJob?.cancel()
        val fallback = if (state.engineReady && state.engineLabel.isNotEmpty()) {
            "引擎就绪 · ${state.engineLabel}"
        } else {
            "等待连接"
        }
        flashJob = viewModelScope.launch {
            delay(2600)
            if (state.status == message) state = state.copy(status = fallback)
        }
    }
}
