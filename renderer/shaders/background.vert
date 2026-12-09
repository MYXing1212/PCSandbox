#version 430 core
/** 全屏三角形背景：无 VBO，仅用 gl_VertexID 生成覆盖屏幕的三角形。
 *  用三元表达式代替位运算（gl_VertexID<<1 在部分驱动/GLSL 编译器上编译失败，
 *  会导致 ShaderManager::initialize() 的 && 链断裂、m_ready=false、视口全黑）。 */
out vec2 v_uv;

void main()
{
    // 顶点 0: (-1,-1)  顶点 1: (3,-1)  顶点 2: (-1,3) —— 覆盖整个 NDC。
    const float x = (gl_VertexID == 1) ? 3.0 : -1.0;
    const float y = (gl_VertexID == 2) ? 3.0 : -1.0;
    gl_Position = vec4(x, y, 0.0, 1.0);
    v_uv = vec2(x, y) * 0.5 + 0.5;  // NDC → [0,2]；可见区 [0,1]，frag 里 clamp。
}
