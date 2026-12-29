# app/ — 主程序（Ribbon 四页签 + 四区布局 + 控制器装配）
#
# 顶层 CMakeLists.txt 只负责 add_subdirectory(app)（由后端域维护），
# 本文件负责 pcdv_app 目标的源码清单、QRC、Qt/SARibbon/渲染器链接与 DLL 部署。

add_executable(pcdv_app WIN32
    main.cpp
    MainWindow.cpp
    ThemeTokens.cpp
    ThemeManager.cpp
    Icons.cpp
    BackendSelector.cpp
    BackendStatusSource.cpp
    GpuStatusMonitor.cpp
    SceneDocument.cpp
    DBTreeModel.cpp
    DBTreeWidget.cpp
    PropertiesPanel.cpp
    AlgorithmParamForm.cpp
    MetricsPanel.cpp
    ConsoleWidget.cpp
    StatusBarWidget.cpp
    RibbonSetup.cpp
    CommandPalette.cpp
    FeatureListPanel.cpp
    AiAssistantPanel.cpp
    SegCanvasWidget.cpp
    SegShots.cpp
    SegmentationPanel.cpp
    SegmentationPageController.cpp
    WorkContextBar.cpp
    ToastHost.cpp
    ShortcutsPanel.cpp
    PanelTour.cpp
    RunHistoryPanel.cpp
    ViewportControlsWidget.cpp
    UiSelfCheck.cpp
    DocShots.cpp
    ReportProbe.cpp
    FilePageController.cpp
    AlgoJobRunner.cpp
    AlgorithmPageController.cpp
    DenoisePageController.cpp
    RegisterPageController.cpp
    DefectPageController.cpp
    MeasurePageController.cpp
    resources.qrc
)

set_target_properties(pcdv_app PROPERTIES AUTOMOC ON AUTORCC ON)

target_include_directories(pcdv_app PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PCDV_SARIBBON_DIR}/include
)

# pcdv_algo_loader（STATIC）才包含 ProviderRegistry/AlgoProvider 实现；
# pcdv_algo_sdk 是 INTERFACE 纯契约头，单独链接会在解析 ProviderRegistry 符号时未定义。
# pcdv_algo_loader 已 PUBLIC 传递 pcdv_algo_sdk + pcdv_common + Qt6::Core。
target_link_libraries(pcdv_app PRIVATE
    pcdv_renderer
    pcdv_common
    pcdv_pipeline
    pcdv_algo_loader
    pcdv_inference
    pcdv_io
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
)

# SARibbon：复用 TubeInspectSimu subtree 的预编译库（禁改其源码）
if(EXISTS "${PCDV_SARIBBON_DIR}/lib/SARibbonBar.lib")
    target_link_libraries(pcdv_app PRIVATE "${PCDV_SARIBBON_DIR}/lib/SARibbonBar.lib")
    add_custom_command(TARGET pcdv_app POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${PCDV_SARIBBON_DIR}/SARibbonBar.dll" "$<TARGET_FILE_DIR:pcdv_app>"
        COMMENT "Deploy SARibbonBar.dll")
endif()

# QtSvg 可选：有则从 Token 注入 SVG currentColor，无则回退 QIcon 直载
find_package(Qt6 QUIET COMPONENTS Svg)
if(Qt6Svg_FOUND)
    target_link_libraries(pcdv_app PRIVATE Qt6::Svg)
    target_compile_definitions(pcdv_app PRIVATE PCDV_HAVE_QT_SVG)
    message(STATUS "PCDV: QtSvg 可用，图标按 Token 着色")
else()
    message(STATUS "PCDV: QtSvg 缺失，图标回退 QIcon 直载（currentColor 由 Qt SVG 引擎处理）")
endif()

# 产物名统一 pcdv.exe（Spec §12 的 --selftest 入口）
set_target_properties(pcdv_app PROPERTIES OUTPUT_NAME "pcdv")

message(STATUS "PCDV: app 目标就绪（四页签 + 四区布局 + Lucide QRC）")
