#version 450 core

layout(location = 0) in vec3 aPos;  // 包围盒顶点（模型空间）

uniform mat4 uMVP;   // 模型-视图-投影矩阵
uniform mat4 uModel; // 模型矩阵（用于转换到世界空间/纹理空间）

out vec3 vPos;  // 顶点在纹理空间中的坐标（传给 fragment 做入射/出射点插值）

void main()
{
    // vPos 是体纹理空间坐标 [0,1]³，包围盒顶点直接就是纹理坐标
    vPos = aPos;
    gl_Position = uMVP * vec4(aPos, 1.0);
}
