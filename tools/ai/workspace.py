# -*- coding: utf-8 -*-
"""workspace.py — 桌面端实时工作区快照的读取与紧凑文本化。

参考 MossFlow `read_flow` / `flow_text`：AI 读的是**结构化上下文**而非截图猜测；
大数组只给摘要，避免把整批点坐标塞进上下文。
桌面端（C++ MainWindow）在状态变化与每次对话前写入 out/ai/context.json；
外部 MCP 客户端读同一份文件。
"""
from __future__ import annotations

import datetime as _dt
import json
from pathlib import Path

from .aiconfig import ai_dir

TAB_TITLES = {
    "file": "文件",
    "denoise": "点云去噪",
    "register": "点云配准",
    "defect": "缺陷检测",
    "measure": "点云测量",
}


def context_path(root=None) -> Path:
    return ai_dir(root) / "context.json"


def load_context(root=None) -> dict | None:
    p = context_path(root)
    if not p.exists():
        return None
    try:
        obj = json.loads(p.read_text(encoding="utf-8"))
        return obj if isinstance(obj, dict) else None
    except (OSError, ValueError):
        return None


def context_age_seconds(ctx: dict | None) -> float | None:
    if not ctx:
        return None
    raw = str(ctx.get("updated_at") or "")
    if not raw:
        return None
    for fmt in ("%Y-%m-%dT%H:%M:%S.%fZ", "%Y-%m-%dT%H:%M:%SZ", "%Y-%m-%dT%H:%M:%S"):
        try:
            t = _dt.datetime.strptime(raw.replace("+00:00", "Z"), fmt)
            return max(0.0, (_dt.datetime.now(_dt.timezone.utc).replace(tzinfo=None) - t).total_seconds())
        except ValueError:
            continue
    return None


def _fmt_num(v) -> str:
    if isinstance(v, bool):
        return "是" if v else "否"
    if isinstance(v, float):
        return f"{v:.4g}"
    return str(v)


def workspace_text(ctx: dict | None) -> str:
    """把工作区快照渲染成紧凑文本摘要（给 LLM / 人一眼看懂的上下文）。"""
    if not ctx:
        return "工作区上下文不可用：桌面端尚未生成 out/ai/context.json（请在应用中打开一次「AI 助手」或运行 --ai-context）。"
    lines = []
    tab = ctx.get("tab") or {}
    tab_id = tab.get("id") or ""
    tab_title = tab.get("title") or TAB_TITLES.get(tab_id, tab_id)
    lines.append(f"页面：{tab_title}（{tab_id or '?'}，索引 {tab.get('index', 0)}）")
    backend = ctx.get("backend") or {}
    if backend:
        lines.append(f"推理后端：{backend.get('label') or backend.get('id', '?')}"
                     f"｜状态 {backend.get('status', '未知')}")
    ents = ctx.get("entities") or []
    if ents:
        parts = []
        for e in ents[:12]:
            bits = [f"{e.get('name', '?')}[{e.get('kind', '?')}]"]
            if e.get("points"):
                bits.append(f"{e.get('points')} 点")
            if e.get("algo_id"):
                bits.append(f"算法 {e.get('algo_id')}")
            if e.get("id") == ctx.get("selected_entity"):
                bits.append("已选中")
            parts.append("（" + "，".join(bits) + "）")
        lines.append(f"实体 {len(ents)} 个：" + " ".join(parts) + (f" …共 {len(ents)} 个" if len(ents) > 12 else ""))
    else:
        lines.append("实体：无（尚未导入点云）")
    algo = ctx.get("algorithm") or {}
    if algo.get("algo_id"):
        params = algo.get("params") or {}
        ptext = "，".join(f"{k}={_fmt_num(v)}" for k, v in params.items()) if params else "（无参数）"
        lines.append(f"当前算法：{algo.get('algo_id')}｜参数：{ptext}"
                     f"｜输入实体 {algo.get('input_entity') or '未指定'}")
    views = ctx.get("views") or {}
    if views:
        lines.append("视图：布局 {layout}，着色 {shading}，色带 {color_map}，点大小 {point_size}，"
                     "RGB 增益 {rgb_gain}，LOD {lod_budget_millions}M".format(
                         layout=views.get("layout", "?"), shading=views.get("shading", "?"),
                         color_map=views.get("color_map", "?"), point_size=views.get("point_size", "?"),
                         rgb_gain=views.get("rgb_gain", "?"),
                         lod_budget_millions=views.get("lod_budget_millions", "?")))
    feat = ctx.get("features") or {}
    if feat.get("count"):
        lines.append(f"特征抽取结果：{feat.get('count')} 个特征｜{feat.get('summary', '')}"
                     f"｜结果实体 {feat.get('entity_id', '?')}")
    run = ctx.get("last_run") or {}
    if run.get("run_id"):
        lines.append(f"最近一次界面运行：{run.get('run_id')}（{run.get('algo_id', '?')}，"
                     f"状态 {run.get('status', '?')}，判定 {run.get('verdict', '?')}）")
    logs = ctx.get("recent_log") or []
    if logs:
        lines.append("最近日志：" + " ǀ ".join(str(x) for x in logs[-5:]))
    age = context_age_seconds(ctx)
    if age is not None:
        lines.append(f"上下文更新时间：{ctx.get('updated_at', '?')}（{int(age)} 秒前）")
    if ctx.get("hint"):
        lines.append("提示：" + str(ctx["hint"]))
    return "\n".join(lines)
