#pragma once
#include <glad/gl.h>
#include <glm/glm.hpp>
#include <vector>
#include <cstdio>
#include <cmath>
#include <algorithm>

// GradientVolume：CPU 端预计算梯度场，存为 GL_RGBA16F 3D 纹理
// - rgb = 梯度方向（中心差分）
// - a   = 梯度模长
struct GradientVolume {
    GLuint texID = 0;

    // 从原始密度场计算梯度，支持各向异性体素间距修正
    // rawData: 线性化密度数据 [z*H*W + y*W + x]（float，归一化到 0~1）
    // W,H,D: 体数据尺寸
    // spacing: 各轴体素间距（毫米或归一化单位），默认 (1,1,1)
    void compute(const std::vector<float>& rawData, int W, int H, int D,
                 glm::vec3 spacing = glm::vec3(1.0f))
    {
        // 每个体素存 (gx, gy, gz, magnitude)
        std::vector<glm::vec4> gradData(W * H * D);

        auto idx = [&](int x, int y, int z) -> float {
            x = std::clamp(x, 0, W - 1);
            y = std::clamp(y, 0, H - 1);
            z = std::clamp(z, 0, D - 1);
            return rawData[z * H * W + y * W + x];
        };

        float maxMag = 0.0f;

        for (int z = 0; z < D; ++z)
        for (int y = 0; y < H; ++y)
        for (int x = 0; x < W; ++x)
        {
            // 中心差分（边界处用单边差分，clamp 处理）
            float gx = (idx(x+1,y,z) - idx(x-1,y,z)) / (2.0f * spacing.x);
            float gy = (idx(x,y+1,z) - idx(x,y-1,z)) / (2.0f * spacing.y);
            float gz = (idx(x,y,z+1) - idx(x,y,z-1)) / (2.0f * spacing.z);

            float mag = std::sqrt(gx*gx + gy*gy + gz*gz);
            maxMag = std::max(maxMag, mag);

            gradData[z * H * W + y * W + x] = glm::vec4(gx, gy, gz, mag);
        }

        // 归一化梯度（除以最大模长，避免 FP16 溢出）
        if (maxMag > 0.0f) {
            for (auto& g : gradData) {
                g.x /= maxMag;
                g.y /= maxMag;
                g.z /= maxMag;
                g.w /= maxMag;
            }
        }

        // 上传 GL_RGBA16F 3D 纹理（DSA 风格）
        if (texID) glDeleteTextures(1, &texID);
        glCreateTextures(GL_TEXTURE_3D, 1, &texID);
        glTextureStorage3D(texID, 1, GL_RGBA16F, W, H, D);
        glTextureSubImage3D(texID, 0, 0, 0, 0, W, H, D,
                            GL_RGBA, GL_FLOAT, gradData.data());
        glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);

        printf("[GradientVolume] 计算完成，最大梯度模长=%.4f，已归一化上传\n", maxMag);
    }

    // 绑定到指定纹理单元
    void bind(int unit = 2) const
    {
        glBindTextureUnit(unit, texID);
    }

    ~GradientVolume()
    {
        if (texID) glDeleteTextures(1, &texID);
    }

    // 禁止复制
    GradientVolume(const GradientVolume&)            = delete;
    GradientVolume& operator=(const GradientVolume&) = delete;
    GradientVolume() = default;
    GradientVolume(GradientVolume&& o) noexcept : texID(o.texID) { o.texID = 0; }
};
