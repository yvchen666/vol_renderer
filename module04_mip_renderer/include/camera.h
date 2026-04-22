#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

// 轨道相机（Orbit Camera）
// 围绕 target 点旋转，支持鼠标拖拽旋转和滚轮缩放。
struct OrbitCamera {
    float     yaw    = 0.0f;
    float     pitch  = 30.0f;
    float     radius = 3.0f;
    glm::vec3 target{0.5f};

    glm::mat4 view() const
    {
        float yRad = glm::radians(yaw);
        float pRad = glm::radians(pitch);
        glm::vec3 offset(
            radius * std::cos(pRad) * std::sin(yRad),
            radius * std::sin(pRad),
            radius * std::cos(pRad) * std::cos(yRad)
        );
        glm::vec3 eye = target + offset;
        return glm::lookAt(eye, target, glm::vec3(0, 1, 0));
    }

    glm::mat4 proj(float aspect) const
    {
        return glm::perspective(glm::radians(45.0f), aspect, 0.01f, 100.0f);
    }

    void processMouseDelta(float dx, float dy)
    {
        yaw   += dx * 0.3f;
        pitch += dy * 0.3f;
        pitch  = glm::clamp(pitch, -89.0f, 89.0f);
    }

    void processScroll(float dy)
    {
        radius -= dy * 0.2f;
        radius  = glm::clamp(radius, 0.5f, 20.0f);
    }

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
