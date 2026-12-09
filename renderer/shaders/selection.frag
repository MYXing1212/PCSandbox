#version 430 core
/** 选择几何叠加：点选圆环脉冲（150ms 单次）/包围盒虚线。颜色来自 Token uniform。 */
uniform vec4 u_color;
out vec4 fragColor;

void main()
{
    fragColor = u_color;
}
