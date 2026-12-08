#include "core/vulkan.hpp"
#include "gui/hud.hpp"
#include "world/world.hpp"
#include "world/raycast.hpp"

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

constexpr uint32_t INITIAL_WIDTH = 1280;
constexpr uint32_t INITIAL_HEIGHT = 720;

struct Camera {
    glm::vec3 pos{20.0f, 18.0f, 38.0f};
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

struct AppContext {
    core::VulkanRenderer* renderer = nullptr;
    Camera* camera = nullptr;
    bool* debugVisible = nullptr;
    bool cursorCaptured = true;
    bool hasLastCursor = false;
    double lastX = 0.0;
    double lastY = 0.0;
    bool breakRequested = false;
    bool placeRequested = false;
};

void framebufferResizeCallback(GLFWwindow* window, int width, int height) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (ctx && ctx->renderer && width > 0 && height > 0) {
        ctx->renderer->onResize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }
}

void keyCallback(GLFWwindow* window, int key, int, int action, int) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx) return;

    if (key == GLFW_KEY_F3 && action == GLFW_PRESS) {
        if (ctx->debugVisible) *ctx->debugVisible = !(*ctx->debugVisible);
    }
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
        ctx->cursorCaptured = false;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    }
}

void mouseButtonCallback(GLFWwindow* window, int button, int action, int) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx) return;

    if (!ctx->cursorCaptured && action == GLFW_PRESS) {
        ctx->cursorCaptured = true;
        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
        ctx->hasLastCursor = false;
        return;
    }

    if (ctx->cursorCaptured && action == GLFW_PRESS) {
        if (button == GLFW_MOUSE_BUTTON_LEFT) ctx->breakRequested = true;
        if (button == GLFW_MOUSE_BUTTON_RIGHT) ctx->placeRequested = true;
    }
}

void cursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx || !ctx->camera || !ctx->cursorCaptured) return;

    if (!ctx->hasLastCursor) {
        ctx->lastX = xpos; ctx->lastY = ypos; ctx->hasLastCursor = true;
        return;
    }

    const double dx = xpos - ctx->lastX;
    const double dy = ctx->lastY - ypos;
    ctx->lastX = xpos;
    ctx->lastY = ypos;

    ctx->camera->targetYaw += static_cast<float>(dx) * ctx->camera->sensitivity;
    ctx->camera->targetPitch = std::clamp(
        ctx->camera->targetPitch + static_cast<float>(dy) * ctx->camera->sensitivity, -89.0f, 89.0f);
}

std::string getShaderDirectory() {
    std::filesystem::path exeDir = std::filesystem::current_path();
#ifdef _WIN32
    wchar_t modulePath[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, modulePath, MAX_PATH) > 0) {
        exeDir = std::filesystem::path(modulePath).parent_path();
    }
#endif
    return (exeDir / "shaders").string();
}

std::string queryCpuName() {
#ifdef _WIN32
    HKEY hKey{};
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0, KEY_READ, &hKey) == ERROR_SUCCESS) {
        char buf[256]{};
        DWORD size = sizeof(buf);
        if (RegQueryValueExA(hKey, "ProcessorNameString", nullptr, nullptr, reinterpret_cast<LPBYTE>(buf), &size) == ERROR_SUCCESS) {
            RegCloseKey(hKey);
            std::string s(buf);
            while (!s.empty() && s.front() == ' ') s.erase(s.begin());
            return s.empty() ? "CPU" : s;
        }
        RegCloseKey(hKey);
    }
#endif
    return "CPU";
}

}

