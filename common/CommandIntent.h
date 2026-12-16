#pragma once

/**
 * CommandIntent.h — 自然语言/短指令 → 平台动作键（Qt-free）。
 *
 * 设计：规则+关键词的本地意图识别（离线可用、零依赖），输出与 Ribbon action
 * 的 ribbonKey 对齐的字符串；"tab.file/denoise/register/defect/measure" 表示
 * 页签切换，"abort.active" 表示中止当前页任务。未能识别返回空串。
 * 后续可替换为学习型分类器/LLM，调用方（MainWindow）无需改动。
 */

#include <string>

namespace pcdv {

/** 返回动作键（如 "view.top" / "exec.denoise" / "tab.measure"）；无法识别返回 ""。 */
std::string matchCommandIntent(const std::string& text);

/** 一句话指令示例（用于界面提示/状态栏）。 */
const char* commandIntentHint();

}  // namespace pcdv
