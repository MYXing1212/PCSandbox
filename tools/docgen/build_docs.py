# -*- coding: utf-8 -*-
"""生成 docs/ 下的全部 HTML 文档、UML 图（SVG）与样式表，并做一致性校验。

用法：python tools/docgen/build_docs.py
"""

from __future__ import annotations

import os
import re
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))

from docgen import engine as E  # noqa: E402
from docgen import (  # noqa: E402
    content_algosdk,
    content_appshell,
    content_arch,
    content_dataio,
    content_defect,
    content_denoise,
    content_inference,
    content_measure,
    content_register,
    content_viewport,
)

CONTENT_MODULES = [
    content_dataio,
    content_viewport,
    content_denoise,
    content_register,
    content_defect,
    content_measure,
    content_inference,
    content_algosdk,
    content_appshell,
]

REF_RE = re.compile(r'(?:href|src)="([^"]+)"')


def validate(docs: Path, written: list[Path]) -> list[str]:
    problems: list[str] = []
    # 1) 每个模块必须有 design / guide
    for m in E.MODULES:
        for kind in ("design", "guide"):
            rel = docs / "modules" / m["slug"] / f"{kind}.html"
            if not rel.is_file():
                problems.append(f"缺少页面：{rel.relative_to(docs)}")
    # 2) HTML 本地引用存在；无占位符
    for page in written:
        html = page.read_text(encoding="utf-8")
        for token in ("TODO", "TBD", "FIXME", "{{", "}}"):
            if token in html:
                problems.append(f"{page.relative_to(docs)} 含占位符 {token!r}")
        for ref in REF_RE.findall(html):
            if ref.startswith(("http://", "https://", "mailto:", "#", "data:", "javascript:")):
                continue
            ref_path = ref.split("#", 1)[0]
            if not ref_path:
                continue
            target = (page.parent / ref_path).resolve()
            if not target.is_file():
                problems.append(f"{page.relative_to(docs)} 引用不存在：{ref}")
    # 3) SVG 可解析
    for svg in sorted((docs / "assets" / "diagrams").glob("*.svg")):
        try:
            ET.parse(svg)
        except Exception as exc:  # noqa: BLE001
            problems.append(f"SVG 解析失败：{svg.name}：{exc}")
        if svg.stat().st_size < 200:
            problems.append(f"SVG 过小（可能生成失败）：{svg.name}")
    return problems


def main() -> int:
    docs = E.DOCS
    E.write_css()

    pages: list[tuple[str, str]] = []
    pages.extend(content_arch.build())
    for mod in CONTENT_MODULES:
        pages.extend(mod.build())

    written: list[Path] = []
    for rel, html in pages:
        written.append(E.write_page(rel, html))

    # 归档无用旧图提示 & 输出清单
    print(f"docs 根目录：{docs}")
    print(f"生成页面 {len(written)} 个：")
    for p in written:
        print(f"  - {p.relative_to(docs).as_posix()}  ({p.stat().st_size // 1024} KB)")
    diagrams = sorted((docs / "assets" / "diagrams").glob("*.svg"))
    print(f"生成/已有 SVG 图 {len(diagrams)} 张：")
    for d in diagrams:
        print(f"  - assets/diagrams/{d.name}  ({d.stat().st_size // 1024} KB)")
    shots = sorted((docs / "assets" / "screenshots").glob("*.png"))
    print(f"UI 截图 {len(shots)} 张：assets/screenshots/")

    problems = validate(docs, written)
    if problems:
        print("\n校验发现问题：")
        for p in problems:
            print("  ! " + p)
        return 1
    print("\n校验通过：所有本地引用存在、SVG 可解析、无占位符。")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
