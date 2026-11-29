"""自建/远程翻译服务：NAS 上或公网部署的翻译 API。

支持两类最常见的形式，用户在界面里选某一套服务作为「翻译资源」：
- OpenAI 兼容（/v1/chat/completions）：llama.cpp server、Ollama、LM Studio、
  vLLM、Xinference、one-api / new-api 网关、各家云厂商的兼容接口。
- LibreTranslate（/translate）：自建最省事的传统机器翻译服务。

服务配置保存在 data\\config.json 的 remote_services 列表里，每项形如：
    {"name": "NAS 上的 Qwen", "kind": "openai", "base_url": "http://192.168.1.10:8080",
     "model": "qwen2.5-7b", "api_key": "", "timeout": 60}
"""

from __future__ import annotations

import json
import time
import urllib.error
import urllib.request
from concurrent.futures import ThreadPoolExecutor

KINDS = {
    "openai": "OpenAI 兼容（llama.cpp / Ollama / LM Studio / one-api）",
    "libretranslate": "LibreTranslate（传统机器翻译，自建简单）",
}

WORKERS = 4
MAX_TOKENS = 220


class RemoteError(RuntimeError):
    pass


# ---------------- 配置项 ----------------


def normalize(entry: dict) -> dict | None:
    """把一条用户填写的数据整理成可用配置；地址缺失就返回 None。"""
    base = str(entry.get("base_url") or "").strip().rstrip("/")
    if not base:
        return None
    if not base.startswith(("http://", "https://")):
        base = "http://" + base
    kind = str(entry.get("kind") or "openai").strip()
    if kind not in KINDS:
        kind = "openai"
    name = str(entry.get("name") or "").strip() or base
    try:
        timeout = int(float(entry.get("timeout") or 60))
    except (TypeError, ValueError):
        timeout = 60
    return {
        "name": name,
        "kind": kind,
        "base_url": base,
        "model": str(entry.get("model") or "").strip(),
        "api_key": str(entry.get("api_key") or "").strip(),
        "timeout": max(10, min(timeout, 600)),
    }


def normalize_all(items) -> list[dict]:
    out: list[dict] = []
    seen: set[str] = set()
    for item in items or []:
        if not isinstance(item, dict):
            continue
        svc = normalize(item)
        if not svc:
            continue
        key = svc["name"] + "\x1f" + svc["base_url"]
        if key in seen:
            continue
        seen.add(key)
        out.append(svc)
    return out


def find(services: list[dict], name: str) -> dict | None:
    for svc in services:
        if svc.get("name") == name:
            return svc
    return None


def describe(svc: dict | None) -> str:
    if not svc:
        return "未配置翻译服务，请在「翻译资源」里添加"
    kind = KINDS.get(svc.get("kind", "openai"), "")
    model = svc.get("model") or "默认模型"
    return f"{svc['base_url']} · {kind.split('（')[0]} · {model}"


# ---------------- 请求 ----------------


def _headers(svc: dict) -> dict:
    headers = {"Content-Type": "application/json", "Accept": "application/json"}
    if svc.get("api_key"):
        headers["Authorization"] = f"Bearer {svc['api_key']}"
    return headers


def _endpoint(svc: dict) -> str:
    base = svc["base_url"]
    if svc.get("kind") == "libretranslate":
        if base.endswith("/translate"):
            return base
        return base + "/translate"
    if base.endswith("/chat/completions"):
        return base
    if base.endswith("/v1"):
        return base + "/chat/completions"
    return base + "/v1/chat/completions"


def _post(url: str, payload: dict, headers: dict, timeout: int) -> str:
    data = json.dumps(payload, ensure_ascii=False).encode("utf-8")
    req = urllib.request.Request(url, data=data, headers=headers, method="POST")
    try:
        with urllib.request.urlopen(req, timeout=timeout) as resp:
            return resp.read().decode("utf-8", "replace")
    except urllib.error.HTTPError as exc:
        body = ""
        try:
            body = exc.read().decode("utf-8", "replace")[:160]
        except Exception:  # noqa: BLE001
            pass
        raise RemoteError(f"HTTP {exc.code} {exc.reason} {body}".strip()) from exc
    except (urllib.error.URLError, TimeoutError, OSError) as exc:
        raise RemoteError(f"连接失败：{exc}") from exc


def _chat_prompt(text: str, prev: str, terms_text: str) -> str:
    from .localmt import PROMPT

    ctx = f"上一句（仅作参考，不要翻译它）：{prev}\n" if prev and len(prev) < 120 else ""
    return PROMPT.format(text=text, terms=terms_text, ctx=ctx)


def _parse_chat(raw: str) -> str:
    try:
        data = json.loads(raw)
        choice = (data.get("choices") or [{}])[0]
        msg = choice.get("message") or {}
        content = msg.get("content")
        if isinstance(content, list):  # 部分网关返回分段内容
            content = "".join(
                seg.get("text", "") for seg in content if isinstance(seg, dict)
            )
        if not content:
            content = choice.get("text") or ""
        return str(content).strip()
    except (json.JSONDecodeError, KeyError, IndexError, TypeError) as exc:
        raise RemoteError(f"返回格式异常：{raw[:80]}") from exc


