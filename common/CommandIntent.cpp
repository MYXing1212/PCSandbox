#include "CommandIntent.h"

#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>

namespace pcdv {
namespace {

std::string lowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool hasAny(const std::string& text, std::initializer_list<const char*> keys) {
    for (const char* k : keys) {
        if (k && *k && text.find(k) != std::string::npos) return true;
    }
    return false;
}

bool isRunVerb(const std::string& t) {
    return hasAny(t, {"推理", "执行", "运行", "开始", "run", "execute", "start"});
}

}  // namespace

const char* commandIntentHint() {
    return "示例：俯视 / 等轴测 / 单视口 / 导入点云 / 导出指标 / 去噪推理 / 配准推理 / "
           "缺陷推理 / 测量推理 / 缺陷高亮 / 智能分割 / 类别列表 / 回流训练样本 / 中止";
}

std::string matchCommandIntent(const std::string& raw) {
    if (raw.empty()) return {};
    std::string t = lowerAscii(raw);
    // 去掉首尾空白
    const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
    t.erase(t.begin(), std::find_if(t.begin(), t.end(), notSpace));
    t.erase(std::find_if(t.rbegin(), t.rend(), notSpace).base(), t.end());
    if (t.empty()) return {};

    // 1) 取消/中止
    if (hasAny(t, {"中止", "停止", "取消", "abort", "stop", "cancel"})) return "abort.active";

    // 2) 视图预设
    if (hasAny(t, {"俯视", "顶视", "top view", "top"})) return "view.top";
    if (hasAny(t, {"仰视", "底视", "bottom"})) return "view.bottom";
    if (hasAny(t, {"前视", "front"})) return "view.front";
    if (hasAny(t, {"后视", "back"})) return "view.back";
    if (hasAny(t, {"左视", "left"})) return "view.left";
    if (hasAny(t, {"右视", "right"})) return "view.right";
    if (hasAny(t, {"等轴", "轴测", "iso"})) return "view.iso";
    if (hasAny(t, {"贴合", "适应", "fit"})) return "view.fit";
    if (hasAny(t, {"网格", "grid"})) return "view.grid";
    if (hasAny(t, {"坐标轴", "axes", "axis"})) return "view.axes";

    // 3) 视口布局
    if (hasAny(t, {"四视口", "quad"})) return "layout.quad";
    if (hasAny(t, {"双视口", "分屏", "split"})) return "layout.split";
    if (hasAny(t, {"单视口", "single"})) return "layout.single";
    if (hasAny(t, {"相机链接", "链接相机", "link"})) return "layout.link";

    // 4) 文件与导入导出
    if (hasAny(t, {"导入深度", "深度图", "depth image", "import depth"})) return "file.importDepth";
    if (hasAny(t, {"导入点云", "打开点云", "导入文件", "打开文件", "import cloud", "open cloud", "import"}))
        return "file.importCloud";
    if (hasAny(t, {"导出点云", "保存点云", "export cloud", "save cloud"})) return "file.exportCloud";
    if (hasAny(t, {"导出指标", "导出csv", "导出CSV", "export metrics", "export csv"})) return "file.exportResult";
    if (hasAny(t, {"最近文件", "recent"})) return "file.recent";

    // 5) 方向内功能
    if (hasAny(t, {"伪彩", "pseudo"})) return "depth.pseudoColor";
    if (hasAny(t, {"缺陷高亮", "高亮", "highlight"})) return "defect.highlight";
    if (hasAny(t, {"类别列表", "缺陷类别", "图例", "legend", "classes"})) return "defect.classes";
    if (hasAny(t, {"缺陷计数", "计数", "count"})) return "defect.count";
    if (hasAny(t, {"回流", "训练样本", "主动学习", "reflow", "active learning"})) return "defect.reflow";
    if (hasAny(t, {"导出变换", "变换矩阵", "transform"})) return "transform.export";
    if (hasAny(t, {"叠加", "overlay"})) return "overlay.register";
    if (hasAny(t, {"测量报告", "report"})) return "measure.report";
    if (hasAny(t, {"合成噪声", "加噪", "noise"})) return "data.noise.denoise";

    // 6) 页签切换 / 执行推理
    const bool run = isRunVerb(t);
    const bool tabWord = hasAny(t, {"页签", "页面", "切换到", "切到", "tab"});
    if (hasAny(t, {"智能分割", "图像分割", "分割推理", "segment", "seg"})) {
        return run ? std::string("seg.run") : std::string("tab.seg");
    }
    if (hasAny(t, {"测量", "measure"}) || t == "4") {
        return run ? std::string("exec.measure") : std::string("tab.measure");
    }
    if (hasAny(t, {"去噪", "denoise"})) {
        return run ? std::string("exec.denoise") : std::string("tab.denoise");
    }
    if (hasAny(t, {"配准", "register", "registration"})) {
        return run ? std::string("exec.register") : std::string("tab.register");
    }
    if (hasAny(t, {"缺陷", "defect"})) {
        return run ? std::string("exec.defect") : std::string("tab.defect");
    }
    if (hasAny(t, {"文件页", "文件", "file", "home"}) || tabWord) {
        if (hasAny(t, {"文件", "file"}) || !tabWord) return "tab.file";
    }
    return {};
}

}  // namespace pcdv