int main() {
    try {
        if (!glfwInit()) throw std::runtime_error("Failed to initialize GLFW");
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        GLFWwindow* window = glfwCreateWindow(INITIAL_WIDTH, INITIAL_HEIGHT, "Voxel Game", nullptr, nullptr);
        if (!window) {
            glfwTerminate();
            throw std::runtime_error("Failed to create GLFW window");
        }

        glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);

        world::World world(8);

        core::VulkanRenderer renderer(window, INITIAL_WIDTH, INITIAL_HEIGHT, getShaderDirectory());
        renderer.uploadWorldQuads(world);

        gui::ProcessMonitor procMon;
        const std::string cpuName = queryCpuName();
        const std::string gpuName = renderer.gpuName();

        Camera camera;
        bool debugVisible = false;
        AppContext ctx{&renderer, &camera, &debugVisible, true, false, 0.0, 0.0, false, false};

        glfwSetWindowUserPointer(window, &ctx);
        glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);
        glfwSetKeyCallback(window, keyCallback);
        glfwSetMouseButtonCallback(window, mouseButtonCallback);
        glfwSetCursorPosCallback(window, cursorPosCallback);

        double lastTime = glfwGetTime();
        double fpsAccumTime = 0.0;
        uint32_t fpsFrames = 0;
        double currentFps = 0.0;
        double currentFrameMs = 0.0;

        while (!glfwWindowShouldClose(window)) {
            glfwPollEvents();

            const double now = glfwGetTime();
            const double rawDt = std::max(0.000001, now - lastTime);
            const float dt = static_cast<float>(std::clamp(rawDt, 0.0, 0.05));
            lastTime = now;

            fpsAccumTime += rawDt;
            ++fpsFrames;
            if (fpsAccumTime >= 0.25) {
                currentFps = static_cast<double>(fpsFrames) / fpsAccumTime;
                currentFrameMs = (fpsAccumTime / static_cast<double>(fpsFrames)) * 1000.0;
                procMon.update(fpsAccumTime);
                fpsAccumTime = 0.0;
                fpsFrames = 0;
            }

            camera.update(window, dt);

            // Стриминг чанков — дренирует futures, ставит новые задачи,
            // заполняет pendingUpdates_
            world.update(camera.pos);

            const world::RaycastResult hit = world::raycastWorld(world, camera.pos, camera.forward(), 8.0f);

            if (ctx.breakRequested) {
                ctx.breakRequested = false;
                if (hit.hit) {
                    world.setBlock(hit.bx, hit.by, hit.bz, world::BlockType::Air);
                    // remeshDirtyChunks больше не нужен — setBlock сам помечает dirty,
                    // а update() пересоберёт меш в ближайшем кадре
                }
            }
            if (ctx.placeRequested) {
                ctx.placeRequested = false;
                if (hit.hit) {
                    int px = hit.bx + hit.nx, py = hit.by + hit.ny, pz = hit.bz + hit.nz;
                    glm::ivec3 camVoxel(static_cast<int>(std::floor(camera.pos.x)), static_cast<int>(std::floor(camera.pos.y)), static_cast<int>(std::floor(camera.pos.z)));
                    if (glm::ivec3(px, py, pz) != camVoxel) {
                        world.setBlock(px, py, pz, world::BlockType::Stone);
                    }
                }
            }

            glm::vec4 highlight(0.0f);
            if (hit.hit) {
                highlight = glm::vec4(static_cast<float>(hit.bx), static_cast<float>(hit.by), static_cast<float>(hit.bz), 1.0f);
            }

            const VkExtent2D ext = renderer.swapchainExtent();
            const float aspect = (ext.width > 0 && ext.height > 0) ? static_cast<float>(ext.width) / static_cast<float>(ext.height) : static_cast<float>(INITIAL_WIDTH) / static_cast<float>(INITIAL_HEIGHT);
            const glm::mat4 view = glm::lookAt(camera.pos, camera.pos + camera.forward(), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 proj = glm::perspective(glm::radians(65.0f), aspect, 0.1f, 300.0f);
            proj[1][1] *= -1.0f;
            const glm::mat4 viewProj = proj * view;

            gui::DebugMetrics metrics{};
            metrics.visible = debugVisible;
            metrics.fps = currentFps;
            metrics.frameMs = currentFrameMs;
            metrics.width = ext.width;
            metrics.height = ext.height;
            metrics.gpuName = gpuName;
            metrics.cpuName = cpuName;
            metrics.processCpuPercent = procMon.cpuPercent();
            metrics.processRamMb = procMon.ramMb();
            metrics.processVramMb = procMon.vramMb();
            metrics.camX = camera.pos.x;
            metrics.camY = camera.pos.y;
            metrics.camZ = camera.pos.z;

            renderer.drawFrame(viewProj, camera.pos, world, metrics, highlight);

            // Очищаем очередь СТРОГО после отрисовки
            world.clearPendingUpdates();
        }

        renderer.waitIdle();
        glfwDestroyWindow(window);
        glfwTerminate();
    } catch (const std::exception& e) {
        std::cerr << "[FATAL] " << e.what() << std::endl;
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
