package com.nebulanova.dict.engine

import com.nebulanova.dict.data.DictException
import com.nebulanova.dict.data.RemoteProfile
import com.nebulanova.dict.data.TranslateResult
import okhttp3.HttpUrl.Companion.toHttpUrlOrNull
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody.Companion.toRequestBody
import org.json.JSONArray
import org.json.JSONObject
import java.io.IOException
import java.net.ConnectException
import java.net.SocketTimeoutException
import java.net.UnknownHostException
import java.util.concurrent.TimeUnit

/**
 * 远程翻译引擎客户端：直连 Windows 版同一套 llama-server（OpenAI 兼容接口），
 * 提示词、温度、最大 token 与 native/dict_tool.cpp 保持一致。
 */
class DictionaryEngine {

    private val client = OkHttpClient.Builder()
        .connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(90, TimeUnit.SECONDS)
        .writeTimeout(15, TimeUnit.SECONDS)
        .callTimeout(120, TimeUnit.SECONDS)
        .build()

    private val probeClient = client.newBuilder()
        .connectTimeout(4, TimeUnit.SECONDS)
        .readTimeout(6, TimeUnit.SECONDS)
        .callTimeout(8, TimeUnit.SECONDS)
        .build()

    fun probe(profile: RemoteProfile): ProbeResult {
        if (profile.url.isBlank()) return ProbeResult(false, "请填写服务器地址")
        return try {
            val request = Request.Builder()
                .url(endpoint(profile.url, "/props"))
                .apply { if (profile.apiKey.isNotBlank()) header("Authorization", "Bearer ${profile.apiKey}") }
                .get()
                .build()
            probeClient.newCall(request).execute().use { resp ->
                when {
                    resp.code == 200 -> ProbeResult(true, "连接成功，服务已就绪")
                    resp.code == 401 || resp.code == 403 ->
                        ProbeResult(false, "服务器拒绝访问（HTTP ${resp.code}），请检查 API Key")
                    else -> ProbeResult(false, "服务器返回 HTTP ${resp.code}：模型可能还在加载")
                }
            }
        } catch (e: Exception) {
            ProbeResult(false, "连接失败：${e.message ?: "无法访问该地址"}")
        }
    }

    /**
     * @param mode 0 自动识别，1 英→中，2 中→英
     */
    fun translate(input: String, mode: Int, profile: RemoteProfile): TranslateResult {
        val source = input.trim()
        if (source.isEmpty()) throw DictException("请先输入要翻译的内容", true)
        if (source.length > 1000) {
            throw DictException("内容太长（${source.length} 字），请控制在 1000 字以内", true)
        }
        if (TextTools.countCjk(source) == 0 && TextTools.countLatin(source) == 0) {
            throw DictException("输入里没有可翻译的英文或中文", true)
        }
        if (profile.url.isBlank()) throw DictException("请先在引擎设置里填写服务器地址", true)

        val sourceZh = when (mode) {
            2 -> true
            1 -> false
            else -> TextTools.detectZh(source)
        }
        val word = TextTools.isWordText(source, sourceZh)
        val targetZh = !sourceZh
        val engineLabel = "远程 · ${profile.name}"
        val started = System.currentTimeMillis()

        var lastError: DictException? = null
        for (attempt in 0..1) {
            try {
                val senses: List<String>
                val output: String
                if (word) {
                    val raw = askWord(source, sourceZh, attempt, profile)
                    senses = TextTools.splitSenses(raw, targetZh)
                    if (senses.isEmpty()) throw DictException("没有取到释义")
                    output = senses.joinToString(if (targetZh) "；" else "; ")
                } else {
                    val raw = askSentence(source, sourceZh, attempt, profile)
                    output = TextTools.cleanSentence(raw, targetZh)
                    TextTools.validate(output, targetZh, source)
                    senses = emptyList()
                }
                val seconds = (System.currentTimeMillis() - started) / 1000.0
                return TranslateResult(
                    source = source,
                    output = output,
                    senses = senses,
                    zhToEn = sourceZh,
                    word = word,
                    engine = engineLabel,
                    seconds = seconds
                )
            } catch (e: DictException) {
                if (e.fatal) throw e
                lastError = e
            } catch (e: Exception) {
                lastError = DictException("翻译失败：${e.message ?: "未知错误"}")
            }
        }
        throw lastError ?: DictException("翻译失败")
    }

    // ---------------- 提示词 ----------------

    private fun askWord(source: String, sourceZh: Boolean, attempt: Int, profile: RemoteProfile): String {
        val system: String
        var prompt: String
        if (!sourceZh) {
            system = SYSTEM_ZH
            prompt = "「$source」最常用的三个中文意思，用分号隔开："
            if (attempt > 0) prompt = prompt.replaceFirst("三个", "两三个")
        } else {
            system = SYSTEM_DICT_EN
            prompt = if (attempt == 0) {
                "「$source」的英文说法（最多三个，用分号隔开）："
            } else {
                "用英文怎么说「$source」？给两三个常见说法，用分号隔开："
            }
        }
        return postChat(profile, system, prompt, 0.2, 120)
    }

