# -*- coding: utf-8 -*-
"""CloudSentry AI 子系统（v1.5，参考 MossFlow AI 能力设计）。

目录约定（均位于仓库根下，``out/`` 不入库）：
  out/ai/config.json            模型接入配置（base_url / model / api_key / vision）
  out/ai/sessions/<sid>.json    会话（多会话持久化，重启后仍在）
  out/ai/context.json           桌面端实时工作区快照（C++ 写、AI 读）
  out/ai/shots/                 视口截图（视觉理解输入）
  out/ai/snapshots/<algo>/      参数快照与版本历史
  out/ai/audit.jsonl            AI 工具调用审计（不记点云内容与密钥）
  reports/ai_report_*.html      AI 测试报告（自包含、可切主题/语言）

设计原则：
  - 纯标准库实现（urllib / json / threading），不引入第三方依赖；
  - 无密钥 / 无网络时自动退化为离线确定性指令路由，界面不报错；
  - 写操作必须经审批；密钥只显示掩码，不写入日志与审计。
"""
from __future__ import annotations

AI_VERSION = "1.5.0"
SCHEMA_PREFIX = "pcdv.ai"