def _target_lang(target: str, kind: str) -> str:
    if kind == "libretranslate":
        return "zh" if target.lower().startswith("zh") else target
    return target


class RemoteProvider:
    """一套远程服务的翻译通道，逐句并发请求，失败的行留空由上层统计。"""

    def __init__(self, service: dict, log=None):
        self.svc = normalize(service) or {}
        if not self.svc:
            raise RemoteError("翻译服务地址为空")
        self.log = log or (lambda msg: None)
        self.bad_lines = 0

    def _translate_one(self, text: str, target: str, prev: str = "",
                       terms: dict | None = None, attempt: int = 0) -> str:
        from .localmt import PROMPT_STRICT, matching_terms, terms_prompt

        kind = self.svc.get("kind", "openai")
        if kind == "libretranslate":
            payload = {
                "q": text,
                "source": "en",
                "target": _target_lang(target, kind),
                "format": "text",
            }
            if self.svc.get("api_key"):
                payload["api_key"] = self.svc["api_key"]
            raw = _post(_endpoint(self.svc), payload, _headers(self.svc),
                        self.svc["timeout"])
            try:
                data = json.loads(raw)
            except json.JSONDecodeError as exc:
                raise RemoteError(f"返回格式异常：{raw[:80]}") from exc
            if data.get("error"):
                raise RemoteError(str(data["error"])[:120])
            out = str(data.get("translatedText") or "").strip()
            if not out:
                raise RemoteError("未返回译文")
            return _tidy(out)

        terms_text = terms_prompt(matching_terms(text, terms)) if terms else ""
        prompt = (_chat_prompt(text, prev, terms_text) if attempt == 0
                  else PROMPT_STRICT.format(terms="", text=text))
        payload = {
            "messages": [
                {"role": "system",
                 "content": "你是专业的影视字幕译者，译文简洁自然、口语化，只输出译文。"},
                {"role": "user", "content": prompt},
            ],
            "temperature": 0.5 if attempt == 0 else 0.3,
            "max_tokens": MAX_TOKENS,
            "stream": False,
        }
        if self.svc.get("model"):
            payload["model"] = self.svc["model"]
        raw = _post(_endpoint(self.svc), payload, _headers(self.svc),
                    self.svc["timeout"])
        content = _parse_chat(raw)
        return _clean(content)

    def translate_batch(self, texts: list[str], target: str = "zh-CN",
                        cancel=None, prev: list[str] | None = None) -> list[str]:
        if not texts:
            return []
        from .localmt import load_terms

        terms = load_terms()
        out: list[str] = [""] * len(texts)

        def one(i: int) -> str:
            if cancel is not None and cancel.is_set():
                return ""
            p = prev[i] if prev and i < len(prev) else ""
            last: Exception | None = None
            for attempt in range(2):
                try:
                    return self._translate_one(texts[i], target, p, terms, attempt)
                except RemoteError as exc:
                    last = exc
                    if attempt == 0:
                        time.sleep(0.4)
            if last:
                self.log(f"「{self.svc['name']}」这条没译出来：{last}")
            self.bad_lines += 1
            return ""

        with ThreadPoolExecutor(max_workers=WORKERS) as pool:
            futures = [pool.submit(one, i) for i in range(len(texts))]
            for i, fut in enumerate(futures):
                try:
                    out[i] = fut.result()
                except Exception:  # noqa: BLE001
                    out[i] = ""
        return out


def test_service(service: dict) -> tuple[bool, str]:
    """界面上「测试连接」用：译一句短句，确认服务真的能用。"""
    svc = normalize(service)
    if not svc:
        return False, "请先填写服务地址"
    try:
        provider = RemoteProvider(svc)
        out = provider.translate_batch(["Welcome to this subtitle extraction test."])
        if out and out[0]:
            return True, f"连接正常，示例译文：{out[0]}"
        return False, "服务有响应，但这句没译出来（检查模型名 / 语言对）"
    except RemoteError as exc:
        return False, str(exc)
    except Exception as exc:  # noqa: BLE001
        return False, f"测试失败：{exc}"


# ---------------- 译文清理 ----------------


def _clean(text: str) -> str:
    """LLM 译文清洗：去前缀/引号/多行，并确认确实给出了中文。"""
    text = (text or "").strip()
    for prefix in ("译文：", "翻译：", "Translation:", "Chinese:"):
        if text.startswith(prefix):
            text = text[len(prefix):].strip()
    if len(text) >= 2 and text[0] in "“\"'" and text[-1] in "”\"'":
        text = text[1:-1].strip()
    lines = [ln.strip() for ln in text.splitlines() if ln.strip()]
    if lines:
        text = " ".join(lines)
    if not text:
        raise RemoteError("服务返回了空译文")
    if not any("\u4e00" <= ch <= "\u9fff" for ch in text):
        raise RemoteError("返回的不是中文译文")
    cjk = sum(1 for ch in text if "\u4e00" <= ch <= "\u9fff")
    latin = sum(1 for ch in text if ch.isascii() and ch.isalpha())
    if latin > cjk * 1.6:
        raise RemoteError("译文里英文过多，疑似没有真翻译")
    return _tidy(text)


def _tidy(text: str) -> str:
    from .localmt import _tidy as local_tidy

    return local_tidy(text)
