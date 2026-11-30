"""中英词典 / 双向翻译：复用 subtrans.localmt 的本地 llama.cpp 引擎。

方向自动判断：输入里有中文 → 译成英文；否则（英文、数字、符号）→ 译成中文。
单词/短语给出多义项（分号分隔），整句给出自然译文。
"""

from __future__ import annotations

import re
import threading
import time
from dataclasses import dataclass, field

from . import localmt

EN2ZH = "en2zh"
ZH2EN = "zh2en"

DIRECTION_LABELS = {EN2ZH: "英文 → 中文", ZH2EN: "中文 → 英文"}

MAX_CHARS = 1000

_CJK = re.compile(r"[\u4e00-\u9fff]")
_LATIN = re.compile(r"[A-Za-z]")
_SENTENCE_PUNCT = re.compile(r"[。．.!?！？,，;；:：\n\r]")


def count_cjk(text: str) -> int:
    return len(_CJK.findall(text))


def count_latin(text: str) -> int:
    return len(_LATIN.findall(text))


def detect_language(text: str) -> str:
    """返回 "zh" 或 "en"。

    只要句子里有中文，就按中文处理（允许夹杂 App、UI、iPhone 这类词），
    纯英文/数字/符号一律按英文处理。
    """
    return "zh" if count_cjk(text) else "en"


def direction_for(text: str, mode: str = "auto") -> str:
    if mode in (EN2ZH, ZH2EN):
        return mode
    return ZH2EN if detect_language(text) == "zh" else EN2ZH


def is_word(text: str, lang: str) -> bool:
    """单词/短语 → 走词典式多义项；带标点或过长 → 走整句翻译。"""
    t = text.strip()
    if not t or len(t) > 40:
        return False
    if _SENTENCE_PUNCT.search(t):
        return False
    if lang == "en":
        return len(t.split()) <= 3 and len(t) <= 32
    return len(re.sub(r"\s", "", t)) <= 4


SYSTEM_ZH = (
    "你是简明英汉词典与翻译。只用简体中文作答，译文准确、自然，"
    "只输出译文或释义，不要解释、不要例句、不要重复题干。"
)
SYSTEM_DICT_EN = (
    "你是简明汉英词典。只用英文作答，只给对应说法，不要解释、不要例句、不要重复题干。"
)
SYSTEM_EN = (
    "You are a professional Chinese-English translator. "
    "Answer in natural idiomatic English only, without explanation or examples."
)

WORD_ZH_PROMPT = "「{word}」最常用的三个中文意思，用分号隔开："
WORD_EN_PROMPT = "「{word}」的英文说法（最多三个，用分号隔开）："
WORD_EN_PROMPT_RETRY = "用英文怎么说「{word}」？给两三个常见说法，用分号隔开："

SENT_ZH_PROMPT = "把下面的英文翻译成简体中文：\n\n{text}"
SENT_ZH_STRICT = "请把下面的英文翻译成简体中文，只输出中文译文，不要保留英文：\n\n{text}"
SENT_EN_PROMPT = "Translate the following Chinese text into English:\n\n{text}"
SENT_EN_STRICT = (
    "Translate the following Chinese text into English. "
    "Output English only, keep product names and numbers unchanged:\n\n{text}"
)


class DictError(RuntimeError):
    pass


@dataclass
class Result:
    source: str
    lang: str
    direction: str
    word: bool
    output: str                 # 可直接复制的单行文本
    senses: list[str] = field(default_factory=list)
    seconds: float = 0.0
    tier: str = "fast"
    engine: str = ""

    @property
    def direction_label(self) -> str:
        return DIRECTION_LABELS.get(self.direction, self.direction)

    @property
    def mode_label(self) -> str:
        return "单词释义" if self.word else "整句译文"


def _to_simplified(text: str) -> str:
    try:
        import zhconv

        return zhconv.convert(text, "zh-cn")
    except Exception:  # noqa: BLE001
        return text


def _flatten(text: str) -> str:
    lines = [ln.strip() for ln in text.replace("\r", "").splitlines() if ln.strip()]
    return " ".join(lines)