    private fun askSentence(source: String, sourceZh: Boolean, attempt: Int, profile: RemoteProfile): String {
        val tokens = maxOf(160, minOf(768, (source.length * 2.5).toInt() + 96))
        val system: String
        val user: String
        if (!sourceZh) {
            system = SYSTEM_ZH
            user = if (attempt == 0) {
                "把下面的英文翻译成简体中文：\n\n$source"
            } else {
                "请把下面的英文翻译成简体中文，只输出中文译文，不要保留英文：\n\n$source"
            }
        } else {
            system = SYSTEM_EN
            user = if (attempt == 0) {
                "Translate the following Chinese text into English:\n\n$source"
            } else {
                "Translate the following Chinese text into English. " +
                    "Output English only, keep product names and numbers unchanged:\n\n$source"
            }
        }
        return postChat(profile, system, user, if (attempt == 0) 0.3 else 0.15, tokens)
    }

    private fun postChat(
        profile: RemoteProfile,
        system: String,
        user: String,
        temperature: Double,
        maxTokens: Int
    ): String {
        val payload = JSONObject().apply {
            put(
                "messages",
                JSONArray().apply {
                    put(JSONObject().put("role", "system").put("content", system))
                    put(JSONObject().put("role", "user").put("content", user))
                }
            )
            put("temperature", temperature)
            put("top_p", 0.7)
            put("top_k", 20)
            put("repetition_penalty", 1.05)
            put("max_tokens", maxTokens)
            put("stream", false)
        }
        val request = Request.Builder()
            .url(endpoint(profile.url, "/v1/chat/completions"))
            .apply { if (profile.apiKey.isNotBlank()) header("Authorization", "Bearer ${profile.apiKey}") }
            .post(payload.toString().toRequestBody(JSON_MEDIA))
            .build()
        val body = execute(request)
        val content = extractContent(body)
        if (content.isBlank()) throw DictException("翻译引擎返回了空内容，请重试")
        return content
    }

    private fun execute(request: Request): String {
        try {
            client.newCall(request).execute().use { resp ->
                val body = resp.body?.string().orEmpty()
                if (!resp.isSuccessful) {
                    val code = resp.code
                    if (code == 401 || code == 403) {
                        throw DictException("远程引擎拒绝访问（HTTP $code），请检查 API Key", true)
                    }
                    throw DictException("翻译引擎返回 HTTP $code")
                }
                return body
            }
        } catch (e: DictException) {
            throw e
        } catch (e: SocketTimeoutException) {
            throw DictException("翻译引擎响应超时，请重试")
        } catch (e: UnknownHostException) {
            throw DictException("翻译引擎没有响应，请检查服务器地址")
        } catch (e: ConnectException) {
            throw DictException("翻译引擎没有响应，请检查服务器地址或网络")
        } catch (e: IOException) {
            throw DictException("翻译引擎没有响应：${e.message ?: "网络异常"}")
        }
    }

    private fun extractContent(json: String): String {
        val root = runCatching { JSONObject(json) }.getOrNull()
            ?: throw DictException("翻译引擎返回内容无法解析")
        val choices = root.optJSONArray("choices")
            ?: throw DictException("翻译引擎返回格式异常")
        val message = choices.optJSONObject(0)?.optJSONObject("message")
            ?: throw DictException("翻译引擎返回格式异常")
        val content = message.opt("content")
        return when (content) {
            is String -> content
            is JSONArray -> buildString {
                for (i in 0 until content.length()) {
                    val part = content.optJSONObject(i)
                    append(part?.optString("text").orEmpty())
                }
            }
            else -> ""
        }.trim()
    }

    private fun endpoint(base: String, path: String): String {
        val raw = base.trim().trimEnd('/')
        if (raw.isEmpty()) throw DictException("请填写服务器地址", true)
        val withScheme = if (raw.startsWith("http://") || raw.startsWith("https://")) raw else "http://$raw"
        val url = withScheme.toHttpUrlOrNull()
            ?: throw DictException("服务器地址格式不正确：$base", true)
        return url.newBuilder().addPathSegments(path.trimStart('/')).build().toString()
    }

    data class ProbeResult(val ok: Boolean, val message: String)

    private companion object {
        val JSON_MEDIA = "application/json; charset=utf-8".toMediaType()

        const val SYSTEM_ZH =
            "你是简明英汉词典与翻译。只用简体中文作答，译文准确、自然，只输出译文或释义，不要解释、不要例句、不要重复题干。"
        const val SYSTEM_DICT_EN =
            "你是简明汉英词典。只用英文作答，只给对应说法，不要解释、不要例句、不要重复题干。"
        const val SYSTEM_EN =
            "You are a professional Chinese-English translator. Answer in natural idiomatic English only, without explanation or examples."
    }
}
