# -*- coding: utf-8 -*-
"""skills.py — 领域技能（skills/<name>/SKILL.md）的脚手架与完整性守卫。

参考 MossFlow「AI 自建模块 + 修改既有模块的安全网」：
  - module_creation_help → skill_help：先取当前版本准确模板，再动笔；
  - create_module        → create_skill：按约定生成完整技能并校验；
  - read_plugin_code     → read_skill：返回源码与 SHA-256；
  - update_plugin_code   → update_skill：必须回传匹配的 SHA-256，否则拒绝；
                            被其它文档/代码引用时，首次必须返回影响面并要求 confirmed_impact；
                            写入是原子的：失败整体回滚。
技能仍是不含可执行代码的 Markdown 流程说明，执行面是 pcdv_cli / pcdv_mcp / pcdv_ai。
"""
from __future__ import annotations

import datetime as _dt
import hashlib
import json
import os
import re
from pathlib import Path

from .aiconfig import ai_dir, repo_root
from .runs import ToolError

NAME_RE = re.compile(r"^[a-z0-9][a-z0-9-]{1,30}$")
MAX_BYTES = 16000


def _now() -> str:
    return _dt.datetime.now().strftime("%Y-%m-%dT%H:%M:%S")


def skills_dir(root=None) -> Path:
    return repo_root(root) / "skills"


def audit(root, **entry) -> None:
    try:
        p = ai_dir(root) / "audit.jsonl"
        line = {"ts": _now(), "actor": "pcdv-ai"}
        line.update(entry)
        with p.open("a", encoding="utf-8") as fh:
            fh.write(json.dumps(line, ensure_ascii=False) + "\n")
    except OSError:
        pass


