#pragma once

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>

namespace app {

struct Camera {
    glm::vec3 pos{20.0f, 120.0f, 38.0f};
    glm::vec3 velocity{0.0f};
    float yaw = -125.0f;
    float pitch = -22.0f;
    float targetYaw = -125.0f;
    float targetPitch = -22.0f;
    float maxSpeed = 16.0f;
    float accel = 14.0f;
    float damping = 12.0f;
    float lookSmoothing = 22.0f;
    float sensitivity = 0.09f;

    glm::vec3 forward() const {
        const float rYaw = glm::radians(yaw);
        const float rPitch = glm::radians(pitch);
        glm::vec3 dir;
        dir.x = std::cos(rYaw) * std::cos(rPitch);
        dir.y = std::sin(rPitch);
        dir.z = std::sin(rYaw) * std::cos(rPitch);
        return glm::normalize(dir);
    }

    glm::vec3 right() const {
        return glm::normalize(glm::cross(forward(), glm::vec3(0.0f, 1.0f, 0.0f)));
    }

    void update(GLFWwindow* window, float dt) {
        const float lookAlpha = 1.0f - std::exp(-lookSmoothing * dt);
        yaw += (targetYaw - yaw) * lookAlpha;
        pitch += (targetPitch - pitch) * lookAlpha;

        const glm::vec3 fwd = forward();
        const glm::vec3 flatFwd = glm::normalize(glm::vec3(fwd.x, 0.0f, fwd.z));
        const glm::vec3 rgt = right();

        glm::vec3 wishDir{0.0f};
        if (glfwGetKey(window, GLFW_KEY_W) == GLFW_PRESS) wishDir += flatFwd;
        if (glfwGetKey(window, GLFW_KEY_S) == GLFW_PRESS) wishDir -= flatFwd;
        if (glfwGetKey(window, GLFW_KEY_D) == GLFW_PRESS) wishDir += rgt;
        if (glfwGetKey(window, GLFW_KEY_A) == GLFW_PRESS) wishDir -= rgt;
        if (glfwGetKey(window, GLFW_KEY_SPACE) == GLFW_PRESS) wishDir.y += 1.0f;
        if (glfwGetKey(window, GLFW_KEY_LEFT_SHIFT) == GLFW_PRESS) wishDir.y -= 1.0f;

        if (glm::length(wishDir) > 0.0001f) {
            wishDir = glm::normalize(wishDir);
            const glm::vec3 targetVel = wishDir * maxSpeed;
            const float moveAlpha = 1.0f - std::exp(-accel * dt);
            velocity += (targetVel - velocity) * moveAlpha;
        } else {
            const float stopAlpha = 1.0f - std::exp(-damping * dt);
            velocity += (glm::vec3(0.0f) - velocity) * stopAlpha;
        }
        pos += velocity * dt;
    }
};

} // namespace app
