# 视频字幕提取翻译工具（Windows）

批量给视频生成中文字幕：**提取内嵌英文字幕 / Whisper 语音识别 → 翻译成中文 → 输出 SRT、中英对照 ASS 或直接把字幕烧进画面**。全部离线可跑，音视频不出本机。

[English README](README.en.md)

![主界面](docs/ui-main.png)

## 特性

- **字幕来源自动化**：优先读视频内嵌英文字幕轨（srt / ass / mov_text）；没有就自动切到 faster-whisper 语音识别（tiny / base / small / medium 四档可切）。
- **三种翻译通道**：在线（Google + MyMemory，免 API Key）、本地大模型（腾讯混元 Hy-MT2-1.8B / Hunyuan-MT-7B，llama.cpp + GGUF，纯 CPU 可跑）、自建远程服务（NAS 或公网上的翻译 API）；「自动」模式离线优先、失败回落在线。
  自建服务支持 **OpenAI 兼容接口**（llama.cpp server、Ollama、LM Studio、vLLM、Xinference、one-api / new-api 网关）与 **LibreTranslate**，地址可以是局域网 `http://192.168.1.20:8080`，也可以是端口映射/反代后的公网域名。服务可保存多套（名称、类型、地址、模型名、API Key、超时），在「翻译资源」下拉里挑选当前使用的那一套，点「管理…」增删并「测试连接」。缺省已内置词典工具在用的两套服务：**NAS**（`http://192.168.50.181:8080`）与**公网**（`http://47.114.124.59:8080`），都是 llama.cpp 上的 Hy-MT2-1.8B；API Key 只存在本机 `data\config.json`，不写进源码与仓库。
- **中英对照**：SRT（两条时间轴相同的字幕，兼容性最好）或 ASS（字体/字号/颜色/描边/位置可调，需播放器 libass 渲染）。
- **字幕样式**：独立设置窗口，实时深色预览；中英文可分别设字号和颜色，支持加粗、描边、置顶/置底，字号按视频分辨率自动等比缩放。
- **硬字幕**：一键用 ffmpeg + libass 把中英双行烧进画面，输出 `.hardsub.mkv`，任何播放器都不会压行。
- **字幕场景优化**：`[MUSIC]`、`[door slams]`、`(laughs)` 这类纯标注自动剔除不送翻译（含数字、编号、带标点括注、`♪` 歌词等保守放行）；术语表只注入本句命中的词；译文质量不佳自动重译一次；中文标点与空格规范化。
- **批量与缓存**：整个剧集目录一次加入，实时进度、随时停止；译文缓存按「引擎＋模型档位」分开存，重跑只译新增或改动的句子；llama-server 端口复用，避免多实例抢 CPU。
- **窗口状态记忆**：窗口尺寸位置、列表与日志分栏比例、列表四栏宽度、字幕样式、样式窗口位置，退出时全部记住，下次原样打开。

## 运行要求

- Windows 10 / 11（64 位）
- Python 3.10+，或直接使用 [Releases](../../releases) 里的免安装 exe 打包版
- `ffmpeg.exe` / `ffprobe.exe`（放进 `bin\`，或加入 PATH）

## 快速开始（从源码）

```powershell
git clone <this-repo>.git
cd subtitles
pip install -r requirements.txt

# 准备 ffmpeg（示例：把解压出来的两个 exe 放到 bin\）
mkdir bin

