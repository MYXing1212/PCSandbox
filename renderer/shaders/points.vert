#version 430 core
/**
 * 点云顶点着色器（架构 §3.3）。
 * a_positionIndex.xyz = 世界坐标(mm)，.w = 属性 SSBO 的全局索引。
 * 每个可见节点一段连续区间，索引在 CPU 侧按 LOD 选择结果组装。
 */
layout(location = 0) in vec4 a_positionIndex;

uniform mat4  u_viewProj;
uniform float u_pointSize;
uniform float u_pixelRatio;
uniform float u_viewportHeight;

out float v_index;

void main()
{
    vec4 clip = u_viewProj * vec4(a_positionIndex.xyz, 1.0);
    gl_Position = clip;
    // 点大小是"屏幕像素"，不是"世界尺寸"。
    // 旧实现用 u_viewportHeight*0.5/clip.w 做世界尺度衰减，结果与数据量纲强耦合：
    // 毫米级点云 2px 正好，换成米/无量纲数据（如 12 单位宽的工件）就会算出 60px，
    // 整片点云糊成墨团。这里直接按像素给，CloudCompare 也是这个策略。
    gl_PointSize = clamp(u_pointSize * u_pixelRatio, 1.0, 32.0);
    v_index = a_positionIndex.w;
}
