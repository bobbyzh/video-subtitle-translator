package com.nebulanova.dict.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Surface
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import com.nebulanova.dict.data.RemoteProfile
import com.nebulanova.dict.ui.theme.Accent
import com.nebulanova.dict.ui.theme.Bg
import com.nebulanova.dict.ui.theme.Border
import com.nebulanova.dict.ui.theme.Card
import com.nebulanova.dict.ui.theme.Faint
import com.nebulanova.dict.ui.theme.Green
import com.nebulanova.dict.ui.theme.Muted
import com.nebulanova.dict.ui.theme.Red
import com.nebulanova.dict.ui.theme.Soft
import com.nebulanova.dict.ui.theme.TextMain

@Composable
fun SettingsDialog(vm: DictViewModel) {
    val current = vm.state
    var profiles by remember { mutableStateOf(current.profiles) }
    var active by remember { mutableStateOf(current.activeProfile) }
    val initial = current.profiles.firstOrNull { it.name == current.activeProfile }
    var url by remember { mutableStateOf(initial?.url.orEmpty()) }
    var key by remember { mutableStateOf(initial?.apiKey.orEmpty()) }
    var keepAwake by remember { mutableStateOf(current.keepAwake) }
    var status by remember { mutableStateOf("远程模式：连接已运行的服务器，模型由服务器决定") }
    var statusOk by remember { mutableStateOf<Boolean?>(null) }
    var testing by remember { mutableStateOf(false) }
    var menuOpen by remember { mutableStateOf(false) }
    var adding by remember { mutableStateOf(false) }
    var newName by remember { mutableStateOf("") }
    var addError by remember { mutableStateOf("") }

    fun commitDraft() {
        profiles = profiles.map {
            if (it.name == active) it.copy(url = url.trim(), apiKey = key.trim()) else it
        }
    }

    fun selectProfile(name: String) {
        commitDraft()
        val picked = profiles.firstOrNull { it.name == name }
        active = name
        url = picked?.url.orEmpty()
        key = picked?.apiKey.orEmpty()
        menuOpen = false
        status = "已选择「$name」"
        statusOk = null
    }

    fun addProfile() {
        val name = newName.trim()
        when {
            name.isEmpty() -> addError = "请输入服务器名称"
            profiles.any { it.name == name } -> addError = "名称已存在"
            else -> {
                commitDraft()
                profiles = profiles + RemoteProfile(name, "", "")
                active = name
                url = ""
                key = ""
                adding = false
                newName = ""
                addError = ""
                status = "已新增「$name」，请填写地址和 Key"
                statusOk = null
            }
        }
    }

    fun testConnection() {
        commitDraft()
        val picked = profiles.firstOrNull { it.name == active }
        if (picked == null || picked.url.isBlank()) {
            status = "请填写服务器地址"
            statusOk = false
            return
        }
        testing = true
        status = "正在连接服务器…"
        statusOk = null
        vm.testConnection(picked) { message, ok ->
            testing = false
            status = message
            statusOk = ok
        }
    }

    fun save() {
        commitDraft()
        val picked = profiles.firstOrNull { it.name == active }
        if (picked == null) {
            status = "请先选择服务器"
            statusOk = false
            return
        }
        if (picked.url.isBlank()) {
            status = "请填写服务器地址"
            statusOk = false
            return
        }
        vm.saveSettings(profiles, active, keepAwake)
    }

    val statusColor = when (statusOk) {
        true -> Green
        false -> Red
        null -> Muted
    }

    Dialog(
        onDismissRequest = vm::closeSettings,
        properties = DialogProperties(usePlatformDefaultWidth = false)
    ) {
        Surface(
            modifier = Modifier
                .fillMaxWidth(0.94f)
                .fillMaxHeight(0.9f)
                .imePadding(),
            shape = RoundedCornerShape(16.dp),
            color = Card
        ) {
            Column(modifier = Modifier.fillMaxSize()) {
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(start = 18.dp, end = 8.dp, top = 12.dp, bottom = 8.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    Text(
                        text = "引擎设置",
                        fontSize = 18.sp,
                        fontWeight = FontWeight.Bold,
                        color = TextMain
                    )
                    Spacer(Modifier.weight(1f))
                    TextButton(onClick = vm::closeSettings) {
                        Text("关闭", fontSize = 13.sp, color = Muted)
                    }
                }
                HorizontalDivider(color = Border, thickness = 1.dp)

                Column(
                    modifier = Modifier
                        .weight(1f)
                        .verticalScroll(rememberScrollState())
                        .padding(horizontal = 18.dp, vertical = 14.dp),
                    verticalArrangement = Arrangement.spacedBy(10.dp)
                ) {
                    Text("远程服务器", fontSize = 12.sp, color = Muted)
                    Row(verticalAlignment = Alignment.CenterVertically) {
                        Box(modifier = Modifier.weight(1f)) {
                            OutlinedButton(
                                onClick = { menuOpen = true },
                                modifier = Modifier.fillMaxWidth(),
                                shape = RoundedCornerShape(8.dp),
                                contentPadding = PaddingValues(horizontal = 12.dp, vertical = 0.dp)
                            ) {
                                Text(
                                    text = active.ifBlank { "请选择服务器" },
                                    modifier = Modifier.weight(1f),
                                    fontSize = 13.sp,
                                    color = TextMain,
                                    maxLines = 1,
                                    overflow = TextOverflow.Ellipsis
                                )
                                Text("▾", fontSize = 13.sp, color = Accent)
                            }
                            DropdownMenu(expanded = menuOpen, onDismissRequest = { menuOpen = false }) {
                                profiles.forEach { p ->
                                    DropdownMenuItem(
                                        text = {
                                            Text(
                                                text = p.name,
                                                fontSize = 13.sp,
                                                color = if (p.name == active) Accent else TextMain
                                            )
                                        },
                                        onClick = { selectProfile(p.name) }
                                    )
                                }
                                HorizontalDivider(color = Border)
                                DropdownMenuItem(
                                    text = { Text("新增服务器…", fontSize = 13.sp, color = Accent) },
                                    onClick = {
                                        menuOpen = false
                                        adding = true
                                    }
                                )
                            }
                        }
                        Spacer(Modifier.size(6.dp))
                        TextButton(onClick = { adding = true }) {
                            Text("新增", fontSize = 12.sp, color = Accent)
                        }
                    }

                    if (adding) {
                        Surface(color = Soft, shape = RoundedCornerShape(8.dp)) {
                            Column(modifier = Modifier.padding(10.dp)) {
                                Row(verticalAlignment = Alignment.CenterVertically) {
                                    OutlinedTextField(
                                        value = newName,
                                        onValueChange = {
                                            newName = it
                                            addError = ""
                                        },
                                        modifier = Modifier.weight(1f),
                                        label = { Text("服务器名称") },
                                        singleLine = true,
                                        textStyle = TextStyle(fontSize = 13.sp),
                                        shape = RoundedCornerShape(8.dp)
                                    )
                                    Spacer(Modifier.size(8.dp))
                                    Button(
                                        onClick = { addProfile() },
                                        shape = RoundedCornerShape(8.dp),
                                        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 6.dp)
                                    ) {
                                        Text("添加", fontSize = 13.sp)
                                    }
                                    TextButton(onClick = {
                                        adding = false
                                        newName = ""
                                        addError = ""
                                    }) {
                                        Text("取消", fontSize = 12.sp, color = Muted)
                                    }
                                }
                                if (addError.isNotEmpty()) {
                                    Text(addError, fontSize = 11.sp, color = Red)
                                }
                            }
                        }
                    }

                    OutlinedTextField(
                        value = url,
                        onValueChange = { url = it },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("服务器地址") },
                        singleLine = true,
                        textStyle = TextStyle(fontSize = 13.sp),
                        shape = RoundedCornerShape(8.dp)
                    )
                    Text(
                        text = "NAS：192.168.50.181:8080；公网：47.114.124.59:8080",
                        fontSize = 11.sp,
                        color = Faint
                    )

                    OutlinedTextField(
                        value = key,
                        onValueChange = { key = it },
                        modifier = Modifier.fillMaxWidth(),
                        label = { Text("API Key") },
                        singleLine = true,
                        textStyle = TextStyle(fontSize = 13.sp),
                        visualTransformation = PasswordVisualTransformation(),
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Password),
                        shape = RoundedCornerShape(8.dp)
                    )
                    Text(
                        text = "每台服务器可分别保存地址和 Key；Key 留空表示服务端未启用鉴权",
                        fontSize = 11.sp,
                        color = Faint
                    )

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        verticalAlignment = Alignment.CenterVertically
                    ) {
                        Column(modifier = Modifier.weight(1f)) {
                            Text("保持屏幕常亮", fontSize = 13.sp, color = TextMain)
                            Text("翻译时不让屏幕自动熄灭", fontSize = 11.sp, color = Faint)
                        }
                        Switch(checked = keepAwake, onCheckedChange = { keepAwake = it })
                    }

                    Surface(color = Bg, shape = RoundedCornerShape(8.dp)) {
                        Text(
                            text = "远程模式：只连接已运行的 llama-server，模型由服务器决定。\n" +
                                "与 Windows 版共用同一组 NAS / 公网配置，可分别保存地址和 Key。",
                            modifier = Modifier.padding(10.dp),
                            fontSize = 11.sp,
                            lineHeight = 16.sp,
                            color = Muted
                        )
                    }

                    Text(text = status, fontSize = 12.sp, color = statusColor)
                }

                HorizontalDivider(color = Border, thickness = 1.dp)
                Row(
                    modifier = Modifier
                        .fillMaxWidth()
                        .padding(horizontal = 14.dp, vertical = 10.dp),
                    verticalAlignment = Alignment.CenterVertically
                ) {
                    OutlinedButton(
                        onClick = { testConnection() },
                        enabled = !testing,
                        shape = RoundedCornerShape(8.dp),
                        contentPadding = PaddingValues(horizontal = 14.dp, vertical = 6.dp)
                    ) {
                        Text(if (testing) "连接中…" else "测试连接", fontSize = 13.sp)
                    }
                    Spacer(Modifier.weight(1f))
                    TextButton(onClick = vm::closeSettings) {
                        Text("取消", fontSize = 13.sp, color = Muted)
                    }
                    Spacer(Modifier.size(4.dp))
                    Button(
                        onClick = { save() },
                        shape = RoundedCornerShape(8.dp),
                        contentPadding = PaddingValues(horizontal = 20.dp, vertical = 6.dp)
                    ) {
                        Text("保存", fontSize = 13.sp, fontWeight = FontWeight.Medium)
                    }
                }
            }
        }
    }
}
