#pragma once
#include <glad/gl.h>
#include <vector>
#include <cstdint>
#include <algorithm>
#include <cmath>

// MinMaxVolume: builds a low-resolution 3D texture where each texel stores
// the (min, max) density of a brick of brickSize^3 original voxels.
// Used for Empty Space Skipping in ray casting.
struct MinMaxVolume {
    GLuint texID    = 0;
    int    brickSize = 8;   // each brick covers brickSize^3 voxels
    int    bW = 0, bH = 0, bD = 0; // brick grid dimensions

    // Build from raw float data [0,1] with volume dimensions W x H x D.
    void build(const std::vector<float>& rawData, int W, int H, int D) {
        bW = (W + brickSize - 1) / brickSize;
        bH = (H + brickSize - 1) / brickSize;
        bD = (D + brickSize - 1) / brickSize;

        std::vector<float> minMaxData(bW * bH * bD * 2, 0.0f);

        for (int bz = 0; bz < bD; ++bz) {
            for (int by = 0; by < bH; ++by) {
                for (int bx = 0; bx < bW; ++bx) {
                    float minVal = 1.0f;
                    float maxVal = 0.0f;

                    for (int lz = 0; lz < brickSize; ++lz) {
                        int z = bz * brickSize + lz;
                        if (z >= D) continue;
                        for (int ly = 0; ly < brickSize; ++ly) {
                            int y = by * brickSize + ly;
                            if (y >= H) continue;
                            for (int lx = 0; lx < brickSize; ++lx) {
                                int x = bx * brickSize + lx;
                                if (x >= W) continue;
                                float v = rawData[z * W * H + y * W + x];
                                minVal = std::min(minVal, v);
                                maxVal = std::max(maxVal, v);
                            }
                        }
                    }

                    int idx = (bz * bH * bW + by * bW + bx) * 2;
                    minMaxData[idx + 0] = minVal;
                    minMaxData[idx + 1] = maxVal;
                }
            }
        }

        if (texID != 0) glDeleteTextures(1, &texID);
        glCreateTextures(GL_TEXTURE_3D, 1, &texID);
        glTextureStorage3D(texID, 1, GL_RG32F, bW, bH, bD);
        glTextureSubImage3D(texID, 0, 0, 0, 0, bW, bH, bD,
                            GL_RG, GL_FLOAT, minMaxData.data());
        glTextureParameteri(texID, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTextureParameteri(texID, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTextureParameteri(texID, GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    }

    void bind(int unit = 3) const {
        glBindTextureUnit(unit, texID);
    }

    ~MinMaxVolume() {
        if (texID) glDeleteTextures(1, &texID);
    }
};
