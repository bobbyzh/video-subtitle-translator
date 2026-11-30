package com.nebulanova.dict.data

import android.content.Context
import com.nebulanova.dict.BuildConfig
import org.json.JSONArray
import org.json.JSONObject

/** 保存远程服务器配置、方向模式和常亮开关。 */
class SettingsStore(context: Context) {

    private val sp = context.getSharedPreferences("dict_settings", Context.MODE_PRIVATE)

    fun loadProfiles(): List<RemoteProfile> {
        val raw = sp.getString(KEY_PROFILES, null)
        if (!raw.isNullOrBlank()) {
            val parsed = runCatching {
                val arr = JSONArray(raw)
                val list = mutableListOf<RemoteProfile>()
                for (i in 0 until arr.length()) {
                    val o = arr.optJSONObject(i) ?: continue
                    val name = o.optString("name").trim()
                    if (name.isEmpty()) continue
                    list.add(
                        RemoteProfile(
                            name = name,
                            url = o.optString("url").trim(),
                            apiKey = o.optString("apiKey").trim()
                        )
                    )
                }
                list
            }.getOrNull()
            if (parsed != null && parsed.isNotEmpty()) return parsed
        }
        return defaultProfiles()
    }

    fun saveProfiles(profiles: List<RemoteProfile>) {
        val arr = JSONArray()
        for (p in profiles) {
            arr.put(
                JSONObject()
                    .put("name", p.name)
                    .put("url", p.url)
                    .put("apiKey", p.apiKey)
            )
        }
        sp.edit().putString(KEY_PROFILES, arr.toString()).apply()
    }

    var activeProfile: String
        get() = sp.getString(KEY_ACTIVE, "") ?: ""
        set(value) = sp.edit().putString(KEY_ACTIVE, value).apply()

    var mode: Int
        get() = sp.getInt(KEY_MODE, 0).coerceIn(0, 2)
        set(value) = sp.edit().putInt(KEY_MODE, value.coerceIn(0, 2)).apply()

    var keepAwake: Boolean
        get() = sp.getBoolean(KEY_KEEP_AWAKE, false)
        set(value) = sp.edit().putBoolean(KEY_KEEP_AWAKE, value).apply()

    private companion object {
        const val KEY_PROFILES = "profiles"
        const val KEY_ACTIVE = "active"
        const val KEY_MODE = "mode"
        const val KEY_KEEP_AWAKE = "keep_awake"
    }
}

/**
 * 与 Windows 版 data\dict_native.ini 一致的初始服务器：
 * NAS 局域网 + 阿里云公网。Key 可随时在设置里清空或替换。
 */
fun defaultProfiles(): List<RemoteProfile> = listOf(
    RemoteProfile(
        name = "NAS",
        url = "http://192.168.50.181:8080",
        apiKey = BuildConfig.NAS_API_KEY
    ),
    RemoteProfile(
        name = "公网",
        url = "http://47.114.124.59:8080",
        apiKey = BuildConfig.PUBLIC_API_KEY
    )
)
