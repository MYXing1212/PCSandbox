#version 430 core
/** 网格线随视距淡出，不与数据色争抢（UIUX §7.1）。 */
in vec4 v_color;
in vec3 v_world;
uniform vec3 u_cameraPos;
uniform float u_fadeDistance;
out vec4 fragColor;

void main()
{
    float d = distance(v_world, u_cameraPos);
    float fade = 1.0 - smoothstep(u_fadeDistance * 0.6, u_fadeDistance, d);
    if (fade <= 0.01) discard;
    fragColor = vec4(v_color.rgb, v_color.a * fade);
}
