#version 430 core
/** 地面网格 + 三色坐标轴：每顶点自带颜色（由 Token 注入的 CPU 颜色数组）。 */
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec4 a_color;

uniform mat4 u_viewProj;

out vec4 v_color;
out vec3 v_world;

void main()
{
    gl_Position = u_viewProj * vec4(a_position, 1.0);
    v_color = a_color;
    v_world = a_position;
}