python app\main.pyw
```

首次语音识别会自动下载 Whisper 模型；离线翻译需要 `models\hy-mt2\Hy-MT2-1.8B-Q4_K_M.gguf`（约 1.1GB）与 `bin\llamacpp\llama-server.exe`，脚本 `tools\download_model.py` 支持断点续传下载。

处理完成后，视频同目录会出现：

```
movie.mp4            ← 原视频
movie.srt            ← 中文字幕（只开翻译时）
movie.bilingual.srt  ← 中英对照字幕，中文在上、英文在下（可选）
movie.bilingual.ass  ← 带样式的 ASS 对照字幕（可选）
movie.hardsub.mkv    ← 字幕已烧进画面的视频（可选）
movie.en.srt         ← 英文原文（可选）
```

> 若同时开了「中英对照」或「烧进视频」，中文已含在对应产物里，就不再额外输出纯中文 `.srt`，避免播放器优先加载 .srt 盖掉对照字幕样式。

## 界面说明

### 主窗口

- 视频列表四栏：视频文件 / 信息 / 字幕来源 / 状态，双击任意行可打开输出目录。
- 列表与日志之间有**两条可拖动分隔条**：拖上面那条改列表/日志比例，拖列表下方那条同样有效；「设置」区位置和高度始终不变。
- 设置区两列排布，左列从字幕来源到「把字幕烧进视频」，右列从翻译引擎到字幕样式，每行标签与输入框同行。

### 字幕样式窗口

![字幕样式](docs/ui-style-dialog.png)

- 字体（下拉选本机已装字体）、加粗、位置（底部 / 顶部）
- 中文字号 / 英文字号（1080p 基准，按视频分辨率等比缩放）
- 中文颜色 / 英文颜色（系统调色板）
- 描边粗细；勾选「SRT 也写颜色标签」会给 SRT 行套 `<font color>`（仅部分播放器认）
- 深色预览区实时重绘；「确定」写回并保存，「取消」全部还原，「恢复默认」回到出厂值

## 命令行用法

带视频路径启动时不开界面，按 `data\config.json` 的设置直接处理：

```powershell
python app\main.pyw "D:\movies\E01.mkv"
python app\main.pyw E01.mkv E02.mkv --no-translate   # 只提取字幕、不翻译
python app\main.pyw E01.mkv --burn                    # 强制烧硬字幕
```

打包版 exe 没有控制台，输出写入 `data\logs\cli.log`；退出码 0 表示全部成功。

## 中英词典（原生 C++ 版）

一个独立的小工具：输入单词或整句，点「翻译」自动判断中英方向并互译。界面用 Win32 原生实现，窗口标题为「中英词典」，程序本体约 **729 KB**，不依赖 Python；翻译引擎支持两种模式：

- **本机引擎**：复用本项目的 `bin\llamacpp\llama-server.exe` + `models\hy-mt2`，首次翻译自动启动，不需要 API Key。
- **远程服务器**：连接已运行的 `llama-server`，可保存多台服务器配置（NAS 局域网、阿里云公网等），每台可配独立地址和 API Key；本机不加载模型。

```powershell
# 双击项目根目录的「中英词典工具.bat」，或直接运行：
dist\中英词典\DictTool.exe

# 命令行
dist\中英词典\DictTool.exe --text "Where is the nearest subway station?"
dist\中英词典\DictTool.exe --text "充电宝" --tier quality
```

- 英文单词 → 多个中文义项；英文整句 → 中文译文
- 中文词 → 多个英文说法；中文整句 → 英文译文
- 右上角「引擎设置」切换本机 / 远程；远程模式在「远程服务器」下拉里选择 NAS 或公网，并自动隐藏模型档位下拉框
- 「测试连接」访问受保护的 `/props`，能同时验证地址和 API Key；401 会明确提示 Key 不对
- 远程配置按服务器名分开保存，切换服务器不会覆盖另一台的地址和 Key
- 可强制指定方向、本机切换 1.8B / 7B 模型、查看历史、复制译文、窗口置顶
- 源码在 `native\`，用 `native\build.ps1` 调 MSVC 编译；繁简表由 `tools\gen_t2s.py` 生成
- 本机模式要求 exe 留在项目目录内，才能找到 `bin\llamacpp` 和 `models\hy-mt2`；远程模式只需 exe 和配置，可单独复制到其他电脑
- 模型不重复打包，所以 exe 很小

远程配置写在 DictTool.exe 同目录的 `dict_native.ini`，每台服务器一个 `[server:<名称>]` 段：

```ini
[engine]
remote=1
active=公网                    ; 当前使用哪台服务器
url=http://47.114.124.59:8080
api_key=<公网的 Key>

[server:NAS]
url=http://192.168.50.181:8080
api_key=<NAS 的 Key>

[server:公网]
url=http://47.114.124.59:8080
api_key=<公网的 Key>
```

本机模式为 `remote=0`，即使填了 Key 也不会发送。API Key 目前明文保存在 ini 中，设置窗口显示为掩码，注意不要分享该文件。两台服务器的 Key 另存于项目根目录 `APIKEY.txt`，该文件已加入 `.gitignore`，权限仅当前用户可读写。

程序优先读取 exe 同目录的 `dict_native.ini`；如果该文件不存在，会把旧版 `data\dict_native.ini` 自动迁移一份过去。这样 exe 和 ini 可以一起复制到其他电脑，不必带整个项目。

## 中英词典（Android 版）

手机端客户端在 `android\DictAndroid`，Kotlin + Jetpack Compose 实现，**只做远程客户端**：复用上面的 NAS / 公网 llama-server，不把 1.1 GB 模型塞进 APK，安装包约 6.2 MB。

- 界面与 Windows 版对应：原文卡片（方向徽标、字数、自动识别 / 英→中 / 中→英）、译文卡片（复制）、历史记录（点按查看、长按回填）、底部引擎状态
- 提示词、自动判向、单词多义项、整句译文、结果校验与重试都移植自 `native\dict_tool.cpp`，同一输入两端结果一致
- 引擎设置：服务器下拉、地址、API Key、测试连接（`/props`）、新增服务器、保持屏幕常亮
- 默认预填 NAS `192.168.50.181:8080` 和公网 `47.114.124.59:8080`；API Key 不入库，构建时从 `local.properties` 的 `dict.nas.key` / `dict.public.key` 注入，也可在设置里随时改
- 支持从其他应用分享文字、选中文字划词进入本应用
- 没有本机模型，因此没有 1.8B / 7B 档位；没有「窗口置顶」，改为屏幕常亮

```powershell
# 安装
adb install -r dist\中英词典\中英词典-Android.apk

