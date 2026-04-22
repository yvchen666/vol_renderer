#version 450 core

in  vec2 vTexCoord;
out vec4 fragColor;

uniform sampler3D uVolume;   // 3D 体纹理（GL_R32F）
uniform float     uSliceZ;  // 切片深度位置 [0.0, 1.0]

void main()
{
    // 构造 3D 纹理坐标：XY 来自屏幕 UV，Z 由 uniform 控制
    vec3 texCoord = vec3(vTexCoord.x, vTexCoord.y, uSliceZ);

    // 采样 3D 纹理，只取 R 通道（密度值）
    float density = texture(uVolume, texCoord).r;

    // 密度直接映射为灰度：0.0 = 黑，1.0 = 白
    fragColor = vec4(vec3(density), 1.0);
}
