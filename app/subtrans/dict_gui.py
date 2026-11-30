"""中英词典（Tkinter 单窗口）。

复用「视频字幕工具」的离线翻译引擎，不联网：
输入中文 → 输出英文，输入英文 → 输出中文；单词给多义项，整句给译文。
"""

from __future__ import annotations

import ctypes
import json
import os
import queue
import threading

import tkinter as tk
from tkinter import messagebox, ttk

from . import dict as D
from . import localmt
from .paths import DATA_DIR, ensure_dirs

BG = "#f2f4f7"
CARD = "#ffffff"
BORDER = "#e3e7ee"
TEXT = "#111827"
MUTED = "#6b7280"
FAINT = "#9aa3af"
ACCENT = "#2563eb"
ACCENT_DARK = "#1d4ed8"
SOFT = "#eef4ff"
OK_GREEN = "#15803d"
WARN = "#b45309"
ERR_RED = "#b91c1c"

STATE_FILE = DATA_DIR / "dict_state.json"

DIR_MODES = {"自动识别": "auto", "英 → 中": D.EN2ZH, "中 → 英": D.ZH2EN}
TIER_LABELS = {
    "fast": f"{localmt.model_label('fast')}（快）",
    "quality": f"{localmt.model_label('quality')}（质量优先）",
}
TIER_KEYS = {v: k for k, v in TIER_LABELS.items()}
PLACEHOLDER = "输入英文或中文，单词、短语、整句都可以…"


def _enable_dpi_awareness() -> None:
    if os.name != "nt":
        return
    try:
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except Exception:  # noqa: BLE001
        pass


def _load_state() -> dict:
    try:
        data = json.loads(STATE_FILE.read_text("utf-8"))
        return data if isinstance(data, dict) else {}
    except (OSError, json.JSONDecodeError):
        return {}


def _save_state(data: dict) -> None:
    try:
        DATA_DIR.mkdir(parents=True, exist_ok=True)
        STATE_FILE.write_text(json.dumps(data, ensure_ascii=False, indent=2), "utf-8")
    except OSError:
        pass


