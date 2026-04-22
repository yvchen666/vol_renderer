#version 450 core

// 全屏四边形顶点着色器，不需要任何顶点缓冲。
// 用 gl_VertexID 直接生成 NDC 坐标，绘制调用 glDrawArrays(GL_TRIANGLES, 0, 6) 即可。

out vec2 vTexCoord;  // 传递给片段着色器的 UV 坐标 [0,1]

void main()
{
    // 六个顶点构成两个三角形覆盖全屏
    // 顶点顺序：左下-右下-右上 | 左下-右上-左上
    const vec2 positions[6] = vec2[6](
        vec2(-1.0, -1.0),
        vec2( 1.0, -1.0),
        vec2( 1.0,  1.0),
        vec2(-1.0, -1.0),
        vec2( 1.0,  1.0),
        vec2(-1.0,  1.0)
    );

    vec2 pos = positions[gl_VertexID];
    gl_Position = vec4(pos, 0.0, 1.0);

    // NDC [-1,1] 映射到 UV [0,1]
    vTexCoord = pos * 0.5 + 0.5;
}