def _strip_echo(text: str, source: str) -> str:
    """去掉模型复读题干的前缀，如「book」的常见中文释义："""
    text = text.strip()
    text = re.sub(
        r"^(?:译文|翻译|中文译文|英文译文|Translation|English|Chinese)\s*[:：]\s*",
        "", text, flags=re.IGNORECASE,
    )
    text = re.sub(
        r"^[「『\"“'][^」』\"”'\n]{1,40}[」』\"”']\s*(?:的)?"
        r"(?:常见|最常用|中文|英文|英文词|中文意思|释义|意思|翻译)?(?:\s*[:：])?\s*",
        "", text,
    )
    text = re.sub(r"^(?:最常用的|常见)(?:三个|3 个)?(?:中文|英文)?(?:意思|释义|表达)?\s*[:：]?\s*", "", text)
    text = re.sub(
        r"^(?:The\s+)?(?:two|three|3)\s+most\s+common\s+(?:English\s+)?"
        r"(?:equivalents|translations|words|expressions)[^:：]{0,40}[:：]\s*",
        "", text, flags=re.IGNORECASE,
    )
    text = re.sub(r"^\d+\s*[.、)]\s*", "", text)
    text = re.sub(r"^[•·\-*]+\s*", "", text)
    text = text.strip().strip("\"'“”‘’")
    s = source.strip()
    if s and text.lower().startswith(s.lower()) and len(text) > len(s):
        text = text[len(s):].lstrip(" ：:，,的")
    return text.strip()


def _clean_senses(raw: str, lang: str, source: str) -> list[str]:
    text = _to_simplified(raw) if lang == "zh" else raw
    text = _strip_echo(_flatten(text), source)
    # "义项 2. xxx" 这种行内编号统一变成分隔符
    text = re.sub(r"\s+\d{1,2}\s*[.、)）]\s+", "；", text)
    parts = re.split(r"[；;、|]+", text)
    # 模型偶尔用逗号 / and 罗列，如 "power bank, portable charger and battery"
    if len(parts) == 1 and ", " in parts[0]:
        parts = re.split(r",\s*(?:and\s+)?", parts[0])
    out: list[str] = []
    seen: set[str] = set()
    for part in parts:
        part = part.strip().strip("\"'“”‘’ ")
        part = re.sub(r"^(?:词性|词类|part of speech)\s*[:：]\s*", "", part, flags=re.IGNORECASE)
        part = re.sub(r"^\d+\s*[.、)]\s*", "", part).strip()
        part = part.strip("。.，, ")
        if not part or len(part) > 24:
            continue
        if lang == "zh":
            if not count_cjk(part) or count_latin(part) > count_cjk(part) * 2:
                continue
        else:
            if count_cjk(part) or not count_latin(part):
                continue
        key = part.lower() if lang == "en" else part
        if key in seen:
            continue
        seen.add(key)
        out.append(part)
    return out[:4]


def _clean_sentence(raw: str, lang: str, source: str) -> str:
    text = raw.strip()
    text = re.sub(
        r"^(?:译文|翻译|中文译文|英文译文|Translation|English|Chinese)\s*[:：]\s*",
        "", text, flags=re.IGNORECASE,
    )
    text = text.strip().strip("\"'“”")
    text = _flatten(text) if lang == "en" else "".join(
        ln.strip() for ln in text.replace("\r", "").splitlines() if ln.strip()
    )
    text = text.strip()
    if lang == "zh":
        text = _to_simplified(text)
    if len(text) >= 2 and text[0] in "“\"'" and text[-1] in "”\"'":
        text = text[1:-1].strip()
    return text


def _same(a: str, b: str) -> bool:
    def norm(s: str) -> str:
        return re.sub(r"[\s。.，,！!？?；;：:\"'“”]", "", s).lower()

    return norm(a) == norm(b)


