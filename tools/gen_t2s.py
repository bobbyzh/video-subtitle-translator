# -*- coding: utf-8 -*-
"""从 zhconv 生成「繁→简」单字映射表（native/t2s_table.h）。"""
from pathlib import Path
import zhconv

pairs = {}
ranges = [(0x3400, 0x4DC0), (0x4E00, 0xA000), (0xF900, 0xFB00)]
for lo, hi in ranges:
    for cp in range(lo, hi):
        ch = chr(cp)
        simp = zhconv.convert(ch, "zh-cn")
        if len(simp) == 1 and simp != ch:
            pairs[ch] = simp

items = sorted(pairs.items(), key=lambda kv: ord(kv[0]))
out = Path(r"D:\androidproject\doubao\subtitles\native\t2s_table.h")
out.parent.mkdir(parents=True, exist_ok=True)
lines = [
    "// 自动生成，请勿手改：由 tools/gen_t2s.py 调用 zhconv 导出",
    "#pragma once",
    "",
    "struct T2SPair { wchar_t t; wchar_t s; };",
    f"static const T2SPair kT2S[{len(items)}] = {{",
]
for t, s in items:
    lines.append(f"    {{(wchar_t)0x{ord(t):04X}, (wchar_t)0x{ord(s):04X}}}, // {t}->{s}")
lines.append("};")
out.write_text("\n".join(lines) + "\n", encoding="utf-8")
print(f"{len(items)} pairs -> {out} ({out.stat().st_size} bytes)")
