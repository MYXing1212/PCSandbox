#version 430 core
/** 视口深灰渐变背景：两端颜色均来自 RendererPalette（Token 注入），不硬编码。 */
in vec2 v_uv;
uniform vec3 u_topColor;
uniform vec3 u_bottomColor;
out vec4 fragColor;

void main()
{
    float t = clamp(v_uv.y, 0.0, 1.0);
    t = t * t * (3.0 - 2.0 * t);  // smoothstep 过渡，避免色带
    fragColor = vec4(mix(u_bottomColor, u_topColor, t), 1.0);
}
