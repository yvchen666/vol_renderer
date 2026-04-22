#pragma once
#include <glad/gl.h>
#include <glm/glm.hpp>
#include <vector>

// VolumeData 封装一个 3D OpenGL 纹理对象。
// 调用 upload() 后 texID 有效，析构时自动删除。
struct VolumeData {
    GLuint texID = 0;
    int width  = 0;
    int height = 0;
    int depth  = 0;
    glm::vec3 spacing{1.0f};  // 体素各向异性间距（mm/voxel），用于正确的物理空间采样

    // 将 CPU 端 float 数组上传为 GL_R32F 3D 纹理。
    // data 长度必须 == w * h * d。
    void upload(const std::vector<float>& data, int w, int h, int d);

    // 绑定到指定纹理单元（默认 0）。
    void bind(int unit = 0) const;

    ~VolumeData();
};
