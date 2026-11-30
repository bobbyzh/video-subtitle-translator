package com.nebulanova.dict.ui

import android.app.Activity
import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.content.ContextWrapper
import android.view.WindowManager
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.imePadding
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.statusBars
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.input.key.Key
import androidx.compose.ui.input.key.KeyEventType
import androidx.compose.ui.input.key.isCtrlPressed
import androidx.compose.ui.input.key.key
import androidx.compose.ui.input.key.onPreviewKeyEvent
import androidx.compose.ui.input.key.type
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalFocusManager
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.nebulanova.dict.data.HistoryEntry
import com.nebulanova.dict.engine.TextTools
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
import com.nebulanova.dict.ui.theme.Warn

@Composable
fun DictScreen(vm: DictViewModel) {
    val state = vm.state
    val context = LocalContext.current

    LaunchedEffect(state.keepAwake) {
        val activity = context.findActivity() ?: return@LaunchedEffect
        if (state.keepAwake) {
            activity.window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        } else {
            activity.window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        }
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .background(Bg)
    ) {
        Column(
            modifier = Modifier
                .fillMaxSize()
                .windowInsetsPadding(WindowInsets.statusBars)
                .navigationBarsPadding()
                .imePadding()
        ) {
            Header(onSettings = vm::openSettings)
            Column(
                modifier = Modifier
                    .weight(1f)
                    .verticalScroll(rememberScrollState())
                    .padding(horizontal = 12.dp),
                verticalArrangement = Arrangement.spacedBy(10.dp)
            ) {
                InputCard(state, vm)
                ResultCard(state, vm)
                HistoryCard(state, vm)
                Spacer(Modifier.height(6.dp))
            }
            StatusBar(state)
        }
    }

    if (state.settingsOpen) {
        SettingsDialog(vm)
    }
}

@Composable
private fun Header(onSettings: () -> Unit) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .padding(start = 14.dp, end = 10.dp, top = 2.dp, bottom = 2.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = "中英词典",
            modifier = Modifier.weight(1f),
            fontSize = 22.sp,
            fontWeight = FontWeight.Bold,
            color = TextMain
        )
        Text(
            text = "引擎设置",
            modifier = Modifier
                .clickable(onClick = onSettings)
                .padding(horizontal = 8.dp, vertical = 8.dp),
            fontSize = 13.sp,
            color = Accent
        )
    }
}

@Composable
private fun InputCard(state: DictUiState, vm: DictViewModel) {
    val focusManager = LocalFocusManager.current
    val input = state.input
    val zh = when (state.mode) {
        2 -> true
        1 -> false
        else -> TextTools.detectZh(input)
    }
    val word = input.isNotBlank() && TextTools.isWordText(input, zh)
    val badge = if (input.isBlank()) {
        "等待输入"
    } else {
        (if (zh) "中文 → 英文" else "英文 → 中文") + (if (word) " · 单词" else " · 句子")
    }

    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(12.dp),
        colors = CardDefaults.cardColors(containerColor = Card),
        border = BorderStroke(1.dp, Border),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "原文",
                    fontSize = 14.sp,
                    color = TextMain,
                    fontWeight = FontWeight.Medium
                )
                Spacer(Modifier.size(8.dp))
                Surface(
                    color = if (input.isBlank()) Bg else Soft,
                    shape = RoundedCornerShape(6.dp)
                ) {
                    Text(
                        text = badge,
                        modifier = Modifier.padding(horizontal = 8.dp, vertical = 3.dp),
                        fontSize = 11.sp,
                        color = if (input.isBlank()) Faint else Accent
                    )
                }
                Spacer(Modifier.weight(1f))
                ModeMenu(state.mode, vm::setMode)
            }

            Spacer(Modifier.height(8.dp))

            BasicTextField(
                value = input,
                onValueChange = vm::setInput,
                modifier = Modifier
                    .fillMaxWidth()
                    .heightIn(min = 108.dp)
                    .onPreviewKeyEvent { event ->
                        if (event.type == KeyEventType.KeyDown &&
                            event.key == Key.Enter && event.isCtrlPressed
                        ) {
                            focusManager.clearFocus()
                            vm.translate()
                            true
                        } else if (event.type == KeyEventType.KeyDown && event.key == Key.Escape) {
                            vm.clearInput()
                            true
                        } else {
                            false
                        }
                    },
                textStyle = TextStyle(
                    fontSize = 18.sp,
                    lineHeight = 27.sp,
                    color = TextMain
                ),
                cursorBrush = SolidColor(Accent),
                decorationBox = { innerTextField ->
                    Box(modifier = Modifier.fillMaxWidth()) {
                        if (input.isEmpty()) {
                            Text(
                                text = "输入英文或中文，单词、短语、整句都可以…",
                                fontSize = 18.sp,
                                lineHeight = 27.sp,
                                color = Faint
                            )
                        }
                        innerTextField()
                    }
                }
            )

            Spacer(Modifier.height(10.dp))

            Row(
                modifier = Modifier.fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                Text(
                    text = "${input.length} / 1000",
                    fontSize = 12.sp,
                    color = if (input.length > 1000) Red else Faint
                )
                Spacer(Modifier.weight(1f))
                OutlinedButton(
                    onClick = vm::clearInput,
                    shape = RoundedCornerShape(9.dp),
                    contentPadding = PaddingValues(horizontal = 18.dp, vertical = 8.dp)
                ) {
                    Text("清空", fontSize = 14.sp, color = Muted)
                }
                Spacer(Modifier.size(8.dp))
                Button(
                    onClick = {
                        focusManager.clearFocus()
                        vm.translate()
                    },
                    enabled = !state.busy,
                    shape = RoundedCornerShape(9.dp),
                    contentPadding = PaddingValues(horizontal = 26.dp, vertical = 8.dp)
                ) {
                    Text(
                        text = if (state.busy) "翻译中…" else "翻  译",
                        fontSize = 14.sp,
                        fontWeight = FontWeight.Medium
                    )
                }
            }
        }
    }
}

