#include "app/camera.hpp"
#include "core/vulkan.hpp"
#include "platform/system_info.hpp"
#include "ui/screens/debug_f3_hud.hpp"
#include "ui/screens/pause_menu.hpp"
#include "ui/ui_types.hpp"
#include "world/raycast.hpp"
#include "world/world.hpp"
#include "world/gen/biome_dump.hpp"
#include "world/gen/biome.hpp"

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>

namespace {

constexpr uint32_t INITIAL_WIDTH = 1280;
constexpr uint32_t INITIAL_HEIGHT = 720;

struct AppContext {
    GLFWwindow* window = nullptr;
    core::VulkanRenderer* renderer = nullptr;
    app::Camera* camera = nullptr;
    bool* debugVisible = nullptr;
    bool cursorCaptured = true;
    bool hasLastCursor = false;
    double lastX = 0.0;
    double lastY = 0.0;
    bool breakRequested = false;
    bool placeRequested = false;

    glm::vec2 camAngularVel{0,0};
};

void setPauseState(AppContext* ctx, bool paused) {
    if (!ctx || !ctx->window) return;
    ctx->cursorCaptured = !paused;
    ctx->hasLastCursor = false;
    glfwSetInputMode(ctx->window, GLFW_CURSOR, paused ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    if (ctx->renderer) {
        ctx->renderer->uiManager().setPauseMenuVisible(paused);
    }
}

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
        if (ctx->debugVisible) {
            *ctx->debugVisible = !(*ctx->debugVisible);
            if (ctx->renderer) {
                ctx->renderer->uiManager().setDebugVisible(*ctx->debugVisible);
            }
        }
    }
    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
        const bool isPaused = ctx->renderer && ctx->renderer->uiManager().isPauseMenuVisible();
        setPauseState(ctx, !isPaused);
    }
}

void mouseButtonCallback(GLFWwindow* window, int button, int action, int) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx) return;

    double mx = 0.0;
    double my = 0.0;
    glfwGetCursorPos(window, &mx, &my);

    if (!ctx->cursorCaptured) {
        if (ctx->renderer) {
            if (action == GLFW_PRESS) {
                ctx->renderer->uiManager().onMouseDown(static_cast<float>(mx), static_cast<float>(my), button);
            } else if (action == GLFW_RELEASE) {
                ctx->renderer->uiManager().onMouseUp(static_cast<float>(mx), static_cast<float>(my), button);
            }
        }
        return;
    }

    if (action == GLFW_PRESS) {
        if (button == GLFW_MOUSE_BUTTON_LEFT) ctx->breakRequested = true;
        if (button == GLFW_MOUSE_BUTTON_RIGHT) ctx->placeRequested = true;
    }
}

void cursorPosCallback(GLFWwindow* window, double xpos, double ypos) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx) return;

    if (!ctx->cursorCaptured) {
        if (ctx->renderer) {
            ctx->renderer->uiManager().onMouseMove(static_cast<float>(xpos), static_cast<float>(ypos));
        }
        return;
    }

    if (!ctx->camera) return;

    if (!ctx->hasLastCursor) {
        ctx->lastX = xpos; ctx->lastY = ypos; ctx->hasLastCursor = true;
        return;
    }
    const double dx = xpos - ctx->lastX;
    const double dy = ctx->lastY - ypos;
    ctx->lastX = xpos;
    ctx->lastY = ypos;
    ctx->camera->targetYaw += static_cast<float>(dx) * ctx->camera->sensitivity;
    ctx->camera->targetPitch = std::clamp(ctx->camera->targetPitch + static_cast<float>(dy) * ctx->camera->sensitivity, -89.0f, 89.0f);
}

