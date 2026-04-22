#pragma once
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <cmath>

// 与 module02 完全相同的轨道相机，复制到 module03 以保持模块独立性
struct OrbitCamera {
    float     yaw    = 0.0f;
    float     pitch  = 30.0f;
    float     radius = 3.0f;
    glm::vec3 target{0.5f};

    glm::vec3 position() const
    {
        float yr = glm::radians(yaw);
        float pr = glm::radians(pitch);
        return target + glm::vec3(
            radius * std::cos(pr) * std::sin(yr),
            radius * std::sin(pr),
            radius * std::cos(pr) * std::cos(yr)
        );
    }

    glm::mat4 view() const
    {
        return glm::lookAt(position(), target, glm::vec3(0, 1, 0));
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
};
