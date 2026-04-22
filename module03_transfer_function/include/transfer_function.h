#pragma once
#include <glad/gl.h>
#include <glm/glm.hpp>
#include <array>

// TransferFunction — 密度 [0,1] 到 RGBA 颜色的映射表
// 存储为 256×1 的 GL_RGBA8 1D 纹理（实际用 GL_TEXTURE_2D 的 height=1 模拟）
struct TransferFunction {
    GLuint texID = 0;
    std::array<glm::vec4, 256> table{};  // rgba，每分量 [0,1]

    // preset 0 = bone（骨骼：高密度白色，高不透明度）
    // preset 1 = tissue（软组织：中密度红色，半透明）
    // preset 2 = rainbow（彩虹全显，调试用）
    void setPreset(int preset);

    // 上传 table 到 GPU 纹理（必须在 GL context 激活后调用）
    void upload();

    // 绑定到指定纹理单元（默认 1，因为 0 通常给体纹理）
    void bind(int unit = 1) const;

    ~TransferFunction();
};