class Translator:
    """面向词典场景的翻译器：内部仍是常驻的 llama.cpp 服务。"""

    def __init__(self, log=None):
        self.log = log or (lambda msg: None)
        self.tier = localmt.DEFAULT_TIER
        self._lock = threading.Lock()

    def preload(self, tier: str | None = None) -> str:
        if tier:
            self.tier = tier
        srv = localmt.shared_server(log=self.log)
        srv.start(self.tier)
        return localmt.model_label(self.tier)

    def translate(self, text: str, mode: str = "auto", tier: str | None = None) -> Result:
        source = text.strip()
        if not source:
            raise DictError("请先输入要翻译的内容")
        if len(source) > MAX_CHARS:
            raise DictError(f"内容太长（{len(source)} 字），请控制在 {MAX_CHARS} 字以内")
        if not count_cjk(source) and not count_latin(source):
            raise DictError("输入里没有可翻译的英文或中文")
        if tier:
            self.tier = tier
        lang = "zh" if mode == ZH2EN else ("en" if mode == EN2ZH else detect_language(source))
        direction = ZH2EN if lang == "zh" else EN2ZH
        word = is_word(source, lang)
        if not self._lock.acquire(blocking=False):
            raise DictError("上一次翻译还没结束，请稍等")
        try:
            t0 = time.time()
            srv = localmt.shared_server(log=self.log)
            srv.start(self.tier)
            label = localmt.model_label(self.tier)
            output, senses = self._run(source, lang, word)
            return Result(
                source=source, lang=lang, direction=direction, word=word,
                output=output, senses=senses, seconds=time.time() - t0,
                tier=self.tier, engine=label,
            )
        finally:
            self._lock.release()

    # ---------- 具体请求 ----------
    def _run(self, source: str, lang: str, word: bool) -> tuple[str, list[str]]:
        last_err: str | None = None
        for attempt in range(2):
            try:
                if word:
                    raw = self._ask_word(source, lang, attempt)
                    senses = _clean_senses(raw, "zh" if lang == "en" else "en", source)
                    if not senses:
                        raise DictError("没有取到释义")
                    output = "；".join(senses) if lang == "en" else "; ".join(senses)
                    return output, senses
                raw = self._ask_sentence(source, lang, attempt)
                target = "zh" if lang == "en" else "en"
                out = _clean_sentence(raw, target, source)
                self._validate(out, target, source)
                return out, []
            except DictError as exc:
                last_err = str(exc)
                if "缺少" in last_err or "上次翻译" in last_err:
                    raise
            except Exception as exc:  # noqa: BLE001
                last_err = str(exc)
                self.log(f"词典翻译出错：{exc}")
        raise DictError(last_err or "翻译失败")

    def _validate(self, out: str, target: str, source: str) -> None:
        if target == "zh":
            if not out or not count_cjk(out):
                raise DictError("模型没有返回中文，请重试")
            if _same(out, source):
                raise DictError("模型原样返回了原文，请重试或换个说法")
        else:
            if not out or not count_latin(out):
                raise DictError("模型没有返回英文，请重试")
            if count_cjk(out) > 0:
                raise DictError("英文译文里混入了中文，请重试")
            if _same(out, source):
                raise DictError("模型原样返回了原文，请重试或换个说法")

    def _ask_word(self, source: str, lang: str, attempt: int) -> str:
        if lang == "en":
            system, prompt, temp = SYSTEM_ZH, WORD_ZH_PROMPT.format(word=source), 0.2
            if attempt:
                prompt = prompt.replace("三个", "两三个")
        else:
            system, temp = SYSTEM_DICT_EN, 0.2
            template = WORD_EN_PROMPT if attempt == 0 else WORD_EN_PROMPT_RETRY
            prompt = template.format(word=source)
        return self._post(system, prompt, temp, 120)

    def _ask_sentence(self, source: str, lang: str, attempt: int) -> str:
        tokens = max(160, min(768, int(len(source) * 2.5) + 96))
        if lang == "en":
            system = SYSTEM_ZH
            prompt = (SENT_ZH_PROMPT if attempt == 0 else SENT_ZH_STRICT).format(text=source)
        else:
            system = SYSTEM_EN
            prompt = (SENT_EN_PROMPT if attempt == 0 else SENT_EN_STRICT).format(text=source)
        return self._post(system, prompt, 0.3 if attempt == 0 else 0.15, tokens)

    def _post(self, system: str, prompt: str, temperature: float, max_tokens: int) -> str:
        import json
        import urllib.error
        import urllib.request

        payload = {
            "messages": [
                {"role": "system", "content": system},
                {"role": "user", "content": prompt},
            ],
            "temperature": temperature,
            "top_p": 0.7,
            "top_k": 20,
            "repetition_penalty": 1.05,
            "max_tokens": max_tokens,
            "stream": False,
        }
        srv = localmt.shared_server()
        for attempt in range(2):
            try:
                req = urllib.request.Request(
                    f"http://127.0.0.1:{srv.port}/v1/chat/completions",
                    data=json.dumps(payload).encode("utf-8"),
                    headers={"Content-Type": "application/json"},
                )
                with urllib.request.urlopen(req, timeout=180) as resp:
                    data = json.loads(resp.read().decode("utf-8", "replace"))
                return data["choices"][0]["message"]["content"]
            except (urllib.error.URLError, TimeoutError, OSError, KeyError, IndexError,
                    ValueError) as exc:
                if attempt == 0:
                    time.sleep(0.4)
                    srv.start(self.tier)
                    continue
                raise DictError(f"翻译引擎没有响应：{exc}") from exc
        raise DictError("翻译引擎没有响应")


_translator: Translator | None = None
_lock = threading.Lock()


def shared_translator(log=None) -> Translator:
    global _translator
    with _lock:
        if _translator is None:
            _translator = Translator(log=log)
        elif log is not None:
            _translator.log = log
    return _translator


def availability_note(tier: str = localmt.DEFAULT_TIER) -> str:
    return localmt.availability_note(tier)
