#!/bin/sh
# 项目内构建入口：补齐 MSVC/SDK 的 INCLUDE/LIB（Bash 环境默认没有 vcvars）。
# 用法：sh scripts/build.sh [额外 cmake --build 参数]
#   sh scripts/build.sh --clean   先清空再全量重建（改过头文件后必须用这个）
#
# ⚠ 本机 MSVC 是中文界面，/showIncludes 前缀为「注意: 包含文件:」，
#   CMake 的编译器依赖追踪对不上，改头文件后增量构建会漏编（实测：
#   改了函数签名，静态库里还是旧符号，链接报 LNK2019 或运行期布局错乱）。
#   改任何 .h 之后请走 --clean；全量 107 个目标约 35s，不值得省。
set -e
 
CMAKE="D:/InstallPack/cmake-3.23.0-windows-x86_64/cmake-3.23.0-windows-x86_64/bin/cmake.exe"
NINJA="C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe"
VC="C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/MSVC/14.44.35207"
SDK_I="C:/Program Files (x86)/Windows Kits/10/Include/10.0.26100.0"
SDK_L="C:/Program Files (x86)/Windows Kits/10/Lib/10.0.26100.0"
QT="D:/SoftwareData/Qt6_5_3/6.5.3/msvc2019_64"

export INCLUDE="$VC/include;$VC/atlmfc/include;$SDK_I/ucrt;$SDK_I/shared;$SDK_I/um;$SDK_I/winrt;$SDK_I/cppwinrt;$QT/include;$QT/include/QtCore;$QT/include/QtGui;$QT/include/QtWidgets;$QT/include/QtOpenGL;$QT/include/QtOpenGLWidgets;E:/Hexagon/ni_ai/3rdparty/SARibbon/include"
export LIB="$VC/lib/x64;$SDK_L/ucrt/x64;$SDK_L/um/x64;$QT/lib"
export PATH="$QT/bin:$PATH"
# pcdv_runtime_layout 在 Windows 上用 powershell 建 out/models junction；
# Git Bash 默认 PATH 里可能没有 WindowsPowerShell，会导致该工具步骤报「'powershell' 不是内部或外部命令」。
export PATH="$PATH:/c/Windows/System32/WindowsPowerShell/v1.0"

cd "$(dirname "$0")/.."
if [ "$1" = "--clean" ]; then
    shift
    "$CMAKE" --build out/release-build --config Release -t clean > /dev/null
fi
exec "$CMAKE" --build out/release-build --config Release "$@"
