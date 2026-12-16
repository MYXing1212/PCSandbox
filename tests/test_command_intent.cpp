/**
 * test_command_intent.cpp — 自然语言/短指令 → 动作键映射回归（P2 智能交互）。
 */

#include "../common/CommandIntent.h"

#include <gtest/gtest.h>

#include <string>

TEST(CommandIntent, 视图与布局指令映射) {
    EXPECT_EQ(pcdv::matchCommandIntent("俯视"), "view.top");
    EXPECT_EQ(pcdv::matchCommandIntent("等轴测"), "view.iso");
    EXPECT_EQ(pcdv::matchCommandIntent("单视口"), "layout.single");
    EXPECT_EQ(pcdv::matchCommandIntent("四视口"), "layout.quad");
    EXPECT_EQ(pcdv::matchCommandIntent("fit"), "view.fit");
}

TEST(CommandIntent, 文件与功能指令映射) {
    EXPECT_EQ(pcdv::matchCommandIntent("导入点云"), "file.importCloud");
    EXPECT_EQ(pcdv::matchCommandIntent("导出点云"), "file.exportCloud");
    EXPECT_EQ(pcdv::matchCommandIntent("导出指标"), "file.exportResult");
    EXPECT_EQ(pcdv::matchCommandIntent("导入深度图"), "file.importDepth");
    EXPECT_EQ(pcdv::matchCommandIntent("缺陷高亮"), "defect.highlight");
    EXPECT_EQ(pcdv::matchCommandIntent("回流训练样本"), "defect.reflow");
    EXPECT_EQ(pcdv::matchCommandIntent("导出测量报告"), "measure.report");
}

TEST(CommandIntent, 页签与执行指令映射) {
    EXPECT_EQ(pcdv::matchCommandIntent("去噪"), "tab.denoise");
    EXPECT_EQ(pcdv::matchCommandIntent("去噪推理"), "exec.denoise");
    EXPECT_EQ(pcdv::matchCommandIntent("配准"), "tab.register");
    EXPECT_EQ(pcdv::matchCommandIntent("缺陷推理"), "exec.defect");
    EXPECT_EQ(pcdv::matchCommandIntent("测量"), "tab.measure");
    EXPECT_EQ(pcdv::matchCommandIntent("测量推理"), "exec.measure");
    EXPECT_EQ(pcdv::matchCommandIntent("中止"), "abort.active");
}

TEST(CommandIntent, 空白与未知输入返回空且提供示例提示) {
    EXPECT_EQ(pcdv::matchCommandIntent(""), "");
    EXPECT_EQ(pcdv::matchCommandIntent("   "), "");
    EXPECT_EQ(pcdv::matchCommandIntent("随便说点什么"), "");
    const std::string hint = pcdv::commandIntentHint();
    EXPECT_NE(hint.find("俯视"), std::string::npos) << hint;
    EXPECT_NE(hint.find("测量推理"), std::string::npos) << hint;
}
