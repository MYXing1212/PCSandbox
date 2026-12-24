#version 430 core
/**
 * 点云片元着色器（架构 §3.3）：五种着色模式 + LUT + NaN 中灰 + 缺陷脉冲。
 * 主题色（NaN/缺陷 NG）由 app 从 design-tokens.json 注入为 uniform，非硬编码。
 */
struct PointAttrib {
    float scalar;
    int   label;       // 与 C++ uint32_t 位布局一致；用 int 规避 ANGLE/D3D 对 uint 的转译差异
    int   rgbPacked;   // 0x00BBGGRR
    float nx;
    float ny;
    float nz;
};
layout(std430, binding = 0) readonly buffer Attribs { PointAttrib u_attrs[]; };

uniform sampler2D u_lut;
uniform int   u_mode;          // 0 rgb | 1 normal | 2 scalar | 3 intensity | 4 classify
uniform float u_vmin;
uniform float u_vmax;
uniform float u_time;          // 秒，驱动缺陷脉冲（800ms 循环）
uniform bool  u_defectHighlight;
uniform vec3  u_nanColor;      // --nan-point
uniform vec3  u_defectNg;      // --defect-ng
uniform float u_rgbGain;       // 顶点 RGB 亮度增益（1.0 为原始）
uniform int   u_highlightLabel; // 特征实例高亮标签（>0 生效；0 关闭）
uniform vec3  u_highlightColor; // 高亮强调色（app 从设计 Token 注入）

in float v_index;
out vec4  fragColor;

void main()
{
    // CloudCompare 风格圆点 sprite。
    vec2 uv = gl_PointCoord - vec2(0.5);
    if (dot(uv, uv) > 0.25) discard;

    int idx = int(v_index);
    PointAttrib a = u_attrs[idx];
    vec3 color = u_nanColor;
    float alpha = 1.0;

    if (u_mode == 0) {
        int pk = a.rgbPacked;
        // 无 RGB 属性的点云（纯 XYZ/ASC）打包为 0，直接当黑色会把整个模型画成墨团。
        if (pk == 0) {
            color = u_nanColor;
        } else {
            color = vec3(float(pk & 255), float((pk >> 8) & 255),
                         float((pk >> 16) & 255)) / 255.0;
            // 暗光/过曝扫描件常用 RGB 增益压暗或提亮；钳在 [0,1] 防止溢出失真。
            color = clamp(color * max(u_rgbGain, 0.01), 0.0, 1.0);
        }
    } else if (u_mode == 1) {
        vec3 n = normalize(vec3(a.nx, a.ny, a.nz) + vec3(1e-6));
        color = 0.5 * n + 0.5;
    } else if (u_mode == 2 || u_mode == 3) {
        float s = a.scalar;
        float t = (s - u_vmin) / max(u_vmax - u_vmin, 1e-9);
        // AC-13：NaN / 越界一律中灰，不用异常色。
        if (isnan(s) || isinf(s) || t < 0.0 || t > 1.0) {
            color = u_nanColor;
        } else {
            color = texture(u_lut, vec2(clamp(t, 0.0, 1.0), 0.5)).rgb;
        }
    } else if (u_mode == 4) {
        float t = (float(a.label % 8) + 0.5) / 8.0;
        color = texture(u_lut, vec2(t, 0.5)).rgb;
    }

    // 缺陷脉冲：功能性动效（UIUX §8，800ms 循环），只在开关打开且 label>0 时生效。
    if (u_defectHighlight && a.label > 0) {
        float pulse = 0.5 + 0.5 * sin(6.2831853 * u_time / 0.8);
        color = mix(color, u_defectNg, 0.35 + 0.35 * pulse);
        alpha = 0.75 + 0.25 * pulse;
    }
    // 特征实例高亮（特征列表选中行联动）：命中标签的点提亮到强调色，其余压暗弱化，
    // 保证在任意着色模式下"选中的那一个特征"都能一眼分辨。
    if (u_highlightLabel > 0) {
        if (a.label == u_highlightLabel) {
            color = mix(color, u_highlightColor, 0.62);
            color = mix(color, vec3(1.0), 0.16);
            alpha = 1.0;
        } else {
            color = mix(color, u_nanColor * 0.32, 0.82);
            alpha *= 0.38;
        }
    }
    fragColor = vec4(color, alpha);
}
