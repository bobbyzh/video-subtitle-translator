"""中英词典入口。

用法：
    · 直接运行            → 打开窗口；
    · --text "hello"      → 不开界面，直接把译文打印到控制台（方便脚本/自测）。
"""

from __future__ import annotations

import faulthandler
import sys
import traceback
from datetime import datetime
from pathlib import Path

APP_DIR = Path(__file__).resolve().parent
sys.path.insert(0, str(APP_DIR))

from subtrans.dict_gui import run  # noqa: E402

TEXT_FLAGS = ("--text", "-t")


def _cli(argv: list[str]) -> int:
    from subtrans import dict as D

    text = ""
    for i, arg in enumerate(argv):
        if arg in TEXT_FLAGS and i + 1 < len(argv):
            text = argv[i + 1]
            break
        if arg.startswith("--text="):
            text = arg.split("=", 1)[1]
            break
    if not text:
        print('用法：dict_main.pyw --text "hello"')
        return 2
    tier = "fast"
    for i, arg in enumerate(argv):
        if arg == "--tier" and i + 1 < len(argv):
            tier = argv[i + 1]
        elif arg.startswith("--tier="):
            tier = arg.split("=", 1)[1]
    try:
        result = D.shared_translator().translate(text, "auto", tier)
    except Exception as exc:  # noqa: BLE001
        print(f"失败：{exc}")
        return 1
    print(f"{result.direction_label} · {result.mode_label} · {result.seconds:.2f}s")
    print(result.output)
    return 0


def _enable_crash_log() -> None:
    try:
        from subtrans.paths import LOG_DIR

        LOG_DIR.mkdir(parents=True, exist_ok=True)
        fh = open(LOG_DIR / "dict_native_crash.log", "a", buffering=1, encoding="utf-8")
        fh.write(f"\n===== 启动 {datetime.now():%Y-%m-%d %H:%M:%S} =====\n")
        faulthandler.enable(fh, all_threads=True)
    except Exception:  # noqa: BLE001
        pass


def main() -> None:
    argv = sys.argv[1:]
    if any(a in TEXT_FLAGS or a.startswith("--text=") for a in argv):
        if sys.stdout is None:
            from subtrans.paths import LOG_DIR

            LOG_DIR.mkdir(parents=True, exist_ok=True)
            sys.stdout = open(LOG_DIR / "dict_cli.log", "a", encoding="utf-8")  # noqa: SIM115
        try:
            raise SystemExit(_cli(argv))
        except SystemExit:
            raise
        except Exception:  # noqa: BLE001
            traceback.print_exc()
            raise SystemExit(1)

    try:
        _enable_crash_log()
        run()
    except Exception:  # noqa: BLE001
        try:
            from subtrans.paths import LOG_DIR

            LOG_DIR.mkdir(parents=True, exist_ok=True)
            (LOG_DIR / "dict_crash.log").write_text(traceback.format_exc(), "utf-8")
        except Exception:  # noqa: BLE001
            pass
        try:
            import tkinter.messagebox as mb

            mb.showerror("程序出错", traceback.format_exc(limit=2))
        except Exception:  # noqa: BLE001
            pass


if __name__ == "__main__":
    main()
