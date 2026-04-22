#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

// 轨道相机（Orbit Camera）
// 围绕 target 点旋转，支持鼠标拖拽旋转和滚轮缩放。
struct OrbitCamera {
    float     yaw    = 0.0f;     // 水平旋转角（度）
    float     pitch  = 30.0f;   // 垂直旋转角（度），正值向上看
    float     radius = 3.0f;    // 到目标点距离
    glm::vec3 target{0.5f};     // 观察目标点（体中心）

    // 返回观察矩阵
    glm::mat4 view() const
    {
        float yRad = glm::radians(yaw);
        float pRad = glm::radians(pitch);

        // 球坐标 -> 直角坐标（相机位置相对于 target）
        glm::vec3 offset(
            radius * std::cos(pRad) * std::sin(yRad),
            radius * std::sin(pRad),
            radius * std::cos(pRad) * std::cos(yRad)
        );
        glm::vec3 eye = target + offset;
        return glm::lookAt(eye, target, glm::vec3(0, 1, 0));
    }

    // 返回透视投影矩阵
    glm::mat4 proj(float aspect) const
    {
        return glm::perspective(glm::radians(45.0f), aspect, 0.01f, 100.0f);
    }

    // 鼠标移动增量（像素）-> 旋转
    void processMouseDelta(float dx, float dy)
    {
        yaw   += dx * 0.3f;
        pitch += dy * 0.3f;
        pitch  = glm::clamp(pitch, -89.0f, 89.0f);
    }

    // 滚轮增量 -> 缩放
    void processScroll(float dy)
    {
        radius -= dy * 0.2f;
        radius  = glm::clamp(radius, 0.5f, 20.0f);
    }

    // 获取相机世界坐标（供着色器 uniform 使用）
    glm::vec3 position() const
    {
        float yRad = glm::radians(yaw);
        float pRad = glm::radians(pitch);
        glm::vec3 offset(
            radius * std::cos(pRad) * std::sin(yRad),
            radius * std::sin(pRad),
            radius * std::cos(pRad) * std::cos(yRad)
        );
        return target + offset;
    }
};