@Composable
private fun ModeMenu(mode: Int, onSelect: (Int) -> Unit) {
    var expanded by remember { mutableStateOf(false) }
    val labels = listOf("自动识别", "英 → 中", "中 → 英")
    Box {
        TextButton(
            onClick = { expanded = true },
            contentPadding = PaddingValues(horizontal = 6.dp, vertical = 0.dp)
        ) {
            Text(labels[mode.coerceIn(0, 2)], fontSize = 12.sp, color = Accent)
            Text("  ▾", fontSize = 12.sp, color = Accent)
        }
        DropdownMenu(expanded = expanded, onDismissRequest = { expanded = false }) {
            labels.forEachIndexed { index, label ->
                DropdownMenuItem(
                    text = {
                        Text(
                            text = label,
                            fontSize = 13.sp,
                            color = if (mode == index) Accent else TextMain
                        )
                    },
                    onClick = {
                        expanded = false
                        onSelect(index)
                    }
                )
            }
        }
    }
}

@Composable
private fun ResultCard(state: DictUiState, vm: DictViewModel) {
    val context = LocalContext.current
    val outputColor = when {
        state.outputError -> Red
        !state.hasOutput -> Faint
        else -> TextMain
    }
    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(12.dp),
        colors = CardDefaults.cardColors(containerColor = Card),
        border = BorderStroke(1.dp, Border),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "译文",
                    fontSize = 14.sp,
                    color = TextMain,
                    fontWeight = FontWeight.Medium
                )
                Spacer(Modifier.size(8.dp))
                Text(
                    text = state.outputMeta,
                    modifier = Modifier.weight(1f),
                    fontSize = 11.sp,
                    color = Muted,
                    maxLines = 1,
                    overflow = TextOverflow.Ellipsis
                )
                TextButton(
                    onClick = {
                        val clipboard = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager
                        clipboard.setPrimaryClip(ClipData.newPlainText("译文", state.outputText))
                        vm.flash("译文已复制到剪贴板")
                    },
                    enabled = state.hasOutput && !state.busy,
                    contentPadding = PaddingValues(horizontal = 6.dp, vertical = 0.dp)
                ) {
                    Text(
                        text = "复制",
                        fontSize = 12.sp,
                        color = if (state.hasOutput && !state.busy) Accent else Faint
                    )
                }
            }
            Spacer(Modifier.height(6.dp))
            SelectionContainer {
                Text(
                    text = state.outputText,
                    fontSize = 18.sp,
                    lineHeight = 28.sp,
                    color = outputColor
                )
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun HistoryCard(state: DictUiState, vm: DictViewModel) {
    Card(
        modifier = Modifier.fillMaxWidth(),
        shape = RoundedCornerShape(12.dp),
        colors = CardDefaults.cardColors(containerColor = Card),
        border = BorderStroke(1.dp, Border),
        elevation = CardDefaults.cardElevation(defaultElevation = 0.dp)
    ) {
        Column(modifier = Modifier.padding(14.dp)) {
            Row(verticalAlignment = Alignment.CenterVertically) {
                Text(
                    text = "历史记录",
                    fontSize = 14.sp,
                    color = TextMain,
                    fontWeight = FontWeight.Medium
                )
                Spacer(Modifier.size(6.dp))
                Text("${state.history.size} 条", fontSize = 11.sp, color = Faint)
                Spacer(Modifier.weight(1f))
                TextButton(
                    onClick = vm::clearHistory,
                    enabled = state.history.isNotEmpty(),
                    contentPadding = PaddingValues(horizontal = 6.dp, vertical = 0.dp)
                ) {
                    Text(
                        text = "清空",
                        fontSize = 12.sp,
                        color = if (state.history.isNotEmpty()) Accent else Faint
                    )
                }
            }
            Text("点一下查看，长按回填原文", fontSize = 11.sp, color = Faint)
            Spacer(Modifier.height(6.dp))
            HorizontalDivider(color = Border, thickness = 1.dp)

            if (state.history.isEmpty()) {
                Box(
                    modifier = Modifier
                        .fillMaxWidth()
                        .height(58.dp),
                    contentAlignment = Alignment.Center
                ) {
                    Text("还没有历史记录", fontSize = 13.sp, color = Faint)
                }
            } else {
                LazyColumn(modifier = Modifier.heightIn(max = 228.dp)) {
                    itemsIndexed(state.history) { index, entry ->
                        HistoryRow(
                            entry = entry,
                            selected = state.historyIndex == index,
                            onClick = { vm.loadHistory(index) },
                            onLongClick = { vm.refillHistory(index) }
                        )
                    }
                }
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun HistoryRow(
    entry: HistoryEntry,
    selected: Boolean,
    onClick: () -> Unit,
    onLongClick: () -> Unit
) {
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .clip(RoundedCornerShape(8.dp))
            .background(if (selected) Soft else Color.Transparent)
            .combinedClickable(onClick = onClick, onLongClick = onLongClick)
            .padding(horizontal = 8.dp, vertical = 9.dp),
        verticalAlignment = Alignment.CenterVertically
    ) {
        Surface(
            color = if (selected) Card else Bg,
            shape = RoundedCornerShape(4.dp),
            border = BorderStroke(1.dp, Border)
        ) {
            Text(
                text = if (entry.word) "词" else "句",
                modifier = Modifier.padding(horizontal = 5.dp, vertical = 1.dp),
                fontSize = 10.sp,
                color = Muted
            )
        }
        Spacer(Modifier.size(6.dp))
        Text(
            text = if (entry.dir == "zh2en") "中→英" else "英→中",
            fontSize = 10.sp,
            color = Muted
        )
        Spacer(Modifier.size(8.dp))
        Text(
            text = TextTools.truncate(entry.source, 26),
            modifier = Modifier.weight(1f),
            fontSize = 14.sp,
            color = TextMain,
            maxLines = 1,
            overflow = TextOverflow.Ellipsis
        )
    }
}

@Composable
private fun StatusBar(state: DictUiState) {
    val dotColor = when {
        state.busy -> Warn
        state.engineReady -> Green
        state.engineFailed -> Red
        else -> Faint
    }
    Column {
        HorizontalDivider(color = Border, thickness = 1.dp)
        Row(
            modifier = Modifier
                .fillMaxWidth()
                .padding(horizontal = 12.dp, vertical = 7.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            Box(
                modifier = Modifier
                    .size(8.dp)
                    .clip(CircleShape)
                    .background(dotColor)
            )
            Spacer(Modifier.size(8.dp))
            Text(
                text = state.status,
                modifier = Modifier.weight(1f),
                fontSize = 12.sp,
                color = Muted,
                maxLines = 1,
                overflow = TextOverflow.Ellipsis
            )
        }
    }
}

private tailrec fun Context.findActivity(): Activity? = when (this) {
    is Activity -> this
    is ContextWrapper -> baseContext.findActivity()
    else -> null
}