# 或从源码构建
cd android\DictAndroid
gradlew.bat assembleRelease
# 输出 app\build\outputs\apk\release\app-release.apk
```

- 包名 `com.nebulanova.dict`，minSdk 26（Android 8.0），targetSdk 34
- 远程地址为 HTTP 时需要在 `AndroidManifest.xml` 保留 `usesCleartextTraffic="true"`；公网 Key 为明文传输，建议后续给服务器配 HTTPS
- 使用说明见 `dist\中英词典\Android版使用说明.txt`

### NAS 上的 llama-server（Docker）

NAS `192.168.50.181`（UGOS Pro）的 `/volume1/docker/llama` 下有两个 compose 服务：

| 服务 | 模型 | 端口 | 说明 |
|------|------|------|------|
| `llama-fast` | Hy-MT2-1.8B | 8080 | 默认启动，日常查词/翻译 |
| `llama-quality` | Hunyuan-MT-7B | 8081 | `profiles: ["quality"]`，按需启动 |

```bash
cd /volume1/docker/llama
docker compose up -d llama-fast
docker compose --profile quality up -d llama-quality
```

服务端启动参数包含 `--host 0.0.0.0 --port 8080 --api-key $LLAMA_API_KEY -t 4 -c 8192 -np 4 --no-warmup --no-webui`。健康检查 `GET /health` 不需要 Key，鉴权可用 `GET /props` 验证。镜像从 `ghcr.io/ggml-org/llama.cpp:server` 拉取；国内网络可先用 `ghcr.nju.edu.cn/ggml-org/llama.cpp:server` 再 tag。

### 公网服务器上的 llama-server（systemd）

阿里云 `47.114.124.59`（2 vCPU / 1.6 GiB 内存 / 40 GB 盘，Alibaba Cloud Linux 4）使用原生二进制 + systemd，避免 Docker 额外占用内存：

| 项目 | 值 |
|------|----|
| 服务名 | `llama-server.service` |
| 运行账号 | `llama`（UID/GID `1001`，家目录 `/home/llama`，Shell `/bin/bash`） |
| 安装目录 | `/opt/llama`，二进制在 `/opt/llama/llama.cpp` |
| 模型 | `/opt/llama/models/Hy-MT2-1.8B-Q4_K_M.gguf` |
| 监听 | `0.0.0.0:8080` |
| API Key | `/home/llama/.config/llama/llama.env` 的 `LLAMA_API_KEY`，权限 `600`，属主 `llama:llama` |
| 启动 | `systemctl start llama-server` |
| 状态/日志 | `systemctl status llama-server` / `journalctl -u llama-server -f` |

`llama` 是服务专用账号，不是系统账号：`llama-server` 以它运行，目录和模型保持只读；账号的家目录、SSH 密钥和密码均已配置。SSH 全局仍是“仅公钥”，只在 `/etc/ssh/sshd_config.d/60-llama-password.conf` 中为 `llama` 单独开启密码认证，root 不受影响。

公网客户端地址：`http://47.114.124.59:8080`，Key 与服务端 `/home/llama/.config/llama/llama.env` 一致。启动参数里不要写 `--api-key`，否则 `systemctl status` 会暴露明文；服务会自动读取环境变量 `LLAMA_API_KEY`。旧 `/etc/llama.env` 保留为 root 只读回滚备份，当前 unit 已不再引用。

内存实测：加载 Q4_K_M 后服务 RSS 约 1.3 GB，另有约 0.9 GB swap；连续短句翻译约 1–2 秒。1.6 GiB 内存余量不大，不建议再在同一台机器跑其他大服务；若出现 OOM，可换成官方 `Hy-MT2-1.8B-2Bit-GGUF`（约 600 MB）。

公网 8080 是 HTTP，API Key 在公网上以明文传输；长期暴露建议加 nginx HTTPS 或限制来源 IP。


## 目录结构