def _sha(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def _skill_path(root, name: str) -> Path:
    return skills_dir(root) / name / "SKILL.md"


def _parse_front(content: str) -> dict:
    if not content.startswith("---"):
        return {}
    end = content.find("\n---", 3)
    if end < 0:
        return {}
    head = content[3:end]
    out = {}
    for line in head.splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            out[k.strip()] = v.strip()
    return out


def skill_help() -> dict:
    template = """---
name: my-skill
description: 一句话说明这个技能解决什么问题（写清楚输入、输出与判定口径）
version: 1.0
risk: read-only | read-then-write-with-approval | small-batch-writes-with-approval
tools: [list_algorithms, get_algorithm, list_runs, explain_run, run_algorithm]
---

# 技能标题

## 适用场景

- 什么时候用这个技能（对应的算法家族 / 数据 / 判定目标）。

## 流程

1. 先读什么（算法清单 / 参数 schema / 运行记录）；
2. 再做什么（提交运行 / 对比 / 报告），写操作必须先经审批；
3. 产出什么（run_id / 报告页 / 结论）。

## 验收

- 可机器核对的验收条件（例如：explain_run 给出 verdict 与 digest；compare_runs 三态明确）。

## 禁止事项

- 不修改 samples/ 与已有 run.json；不绕过审批；不记录点云内容与密钥。
"""
    return {
        "ok": True,
        "rules": [
            "目录固定为 skills/<name>/SKILL.md，name 匹配 ^[a-z0-9][a-z0-9-]{1,30}$",
            "frontmatter 必填：name / description / version / risk / tools",
            "正文必须包含：适用场景 / 流程 / 验收 / 禁止事项",
            "技能不含可执行代码；执行面是 pcdv_cli / pcdv_mcp / pcdv_ai",
            "修改既有技能必须带 expected_sha256（先用 read_skill 获取）；被引用时需 confirmed_impact=true",
            "总长度不超过 16000 字节；不写密钥、绝对路径、点云原始内容",
        ],
        "template": template,
    }


def list_skills(root=None) -> dict:
    base = skills_dir(root)
    items = []
    if base.exists():
        for d in sorted(base.iterdir()):
            p = d / "SKILL.md"
            if not d.is_dir() or not p.exists():
                continue
            try:
                text = p.read_text(encoding="utf-8")
            except OSError:
                continue
            fm = _parse_front(text)
            items.append({
                "name": fm.get("name") or d.name,
                "title": (text.splitlines()[0] if text else d.name),
                "description": fm.get("description", ""),
                "version": fm.get("version", ""),
                "risk": fm.get("risk", ""),
                "bytes": len(text.encode("utf-8")),
                "sha256_12": _sha(text)[:12],
                "updated": _dt.datetime.fromtimestamp(p.stat().st_mtime).strftime("%Y-%m-%dT%H:%M:%S"),
            })
    return {"ok": True, "count": len(items), "skills": items}


def _references(root, name: str) -> list[str]:
    """扫描仓库里引用该技能的文件（除技能自身），作为修改的影响面。"""
    r = repo_root(root)
    needles = (f"skills/{name}", f"{name}/SKILL.md", f"`{name}`")
    targets: list[Path] = []
    for rel in ("README.md", "skills/README.md"):
        p = r / rel
        if p.exists():
            targets.append(p)
    for sub in ("docs", "tools/agent", "tools/ai"):
        d = r / sub
        if d.exists():
            for p in sorted(d.glob("*"))[:200]:
                if p.is_file() and p.suffix in (".md", ".py", ".txt"):
                    targets.append(p)
    own = _skill_path(root, name).resolve()
    refs = []
    for p in targets:
        try:
            if p.resolve() == own:
                continue
            text = p.read_text(encoding="utf-8", errors="ignore")
        except OSError:
            continue
        if any(n in text for n in needles):
            refs.append(p.relative_to(r).as_posix())
    return refs


def read_skill(root, name: str) -> dict:
    if not NAME_RE.match(name or ""):
        raise ToolError({"ok": False, "error_code": "SKILL_NAME_INVALID",
                         "error": f"技能名非法：{name!r}（小写字母/数字/连字符，2–31 位）"})
    p = _skill_path(root, name)
    if not p.exists():
        raise ToolError({"ok": False, "error_code": "SKILL_NOT_FOUND",
                         "error": f"技能不存在：{name}", "available": [x["name"] for x in list_skills(root)["skills"]]})
    text = p.read_text(encoding="utf-8")
    return {"ok": True, "name": name, "path": p.relative_to(repo_root(root)).as_posix(),
            "sha256": _sha(text), "bytes": len(text.encode("utf-8")), "content": text,
            "references": _references(root, name),
            "frontmatter": _parse_front(text)}


def _validate(name: str, text: str, require_sections: bool = True) -> None:
    if len(text.encode("utf-8")) > MAX_BYTES:
        raise ToolError({"ok": False, "error_code": "SKILL_TOO_LARGE",
                         "error": f"技能文档超过 {MAX_BYTES} 字节上限"})
    fm = _parse_front(text)
    if not fm:
        raise ToolError({"ok": False, "error_code": "SKILL_FRONTMATTER_INVALID",
                         "error": "缺少 frontmatter（--- name/description/version/risk/tools ---）"})
    if fm.get("name") != name:
        raise ToolError({"ok": False, "error_code": "SKILL_NAME_MISMATCH",
                         "error": f"frontmatter name={fm.get('name')!r} 与目录名 {name!r} 不一致"})
    for k in ("description", "version", "risk", "tools"):
        if not fm.get(k):
            raise ToolError({"ok": False, "error_code": "SKILL_FRONTMATTER_INVALID",
                             "error": f"frontmatter 缺少必填字段：{k}"})
    if require_sections:
        for sec in ("## 适用场景", "## 流程", "## 验收", "## 禁止事项"):
            if sec not in text:
                raise ToolError({"ok": False, "error_code": "SKILL_SECTION_MISSING",
                                 "error": f"缺少必需章节：{sec}"})


def _atomic_write(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_suffix(".md.tmp")
    tmp.write_text(text, encoding="utf-8")
    os.replace(tmp, path)


def create_skill(root, name: str, description: str, body: str = "",
                 risk: str = "read-then-write-with-approval", tools: list | None = None,
                 version: str = "1.0") -> dict:
    if not NAME_RE.match(name or ""):
        raise ToolError({"ok": False, "error_code": "SKILL_NAME_INVALID",
                         "error": f"技能名非法：{name!r}（小写字母/数字/连字符，2–31 位）"})
    if not (description or "").strip():
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING", "error": "description 不能为空"})
    p = _skill_path(root, name)
    if p.exists():
        raise ToolError({"ok": False, "error_code": "SKILL_EXISTS",
                         "error": f"技能已存在：{name}（修改请用 update_skill 并带 expected_sha256）"})
    tool_list = tools or ["list_algorithms", "list_runs", "explain_run"]
    tool_txt = ", ".join(str(t) for t in tool_list)
    title = name.replace("-", " ").title()
    core = (body or "").strip() or """## 适用场景

- （待补充：说明何时使用本技能、对应的算法家族与样本类型。）

## 流程

1. 先用 `list_algorithms` / `get_algorithm` 确认算法与参数 schema；
2. 用 `list_runs` / `explain_run` 读取现状与基线；
3. 需要新结果时调用 `run_algorithm`（写操作，先经审批），随后 `explain_run` 解释结果。

## 验收

- `explain_run` 返回 verdict、digest 与关键指标；与基线的三态（strict/sampled/different）明确。

## 禁止事项

- 不修改 samples/ 与已有 run.json；不绕过审批；不在文档中写入密钥或点云原始数据。
"""
    text = (f"---\nname: {name}\ndescription: {description.strip()}\nversion: {version}\n"
            f"risk: {risk}\ntools: [{tool_txt}]\n---\n\n# {title}\n\n{core}\n")
    _validate(name, text)
    _atomic_write(p, text)
    sha = _sha(text)
    audit(root, tool="create_skill", name=name, sha256=sha)
    return {"ok": True, "name": name, "sha256": sha, "bytes": len(text.encode("utf-8")),
            "path": p.relative_to(repo_root(root)).as_posix()}


def update_skill(root, name: str, expected_sha256: str, content: str | None = None,
                 append: str | None = None, confirmed_impact: bool = False) -> dict:
    if not NAME_RE.match(name or ""):
        raise ToolError({"ok": False, "error_code": "SKILL_NAME_INVALID", "error": f"技能名非法：{name!r}"})
    p = _skill_path(root, name)
    if not p.exists():
        raise ToolError({"ok": False, "error_code": "SKILL_NOT_FOUND", "error": f"技能不存在：{name}"})
    old = p.read_text(encoding="utf-8")
    cur_sha = _sha(old)
    if not expected_sha256 or expected_sha256.strip() != cur_sha:
        raise ToolError({"ok": False, "error_code": "SKILL_HASH_MISMATCH",
                         "error": "expected_sha256 与当前文件不一致（文件可能已被改动）：请先 read_skill 重新读取",
                         "current_sha256": cur_sha})
    if content is None and append is None:
        raise ToolError({"ok": False, "error_code": "PARAM_MISSING",
                         "error": "需要提供 content（整体替换）或 append（追加正文）"})
    refs = _references(root, name)
    if refs and not confirmed_impact:
        raise ToolError({"ok": False, "error_code": "SKILL_IMPACT_UNCONFIRMED",
                         "error": "该技能被其它文档/工具引用：请先向用户说明影响面并确认后带 confirmed_impact=true 重试",
                         "references": refs, "current_sha256": cur_sha})
    if content is not None:
        new = content
    else:
        sep = "" if old.endswith("\n") else "\n"
        new = old + sep + (append or "")
    _validate(name, new, require_sections=(content is not None))
    backup = p.with_suffix(".md.bak")
    backup.write_text(old, encoding="utf-8")
    try:
        _atomic_write(p, new)
        check = p.read_text(encoding="utf-8")
        if check != new:
            raise OSError("写后校验失败")
    except OSError as exc:
        try:
            _atomic_write(p, old)
        except OSError:
            pass
        raise ToolError({"ok": False, "error_code": "SKILL_WRITE_FAILED",
                         "error": f"写入失败已回滚：{exc}"})
    finally:
        try:
            backup.unlink()
        except OSError:
            pass
    new_sha = _sha(new)
    audit(root, tool="update_skill", name=name, sha256_before=cur_sha, sha256_after=new_sha,
          references=refs, confirmed_impact=bool(confirmed_impact))
    return {"ok": True, "name": name, "sha256_before": cur_sha, "sha256_after": new_sha,
            "bytes": len(new.encode("utf-8")),
            "references": refs, "impact_confirmed": bool(refs)}
