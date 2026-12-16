# renderer/ — 自研 OpenGL 点云渲染引擎（依赖只向下：GL/GLM/common/Qt）
#
# 禁止依赖 Open3D / 推理后端（Spec §11 硬约束）。GLSL 经 QRC 打包，运行时从 :/shaders 读取。

add_library(pcdv_renderer STATIC
    Palette.cpp
    ColorMapLut.cpp
    Camera.cpp
    OctreeLod.cpp
    RenderObject.cpp
    ShaderManager.cpp
    PointBufferPool.cpp
    GridAxisRenderer.cpp
    SelectionRenderer.cpp
    RenderEngine.cpp
    CameraController.cpp
    HudOverlay.cpp
    ColorRulerWidget.cpp
    GlViewportWidget.cpp
    DepthImageView.cpp
    ViewportLayoutWidget.cpp
)

set_target_properties(pcdv_renderer PROPERTIES AUTOMOC ON)

# 显式锁定项目自带 GLM（否则会命中 VulkanSDK 携带的 glm，版本 API 不一致）
target_include_directories(pcdv_renderer PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${PCDV_GLM_INCLUDE}
)

target_link_libraries(pcdv_renderer PUBLIC
    pcdv_common
    Qt6::Core Qt6::Gui Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets
)

# GLSL 资源：:/shaders/points.vert 等（ShaderManager 按此路径读取）
qt_add_resources(pcdv_renderer pcdv_renderer_shaders
    PREFIX "/"
    FILES
        shaders/points.vert
        shaders/points.frag
        shaders/background.vert
        shaders/background.frag
        shaders/grid.vert
        shaders/grid.frag
        shaders/selection.frag
)

message(STATUS "PCDV: renderer 目标就绪（GLSL 4.3 core + LOD 八叉树 + VBO/SSBO）")