```
subtitles\
├─ app\
│  ├─ main.pyw            入口（pythonw 无控制台）
│  └─ subtrans\
│     ├─ gui.py           Tkinter 界面、样式窗口、分栏与状态记忆
│     ├─ pipeline.py      单个视频的处理流程
│     ├─ ffmpeg_tools.py  ffmpeg/ffprobe 封装（抽字幕、抽音轨、烧字幕）
│     ├─ asr.py           faster-whisper 语音识别
│     ├─ translate.py     翻译通道（在线 / 离线 / 自建服务）与译文缓存
│     ├─ localmt.py       离线翻译：llama.cpp + Hy-MT 常驻服务
│     ├─ remote.py        自建远程翻译服务（OpenAI 兼容 / LibreTranslate）
│     ├─ ass.py           ASS 生成与字幕样式
│     ├─ srt.py           SRT 解析 / 写出 / 折行
│     ├─ burnin.py        硬字幕烧录
│     ├─ config.py        配置读写（含 DEFAULTS 白名单）
│     └─ paths.py         路径解析（源码 / frozen 两种形态）
├─ native\
│  ├─ dict_tool.cpp       中英词典原生 Win32 源码（界面 + 双向翻译）
│  ├─ dict_tool.rc        图标与版本资源
│  ├─ dict_icon.ico       应用图标（多尺寸）
│  ├─ dict_icon.png       图标预览
│  ├─ t2s_table.h         繁→简单字表（zhconv 生成）
│  └─ build.ps1           MSVC 编译脚本（含 RC 图标资源）
├─ dist\中英词典\
│  ├─ DictTool.exe        原生词典程序（约 729 KB）
│  ├─ dict_native.ini     引擎、服务器与窗口配置（与 exe 同目录）
│  └─ 使用说明.txt
├─ tools\
│  ├─ build_exe.py        一键打包 exe
│  ├─ pack.spec           PyInstaller 配置
│  ├─ gen_t2s.py          生成繁简对照表
│  └─ download_model.py   模型下载（断点续传）
├─ docs\                  说明用截图
├─ install.ps1            便携环境一键安装/修复（配合 runtime\python）
├─ bin\                   ffmpeg / ffprobe / llamacpp（自行准备，不入库）
├─ models\                Whisper、Hy-MT2、Hunyuan-MT-7B（自行下载，不入库）
├─ data\                  术语表、翻译缓存、历史、日志（运行后生成）
└─ testdata\              自测素材（不入库）
```

## 语音识别模型选择

| 模型 | 体积 | 速度 | 建议 |
|------|------|------|------|
| tiny | ~75MB | 最快 | 只求速度 |
| base | ~145MB | 快 | 口音轻、清晰对白 |
| small | ~500MB | 适中 | **默认，准确率与速度平衡** |
| medium | ~1.5GB | 慢 | 口音重、背景嘈杂 |

## 离线翻译速度参考

测试机：Ryzen 7 4700U（8 核，纯 CPU）

| 档位 | 模型体积 | 单句耗时 | 40 分钟剧集 |
|------|----------|----------|-------------|
| `Hy-MT2-1.8B` | 1.1GB | 0.6~0.8 秒 | 4~6 分钟 |
| `Hunyuan-MT-7B` | 4.3GB | 约 2.5 秒 | 15~19 分钟 |

换到带独显的机器，7B 可降到 0.2~0.4 秒/句。

## 打包成 exe

```powershell
python tools\build_exe.py
```

产物在 `dist\VideoSubtitleTool\`：`VideoSubtitleTool.exe` + `_internal\`（Python 运行时）+ `bin\` + `models\` + `data\`，整个文件夹可直接拷到别的 64 位 Win10/11 使用。采用 PyInstaller `--onedir` 而非单文件——模型有 6GB，单文件每次启动都要解包到临时目录。

## 常见问题

- **提示找不到 ffmpeg**：把 `ffmpeg.exe`、`ffprobe.exe` 放进 `bin\`，或加入 PATH。
- **在线翻译慢或部分失败**：免费接口有频率限制（常见 HTTP 429），程序会退避重试；也可切到离线模型。
- **离线翻译报“模型缺失”**：下载对应 GGUF 到 `models\hy-mt2\` 或 `models\hy-mt2-7b\`。
- **视频没有内嵌字幕**：正常，「自动」模式会转语音识别。
- **识别不准**：换 `medium` 模型，或提高对白音量。
- **图形字幕（PGS/VOBSUB）**：属于图片字幕，无法提取文字，程序会提示并转语音识别。
- **杀毒软件误报**：便携 Python 与 ffmpeg 属常见误报对象，可把目录加入信任。
- **ASS 在播放器里挤成一行**：PotPlayer 若把字幕渲染设为「在视频上直接输出」会吃掉 `\N`，改用 libass 渲染或直接用硬字幕版本。

## 许可

未声明许可证前，默认保留所有权利；如需开源协议（MIT / Apache-2.0 等）可自行添加 `LICENSE` 文件。