class DictApp:
    def __init__(self, root: tk.Tk):
        self.root = root
        ensure_dirs()
        self.state = _load_state()
        self.queue: queue.Queue = queue.Queue()
        self.busy = False
        self.engine_ok = False
        self.engine_label = ""
        self.active_tier = str(self.state.get("tier", localmt.DEFAULT_TIER))
        self.history: list[dict] = [
            h for h in self.state.get("history", []) if isinstance(h, dict)
        ][:50]
        self._placeholder_on = False
        self._last_result: D.Result | None = None
        self._has_output = False
        self._detect_job: str | None = None

        self.family = "Microsoft YaHei UI" if os.name == "nt" else "Sans"
        self._setup_window()
        self._setup_style()
        self._build_ui()
        self._fill_history()
        self.root.protocol("WM_DELETE_WINDOW", self._on_close)
        self.root.after(80, self._poll_queue)
        self._boot_engine()

    # ---------------- 窗口 ----------------
    def _setup_window(self) -> None:
        self.root.title("中英词典")
        self.root.configure(bg=BG)
        geom = self.state.get("geometry")
        if isinstance(geom, str) and "x" in geom:
            self.root.geometry(geom)
        else:
            sw, sh = self.root.winfo_screenwidth(), self.root.winfo_screenheight()
            w, h = min(1040, sw - 80), min(720, sh - 100)
            self.root.geometry(f"{w}x{h}+{(sw - w) // 2}+{(sh - h) // 3}")
        self.root.minsize(880, 600)
        self.ontop_var = tk.BooleanVar(value=bool(self.state.get("ontop", False)))
        self.root.attributes("-topmost", self.ontop_var.get())

    def _setup_style(self) -> None:
        style = ttk.Style(self.root)
        for name in ("vista", "winnative", "xpnative", "clam"):
            try:
                style.theme_use(name)
                break
            except tk.TclError:
                continue
        base = (self.family, 10)
        self.root.option_add("*Font", base)
        style.configure(".", font=base)
        style.configure("TCombobox", padding=(4, 3))
        style.configure("Vertical.TScrollbar", arrowsize=14)

    # ---------------- 布局 ----------------
    def _build_ui(self) -> None:
        outer = tk.Frame(self.root, bg=BG, padx=18, pady=14)
        outer.pack(fill="both", expand=True)
        outer.columnconfigure(0, weight=1)
        outer.rowconfigure(1, weight=1)

        self._build_header(outer)

        body = tk.Frame(outer, bg=BG)
        body.grid(row=1, column=0, sticky="nsew")
        body.columnconfigure(0, weight=1)
        body.rowconfigure(0, weight=1)

        left = tk.Frame(body, bg=BG)
        left.grid(row=0, column=0, sticky="nsew")
        left.columnconfigure(0, weight=1)
        left.rowconfigure(1, weight=0)
        left.rowconfigure(2, weight=1)

        self._build_input_card(left)
        self._build_result_card(left)
        self._build_sidebar(body)
        self._build_statusbar(outer)

    def _build_header(self, parent: tk.Frame) -> None:
        header = tk.Frame(parent, bg=BG)
        header.grid(row=0, column=0, sticky="ew", pady=(0, 12))
        header.columnconfigure(0, weight=1)

        left = tk.Frame(header, bg=BG)
        left.grid(row=0, column=0, sticky="w")
        tk.Label(left, text="中英词典", bg=BG, fg=TEXT,
                 font=(self.family, 18, "bold")).pack(anchor="w")
        tk.Label(
            left,
            text="离线运行 · 自动判断中英方向 · 单词给释义，整句给译文",
            bg=BG, fg=MUTED, font=(self.family, 9),
        ).pack(anchor="w", pady=(3, 0))

        right = tk.Frame(header, bg=BG)
        right.grid(row=0, column=1, sticky="e")
        self.ontop_check = tk.Checkbutton(
            right, text="窗口置顶", variable=self.ontop_var, command=self._toggle_ontop,
            bg=BG, fg=MUTED, activebackground=BG, selectcolor=CARD,
            font=(self.family, 9), bd=0, highlightthickness=0, cursor="hand2",
        )
        self.ontop_check.pack(side="right", padx=(12, 0))

    def _build_input_card(self, parent: tk.Frame) -> None:
        card = tk.Frame(parent, bg=CARD, highlightthickness=1,
                        highlightbackground=BORDER, highlightcolor=BORDER)
        card.grid(row=0, column=0, sticky="ew")
        card.columnconfigure(0, weight=1)

        head = tk.Frame(card, bg=CARD)
        head.grid(row=0, column=0, sticky="ew", padx=16, pady=(12, 0))
        head.columnconfigure(1, weight=1)
        tk.Label(head, text="原文", bg=CARD, fg=TEXT,
                 font=(self.family, 11, "bold")).grid(row=0, column=0, sticky="w")
        self.badge = tk.Label(head, text="等待输入", bg=CARD, fg=FAINT,
                              font=(self.family, 9))
        self.badge.grid(row=0, column=1, sticky="e", padx=(0, 12))
        self.mode_box = ttk.Combobox(head, values=list(DIR_MODES), state="readonly",
                                     width=9, font=(self.family, 9))
        self.mode_box.grid(row=0, column=2, sticky="e")
        saved_mode = str(self.state.get("mode", "自动识别"))
        self.mode_box.set(saved_mode if saved_mode in DIR_MODES else "自动识别")
        self.mode_box.bind("<<ComboboxSelected>>", self._on_mode_change)

        text_wrap = tk.Frame(card, bg=CARD, padx=16)
        text_wrap.grid(row=1, column=0, sticky="ew", pady=(8, 0))
        text_wrap.columnconfigure(0, weight=1)
        self.input = tk.Text(
            text_wrap, height=6, wrap="word", bg=CARD, fg=TEXT, relief="flat",
            font=(self.family, 12), undo=True, insertbackground=TEXT,
            padx=0, pady=2, highlightthickness=0, bd=0, spacing1=2, spacing3=3,
        )
        self.input.grid(row=0, column=0, sticky="ew")
        scroll = ttk.Scrollbar(text_wrap, orient="vertical", command=self.input.yview)
        scroll.grid(row=0, column=1, sticky="ns")
        self.input.configure(yscrollcommand=scroll.set)

        self.input.bind("<<Modified>>", self._on_input_modified)
        self.input.bind("<Control-Return>", self._on_translate_key)
        self.input.bind("<KP_Enter>", self._on_translate_key)
        self.input.bind("<Escape>", self._clear_input)
        self.input.bind("<FocusIn>", self._placeholder_focus_in)
        self.input.bind("<FocusOut>", self._placeholder_focus_out)
        self.root.bind("<Control-Shift-C>", lambda e: self._copy())
        self._show_placeholder()

        foot = tk.Frame(card, bg=CARD, padx=16)
        foot.grid(row=2, column=0, sticky="ew", pady=(6, 12))
        foot.columnconfigure(1, weight=1)
        self.count_label = tk.Label(foot, text=f"0 / {D.MAX_CHARS}", bg=CARD,
                                    fg=FAINT, font=(self.family, 9))
        self.count_label.grid(row=0, column=0, sticky="w")
        tk.Label(foot, text="Ctrl+Enter 翻译 · Esc 清空", bg=CARD, fg=FAINT,
                 font=(self.family, 9)).grid(row=0, column=1, sticky="e", padx=(0, 12))

        self.clear_btn = tk.Button(
            foot, text="清空", command=self._clear_input, bg=CARD, fg=MUTED,
            activebackground="#f3f4f6", activeforeground=TEXT, relief="flat",
            bd=0, padx=14, pady=6, cursor="hand2", font=(self.family, 10),
        )
        self.clear_btn.grid(row=0, column=2, sticky="e", padx=(0, 8))

        self.translate_btn = tk.Button(
            foot, text="翻  译", command=self.translate, bg=ACCENT, fg="#ffffff",
            activebackground=ACCENT_DARK, activeforeground="#ffffff", relief="flat",
            bd=0, padx=26, pady=6, cursor="hand2", font=(self.family, 10, "bold"),
            disabledforeground="#dbeafe",
        )
        self.translate_btn.grid(row=0, column=3, sticky="e")

    def _build_result_card(self, parent: tk.Frame) -> None:
        card = tk.Frame(parent, bg=CARD, highlightthickness=1,
                        highlightbackground=BORDER, highlightcolor=BORDER)
        card.grid(row=2, column=0, sticky="nsew", pady=(10, 0))
        card.columnconfigure(0, weight=1)
        card.rowconfigure(1, weight=1)

        head = tk.Frame(card, bg=CARD)
        head.grid(row=0, column=0, sticky="ew", padx=16, pady=(12, 0))
        head.columnconfigure(1, weight=1)
        tk.Label(head, text="译文", bg=CARD, fg=TEXT,
                 font=(self.family, 11, "bold")).grid(row=0, column=0, sticky="w")
        self.meta_label = tk.Label(head, text="", bg=CARD, fg=FAINT,
                                   font=(self.family, 9))
        self.meta_label.grid(row=0, column=1, sticky="e", padx=(0, 12))
        self.copy_btn = tk.Button(
            head, text="复制", command=self._copy, bg=CARD, fg=ACCENT,
            activebackground=SOFT, activeforeground=ACCENT_DARK, relief="flat",
            bd=0, padx=10, pady=2, cursor="hand2", font=(self.family, 9),
        )
        self.copy_btn.grid(row=0, column=2, sticky="e")

        wrap = tk.Frame(card, bg=CARD, padx=16)
        wrap.grid(row=1, column=0, sticky="nsew", pady=(8, 14))
        wrap.columnconfigure(0, weight=1)
        wrap.rowconfigure(0, weight=1)
        self.output = tk.Text(
            wrap, wrap="word", bg=CARD, fg=TEXT, relief="flat", bd=0,
            font=(self.family, 14), state="disabled", highlightthickness=0,
            padx=0, pady=2, spacing1=4, spacing3=6, cursor="arrow",
        )
        self.output.grid(row=0, column=0, sticky="nsew")
        self.output.tag_configure("bullets", foreground=ACCENT,
                                 font=(self.family, 14, "bold"))
        self.output.tag_configure("sense", foreground=TEXT, font=(self.family, 14))
        self.output.tag_configure("sentence", foreground=TEXT, font=(self.family, 14))
        self.output.tag_configure("empty", foreground=FAINT, font=(self.family, 11))
        out_scroll = ttk.Scrollbar(wrap, orient="vertical", command=self.output.yview)
        out_scroll.grid(row=0, column=1, sticky="ns")
        self.output.configure(yscrollcommand=out_scroll.set)
        self._set_output_placeholder()

    def _build_sidebar(self, parent: tk.Frame) -> None:
        side = tk.Frame(parent, bg=CARD, width=250, highlightthickness=1,
                        highlightbackground=BORDER, highlightcolor=BORDER)
        side.grid(row=0, column=1, sticky="ns", padx=(12, 0))
        side.pack_propagate(False)
        side.columnconfigure(0, weight=1)
        side.rowconfigure(2, weight=1)

        head = tk.Frame(side, bg=CARD)
        head.grid(row=0, column=0, sticky="ew", padx=14, pady=(12, 6))
        head.columnconfigure(0, weight=1)
        tk.Label(head, text="历史记录", bg=CARD, fg=TEXT,
                 font=(self.family, 11, "bold")).grid(row=0, column=0, sticky="w")
        self.clear_hist_btn = tk.Button(
            head, text="清空", command=self._clear_history, bg=CARD, fg=FAINT,
            activebackground=CARD, activeforeground=ERR_RED, relief="flat", bd=0,
            padx=6, cursor="hand2", font=(self.family, 9),
        )
        self.clear_hist_btn.grid(row=0, column=1, sticky="e")

        tk.Label(side, text="点一下查看，双击回填原文", bg=CARD, fg=FAINT,
                 font=(self.family, 8)).grid(row=1, column=0, sticky="w", padx=14, pady=(0, 6))

        list_wrap = tk.Frame(side, bg=CARD, padx=10, pady=2)
        list_wrap.grid(row=2, column=0, sticky="nsew")
        list_wrap.columnconfigure(0, weight=1)
        list_wrap.rowconfigure(0, weight=1)
        self.hist_list = tk.Listbox(
            list_wrap, bg=CARD, fg=TEXT, relief="flat", bd=0,
            font=(self.family, 9), activestyle="none", highlightthickness=0,
            selectbackground=SOFT, selectforeground=ACCENT_DARK, cursor="hand2",
        )
        self.hist_list.grid(row=0, column=0, sticky="nsew")
        hscroll = ttk.Scrollbar(list_wrap, orient="vertical", command=self.hist_list.yview)
        hscroll.grid(row=0, column=1, sticky="ns")
        self.hist_list.configure(yscrollcommand=hscroll.set)
        self.hist_list.bind("<<ListboxSelect>>", self._preview_history)
        self.hist_list.bind("<Double-Button-1>", self._load_history)

    def _build_statusbar(self, parent: tk.Frame) -> None:
        bar = tk.Frame(parent, bg=BG)
        bar.grid(row=2, column=0, sticky="ew", pady=(10, 0))
        bar.columnconfigure(2, weight=1)
        self.dot = tk.Label(bar, text="●", bg=BG, fg=WARN, font=(self.family, 10))
        self.dot.grid(row=0, column=0, sticky="w")
        self.status_label = tk.Label(bar, text="正在准备离线引擎…", bg=BG, fg=MUTED,
                                     font=(self.family, 9))
        self.status_label.grid(row=0, column=1, sticky="w", padx=(5, 10))
        self.progress = ttk.Progressbar(bar, mode="indeterminate", length=90)
        self.progress.grid(row=0, column=2, sticky="w")

        tk.Label(bar, text="模型", bg=BG, fg=FAINT,
                 font=(self.family, 9)).grid(row=0, column=3, sticky="e", padx=(0, 5))
        self.tier_box = ttk.Combobox(bar, values=list(TIER_LABELS.values()),
                                     state="readonly", width=20, font=(self.family, 9))
        self.tier_box.set(TIER_LABELS.get(self.active_tier, TIER_LABELS["fast"]))
        self.tier_box.grid(row=0, column=4, sticky="e")
        self.tier_box.bind("<<ComboboxSelected>>", self._on_tier_change)

    # ---------------- 输入 / 检测 ----------------
    def _show_placeholder(self) -> None:
        if not self._text_value():
            self._placeholder_on = True
            self.input.configure(fg=FAINT)
            self.input.insert("1.0", PLACEHOLDER)

    def _placeholder_focus_in(self, _event=None) -> None:
        if self._placeholder_on:
            self.input.delete("1.0", "end")
            self._placeholder_on = False
            self.input.configure(fg=TEXT)

    def _placeholder_focus_out(self, _event=None) -> None:
        if not self._text_value().strip():
            self.input.delete("1.0", "end")
            self._show_placeholder()

    def _text_value(self) -> str:
        try:
            return self.input.get("1.0", "end-1c")
        except tk.TclError:
            return ""

    def _on_input_modified(self, _event=None) -> None:
        try:
            if not self.input.edit_modified():
                return
            self.input.edit_modified(False)
        except tk.TclError:
            return
        if self._detect_job:
            self.root.after_cancel(self._detect_job)
        self._detect_job = self.root.after(120, self._update_detection)

    def _update_detection(self) -> None:
        text = "" if self._placeholder_on else self._text_value().strip()
        if not text:
            self.badge.configure(text="等待输入", fg=FAINT)
            self.count_label.configure(text=f"0 / {D.MAX_CHARS}", fg=FAINT)
            return
        mode = DIR_MODES.get(self.mode_box.get(), "auto")
        direction = D.direction_for(text, mode)
        lang = "zh" if direction == D.ZH2EN else "en"
        word = D.is_word(text, lang)
        label = f"{D.DIRECTION_LABELS[direction]} · {'单词' if word else '句子'}"
        self.badge.configure(text=label, fg=ACCENT)
        n = len(text)
        over = n > D.MAX_CHARS
        self.count_label.configure(text=f"{n} / {D.MAX_CHARS}", fg=ERR_RED if over else FAINT)

    def _on_mode_change(self, _event=None) -> None:
        self.state["mode"] = self.mode_box.get()
        self._save()
        self._update_detection()

    def _clear_input(self, _event=None) -> str:
        self.input.delete("1.0", "end")
        self._placeholder_on = False
        self._show_placeholder()
        self._update_detection()
        self.input.focus_set()
        return "break"

    def _on_translate_key(self, _event=None) -> str:
        self.translate()
        return "break"

    # ---------------- 引擎 ----------------
    def _boot_engine(self) -> None:
        self._set_engine_state("starting", f"正在启动离线引擎（{localmt.model_label(self.active_tier)}）…")
        threading.Thread(target=self._boot_worker, args=(self.active_tier,), daemon=True).start()

    def _boot_worker(self, tier: str) -> None:
        try:
            tr = D.shared_translator(log=lambda m: self.queue.put(("status", m)))
            label = tr.preload(tier)
            self.queue.put(("engine_ok", label))
        except Exception as exc:  # noqa: BLE001
            self.queue.put(("engine_fail", str(exc)))

    def _set_engine_state(self, kind: str, message: str) -> None:
        color = {"starting": WARN, "ok": OK_GREEN, "fail": ERR_RED}.get(kind, MUTED)
        self.dot.configure(fg=color)
        self.status_label.configure(text=message, fg=MUTED if kind != "fail" else ERR_RED)
        self.engine_ok = kind == "ok"
        if kind == "starting":
            try:
                self.progress.start(12)
            except tk.TclError:
                pass
        else:
            try:
                self.progress.stop()
            except tk.TclError:
                pass

    def _on_tier_change(self, _event=None) -> None:
        tier = TIER_KEYS.get(self.tier_box.get(), "fast")
        if tier == self.active_tier:
            return
        if self.busy:
            self.tier_box.set(TIER_LABELS[self.active_tier])
            self._flash("正在翻译，稍后再切换模型", ERR_RED)
            return
        self.active_tier = tier
        self.state["tier"] = tier
        self._save()
        self.engine_ok = False
        self._boot_engine()

    # ---------------- 翻译 ----------------
    def translate(self, _event=None) -> None:
        if self.busy:
            return
        text = "" if self._placeholder_on else self._text_value().strip()
        if not text:
            self._flash("请先输入要翻译的内容", ERR_RED)
            self.input.focus_set()
            return
        if len(text) > D.MAX_CHARS:
            self._flash(f"内容太长（{len(text)} 字），请控制在 {D.MAX_CHARS} 字以内", ERR_RED)
            return
        mode = DIR_MODES.get(self.mode_box.get(), "auto")
        self.busy = True
        self.translate_btn.configure(state="disabled", text="翻译中…")
        try:
            self.progress.start(12)
        except tk.TclError:
            pass
        self._set_output_message("正在翻译…", FAINT)
        self.meta_label.configure(text="")
        self._flash("正在翻译…", MUTED)
        threading.Thread(
            target=self._translate_worker, args=(text, mode, self.active_tier), daemon=True
        ).start()

    def _translate_worker(self, text: str, mode: str, tier: str) -> None:
        try:
            tr = D.shared_translator(log=lambda m: self.queue.put(("status", m)))
            result = tr.translate(text, mode, tier)
            self.queue.put(("result", result))
        except Exception as exc:  # noqa: BLE001
            self.queue.put(("error", str(exc)))

    def _poll_queue(self) -> None:
        try:
            while True:
                kind, payload = self.queue.get_nowait()
                if kind == "status":
                    self.status_label.configure(text=payload, fg=MUTED)
                elif kind == "engine_ok":
                    self.engine_label = payload
                    self._set_engine_state("ok", f"引擎就绪 · {payload}")
                elif kind == "engine_fail":
                    self._set_engine_state("fail", f"引擎启动失败：{payload}")
                elif kind == "result":
                    self._finish_translate(payload)
                elif kind == "error":
                    self._fail_translate(payload)
        except queue.Empty:
            pass
        self.root.after(100, self._poll_queue)

    def _finish_translate(self, res: D.Result) -> None:
        self.busy = False
        self.translate_btn.configure(state="normal", text="翻  译")
        try:
            self.progress.stop()
        except tk.TclError:
            pass
        self._last_result = res
        self._render_result(res)
        self.meta_label.configure(text=f"{res.direction_label} · {res.mode_label}")
        self._set_engine_state("ok", f"引擎就绪 · {res.engine}")
        self._flash(f"完成 · {res.seconds:.1f}s", OK_GREEN)
        self._add_history(res)

    def _fail_translate(self, message: str) -> None:
        self.busy = False
        self.translate_btn.configure(state="normal", text="翻  译")
        try:
            self.progress.stop()
        except tk.TclError:
            pass
        self._set_output_message(f"翻译失败：{message}", ERR_RED)
        self.status_label.configure(text=f"翻译失败：{message}", fg=ERR_RED)
        self.dot.configure(fg=ERR_RED)
        if "缺少" in message or "启动失败" in message or "llama.cpp" in message:
            messagebox.showerror("离线引擎不可用", message, parent=self.root)

    # ---------------- 结果展示 ----------------
    def _set_output_placeholder(self) -> None:
        self._set_output_message("翻译结果会显示在这里。\n输入中文自动译成英文，输入英文自动译成中文。", FAINT)

    def _set_output_message(self, text: str, color: str = FAINT) -> None:
        self._has_output = False
        self.output.configure(state="normal")
        self.output.delete("1.0", "end")
        self.output.tag_configure("empty", foreground=color, font=(self.family, 11))
        self.output.insert("end", text, "empty")
        self.output.configure(state="disabled")

    def _render_result(self, res: D.Result) -> None:
        self._has_output = True
        self.output.configure(state="normal")
        self.output.delete("1.0", "end")
        if res.word and res.senses:
            for sense in res.senses:
                self.output.insert("end", "•  ", "bullets")
                self.output.insert("end", sense + "\n", "sense")
        else:
            self.output.insert("end", res.output, "sentence")
        self.output.configure(state="disabled")
        self.output.yview_moveto(0)

    def _copy(self) -> str:
        if not self._has_output:
            self._flash("还没有可复制的译文", ERR_RED)
            return "break"
        target = ""
        if self._last_result is not None:
            target = self._last_result.output
        else:
            target = self.output.get("1.0", "end-1c").strip()
        if not target:
            self._flash("还没有可复制的译文", ERR_RED)
            return "break"
        try:
            self.root.clipboard_clear()
            self.root.clipboard_append(target)
            self.root.update_idletasks()
            self._flash("译文已复制到剪贴板", OK_GREEN)
        except tk.TclError:
            self._flash("复制失败", ERR_RED)
        return "break"

    # ---------------- 历史记录 ----------------
    def _add_history(self, res: D.Result) -> None:
        item = {
            "t": res.source, "d": res.direction, "w": res.word,
            "o": res.output, "s": res.senses, "e": res.engine,
        }
        self.history = [h for h in self.history if not (h.get("t") == item["t"] and h.get("d") == item["d"])]
        self.history.insert(0, item)
        self.history = self.history[:50]
        self.state["history"] = self.history
        self._save()
        self._fill_history()

    def _fill_history(self) -> None:
        self.hist_list.delete(0, "end")
        for item in self.history:
            src = str(item.get("t", "")).replace("\n", " ")
            if len(src) > 26:
                src = src[:25] + "…"
            tag = "词" if item.get("w") else "句"
            arrow = "英→中" if item.get("d") == D.EN2ZH else "中→英"
            self.hist_list.insert("end", f"{tag} {arrow}  {src}")

    def _preview_history(self, _event=None) -> None:
        sel = self.hist_list.curselection()
        if not sel:
            return
        item = self.history[sel[0]]
        res = D.Result(
            source=str(item.get("t", "")),
            lang="zh" if item.get("d") == D.ZH2EN else "en",
            direction=item.get("d", D.EN2ZH),
            word=bool(item.get("w")),
            output=str(item.get("o", "")),
            senses=list(item.get("s", [])),
            engine=str(item.get("e", "")),
        )
        self._last_result = res
        self._render_result(res)
        self.meta_label.configure(text=f"{res.direction_label} · {res.mode_label}")
        self._flash("历史记录（双击回填原文）", MUTED)

    def _load_history(self, _event=None) -> None:
        sel = self.hist_list.curselection()
        if not sel:
            return
        item = self.history[sel[0]]
        self.input.delete("1.0", "end")
        self._placeholder_on = False
        self.input.configure(fg=TEXT)
        self.input.insert("1.0", str(item.get("t", "")))
        self._update_detection()
        self.input.focus_set()
        self._preview_history()

    def _clear_history(self) -> None:
        if not self.history:
            return
        self.history = []
        self.state["history"] = []
        self._save()
        self._fill_history()
        self._flash("历史记录已清空", MUTED)

    # ---------------- 杂项 ----------------
    def _toggle_ontop(self) -> None:
        self.root.attributes("-topmost", self.ontop_var.get())
        self.state["ontop"] = bool(self.ontop_var.get())
        self._save()

    def _flash(self, message: str, color: str = MUTED) -> None:
        self.status_label.configure(text=message, fg=color)
        if color in (OK_GREEN, ERR_RED):
            self.root.after(2600, lambda: self._restore_status())

    def _restore_status(self) -> None:
        if self.busy:
            return
        if self.engine_ok:
            self.status_label.configure(text=f"引擎就绪 · {self.engine_label}", fg=MUTED)
            self.dot.configure(fg=OK_GREEN)
        elif self.status_label.cget("fg") in (OK_GREEN, ERR_RED):
            self.status_label.configure(text="就绪", fg=MUTED)

    def _save(self) -> None:
        state = dict(self.state)
        state["geometry"] = self.root.geometry()
        state["tier"] = self.active_tier
        state["ontop"] = bool(self.ontop_var.get())
        state["mode"] = self.mode_box.get()
        state["history"] = self.history[:50]
        _save_state(state)

    def _on_close(self) -> None:
        try:
            self._save()
        except Exception:  # noqa: BLE001
            pass
        try:
            # 引擎如果是字幕工具先启动的（external），留着别动；自己起的才关掉
            srv = getattr(localmt, "_server", None)
            if srv is None or not getattr(srv, "external", False):
                localmt.shutdown()
        except Exception:  # noqa: BLE001
            pass
        self.root.destroy()


def run() -> None:
    _enable_dpi_awareness()
    root = tk.Tk()
    DictApp(root)
    root.mainloop()