void scrollCallback(GLFWwindow* window, double xoffset, double yoffset) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx || ctx->cursorCaptured || !ctx->renderer) return;

    double mx = 0.0;
    double my = 0.0;
    glfwGetCursorPos(window, &mx, &my);
    ctx->renderer->uiManager().onScroll(
        static_cast<float>(mx),
        static_cast<float>(my),
        static_cast<float>(xoffset),
        static_cast<float>(yoffset)
    );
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

        world::World world(6);
        std::cout << "[WorldGen] Dumping biome map (512x512) to biome_map.ppm..." << std::endl;
        world::gen::dumpBiomeMapPPM(world, -256, -256, 512, 512, "biome_map.ppm");
        std::cout << "[WorldGen] Done. Open biome_map.ppm in any image viewer." << std::endl;
        core::VulkanRenderer renderer(window, INITIAL_WIDTH, INITIAL_HEIGHT, platform::getShaderDirectory());
        renderer.uploadWorldQuads(world);

        ui::ProcessMonitor procMon;
        const std::string cpuName = platform::queryCpuName();
        const std::string gpuName = renderer.gpuName();

        app::Camera camera;
        bool debugVisible = false;
        AppContext ctx{window, &renderer, &camera, &debugVisible, true, false, 0.0, 0.0, false, false};

        if (auto* pauseMenu = renderer.uiManager().getLayer<ui::PauseMenu>(ui::UiLayer::PauseMenu)) {
            pauseMenu->setOnResume([&ctx]() {
                setPauseState(&ctx, false);
            });
            pauseMenu->setOnSettings([]() {
            });
            pauseMenu->setOnExit([window]() {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            });
        }

        glfwSetWindowUserPointer(window, &ctx);
        glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);
        glfwSetKeyCallback(window, keyCallback);
        glfwSetMouseButtonCallback(window, mouseButtonCallback);
        glfwSetCursorPosCallback(window, cursorPosCallback);
        glfwSetScrollCallback(window, scrollCallback);

        double lastTime = glfwGetTime();
        double fpsAccumTime = 0.0;
        uint32_t fpsFrames = 0;
        double currentFps = 0.0;
        double currentFrameMs = 0.0;

        float prevYaw   = camera.yaw;
        float prevPitch = camera.pitch;
        glm::vec2 smoothedAngVel{0.0f, 0.0f};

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

            if (ctx.cursorCaptured) {
                camera.update(window, dt);
            } else {
                camera.velocity = glm::vec3(0.0f);
            }

            const float yawDelta   = camera.yaw   - prevYaw;
            const float pitchDelta = camera.pitch - prevPitch;
            prevYaw   = camera.yaw;
            prevPitch = camera.pitch;

            const glm::vec2 instantAngVel(yawDelta / std::max(dt, 0.001f), pitchDelta / std::max(dt, 0.001f));
            smoothedAngVel = glm::mix(smoothedAngVel, instantAngVel, 0.2f);

            world.update(camera.pos);

            const world::RaycastResult hit = ctx.cursorCaptured
                ? world::raycastWorld(world, camera.pos, camera.forward(), 8.0f)
                : world::RaycastResult{};

            if (ctx.breakRequested) {
                ctx.breakRequested = false;
                if (hit.hit) world.setBlock(hit.bx, hit.by, hit.bz, world::BlockType::Air);
            }
            if (ctx.placeRequested) {
                ctx.placeRequested = false;
                if (hit.hit) {
                    int px = hit.bx + hit.nx, py = hit.by + hit.ny, pz = hit.bz + hit.nz;
                    glm::ivec3 camVoxel(static_cast<int>(std::floor(camera.pos.x)), static_cast<int>(std::floor(camera.pos.y)), static_cast<int>(std::floor(camera.pos.z)));
                    if (glm::ivec3(px, py, pz) != camVoxel)
                        world.setBlock(px, py, pz, world::BlockType::Stone);
                }
            }

            glm::vec4 highlight(0.0f);
            if (hit.hit)
                highlight = glm::vec4(static_cast<float>(hit.bx), static_cast<float>(hit.by), static_cast<float>(hit.bz), 1.0f);

            const VkExtent2D ext = renderer.swapchainExtent();
            const float aspect = (ext.width > 0 && ext.height > 0) ? static_cast<float>(ext.width) / static_cast<float>(ext.height) : static_cast<float>(INITIAL_WIDTH) / static_cast<float>(INITIAL_HEIGHT);
            const glm::mat4 view = glm::lookAt(camera.pos, camera.pos + camera.forward(), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 proj = glm::perspective(glm::radians(65.0f), aspect, 0.1f, 500.0f);
            proj[1][1] *= -1.0f;
            const glm::mat4 viewProj = proj * view;

            ui::DebugMetrics metrics{};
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

            if (debugVisible) {
                const world::gen::Biome playerBiome = world.biomeAt(
                    static_cast<int>(std::floor(camera.pos.x)),
                    static_cast<int>(std::floor(camera.pos.z)));
                metrics.currentBiome = world::gen::biomeName(playerBiome);
            }

            if (renderer.drawFrame(viewProj, camera.pos, smoothedAngVel, world, metrics, highlight)) {
                world.clearPendingUpdates();
            }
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
