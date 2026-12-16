#include "app/camera.hpp"
#include "app/game_settings.hpp"
#include "core/vulkan.hpp"
#include "platform/system_info.hpp"
#include "ui/screens/debug_f3_hud.hpp"
#include "ui/screens/pause_menu.hpp"
#include "ui/screens/settings_menu.hpp"
#include "ui/screens/world_hud.hpp"
#include "ui/ui_types.hpp"
#include "world/raycast.hpp"
#include "world/voxel_format.hpp"
#include "world/world.hpp"
#include "world/gen/biome_dump.hpp"
#include "world/gen/biome.hpp"

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {

constexpr uint32_t INITIAL_WIDTH = 1280;
constexpr uint32_t INITIAL_HEIGHT = 720;

struct AppContext {
    GLFWwindow* window = nullptr;
    core::VulkanRenderer* renderer = nullptr;
    app::Camera* camera = nullptr;
    app::GameSettings* settings = nullptr;
    bool* debugVisible = nullptr;
    bool cursorCaptured = true;
    bool hasLastCursor = false;
    double lastX = 0.0;
    double lastY = 0.0;
    bool breakRequested = false;
    bool placeRequested = false;

    glm::vec2 camAngularVel{0,0};
};

bool isBindingPressed(GLFWwindow* window, const app::KeyBinding& b) {
    if (!window) return false;
    if (b.device == 1) {
        return b.code >= 0 && glfwGetMouseButton(window, b.code) == GLFW_PRESS;
    }
    return b.code != GLFW_KEY_UNKNOWN && glfwGetKey(window, b.code) == GLFW_PRESS;
}

void syncWorldHudVisibility(AppContext* ctx) {
    if (!ctx || !ctx->renderer) return;
    if (auto* worldHud = ctx->renderer->uiManager().getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay)) {
        worldHud->setVisible(ctx->cursorCaptured);
    }
}

void setPauseState(AppContext* ctx, bool paused) {
    if (!ctx || !ctx->window) return;
    ctx->cursorCaptured = !paused;
    ctx->hasLastCursor = false;
    glfwSetInputMode(ctx->window, GLFW_CURSOR, paused ? GLFW_CURSOR_NORMAL : GLFW_CURSOR_DISABLED);
    if (ctx->renderer) {
        ctx->renderer->uiManager().setPauseMenuVisible(paused);
        if (!paused) {
            ctx->renderer->uiManager().setSettingsMenuVisible(false);
        }
        syncWorldHudVisibility(ctx);
    }
}

void openSettingsFromPause(AppContext* ctx) {
    if (!ctx || !ctx->renderer) return;
    ctx->cursorCaptured = false;
    ctx->hasLastCursor = false;
    glfwSetInputMode(ctx->window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
    ctx->renderer->uiManager().setPauseMenuVisible(false);
    ctx->renderer->uiManager().setSettingsMenuVisible(true);
    syncWorldHudVisibility(ctx);
}

void returnToPauseFromSettings(AppContext* ctx) {
    if (!ctx || !ctx->renderer) return;
    ctx->renderer->uiManager().setSettingsMenuVisible(false);
    ctx->renderer->uiManager().setPauseMenuVisible(true);
}

void framebufferResizeCallback(GLFWwindow* window, int width, int height) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (ctx && ctx->renderer && width > 0 && height > 0) {
        ctx->renderer->onResize(static_cast<uint32_t>(width), static_cast<uint32_t>(height));
    }
}

void keyCallback(GLFWwindow* window, int key, int, int action, int mods) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx) return;

    if (action == GLFW_PRESS && ctx->renderer && ctx->renderer->uiManager().onKeyDown(key, mods)) {
        return;
    }

    if (action == GLFW_PRESS && ctx->cursorCaptured && ctx->renderer) {
        if (key >= GLFW_KEY_1 && key <= GLFW_KEY_7) {
            if (auto* worldHud = ctx->renderer->uiManager().getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay)) {
                worldHud->setActiveSlot(key - GLFW_KEY_1);
                return;
            }
        }
    }

    if (action == GLFW_PRESS && ctx->settings && ctx->cursorCaptured) {
        const auto& f3Bind = ctx->settings->bindings[static_cast<size_t>(app::ActionId::ToggleDebugF3)];
        if (f3Bind.device == 0 && key == f3Bind.code && ctx->debugVisible) {
            *ctx->debugVisible = !(*ctx->debugVisible);
            if (ctx->renderer) {
                ctx->renderer->uiManager().setDebugVisible(*ctx->debugVisible);
            }
        }
    }

    if (key == GLFW_KEY_ESCAPE && action == GLFW_PRESS) {
        const bool settingsOpen = ctx->renderer && ctx->renderer->uiManager().isSettingsMenuVisible();
        if (settingsOpen) {
            returnToPauseFromSettings(ctx);
            return;
        }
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

    if (action == GLFW_PRESS && ctx->settings) {
        const auto& breakBind = ctx->settings->bindings[static_cast<size_t>(app::ActionId::BreakBlock)];
        const auto& placeBind = ctx->settings->bindings[static_cast<size_t>(app::ActionId::PlaceBlock)];
        if (breakBind.device == 1 && button == breakBind.code) ctx->breakRequested = true;
        if (placeBind.device == 1 && button == placeBind.code) ctx->placeRequested = true;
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
    const float sens = ctx->settings ? ctx->settings->mouseSensitivity : ctx->camera->sensitivity;
    ctx->camera->targetYaw += static_cast<float>(dx) * sens;
    ctx->camera->targetPitch = std::clamp(ctx->camera->targetPitch + static_cast<float>(dy) * sens, -89.0f, 89.0f);
}

void scrollCallback(GLFWwindow* window, double xoffset, double yoffset) {
    auto* ctx = static_cast<AppContext*>(glfwGetWindowUserPointer(window));
    if (!ctx || !ctx->renderer) return;

    if (ctx->cursorCaptured) {
        const int delta = (yoffset > 0.0) ? -1 : ((yoffset < 0.0) ? 1 : 0);
        if (delta != 0) {
            if (auto* worldHud = ctx->renderer->uiManager().getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay)) {
                worldHud->setActiveSlot(worldHud->activeSlot() + delta);
            }
        }
        return;
    }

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

        app::GameSettings settings{};

        world::World world(6);
        std::cout << "[WorldGen] Dumping biome map (512x512) to biome_map.ppm..." << std::endl;
        world::gen::dumpBiomeMapPPM(world, -256, -256, 512, 512, "biome_map.ppm");
        std::cout << "[WorldGen] Done. Open biome_map.ppm in any image viewer." << std::endl;
        core::VulkanRenderer renderer(window, INITIAL_WIDTH, INITIAL_HEIGHT, platform::getShaderDirectory(), settings);
        renderer.uploadWorldQuads(world);

        ui::ProcessMonitor procMon;
        const std::string cpuName = platform::queryCpuName();
        const std::string gpuName = renderer.gpuName();

        app::Camera camera;
        camera.sensitivity = settings.mouseSensitivity;
        bool debugVisible = false;
        AppContext ctx{window, &renderer, &camera, &settings, &debugVisible, true, false, 0.0, 0.0, false, false};

        if (auto* pauseMenu = renderer.uiManager().getLayer<ui::PauseMenu>(ui::UiLayer::PauseMenu)) {
            pauseMenu->setOnResume([&ctx]() {
                setPauseState(&ctx, false);
            });
            pauseMenu->setOnSettings([&ctx]() {
                openSettingsFromPause(&ctx);
            });
            pauseMenu->setOnExit([window]() {
                glfwSetWindowShouldClose(window, GLFW_TRUE);
            });
        }

        if (auto* settingsMenu = renderer.uiManager().getLayer<ui::SettingsMenu>(ui::UiLayer::SettingsMenu)) {
            settingsMenu->setOnBack([&ctx]() {
                returnToPauseFromSettings(&ctx);
            });
            settingsMenu->setOnApplyGraphics([&ctx, &camera](bool msaaChanged) {
                camera.sensitivity = ctx.settings->mouseSensitivity;
                if (msaaChanged && ctx.renderer) {
                    ctx.renderer->applyMsaaSetting(ctx.settings->msaaSamples);
                }
            });
            settingsMenu->setOnApplyControls([&ctx, &camera]() {
                camera.sensitivity = ctx.settings->mouseSensitivity;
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
            const double frameStart = glfwGetTime();
            glfwPollEvents();

            const double now = glfwGetTime();
            const double rawDt = std::max(0.000001, now - lastTime);
            const float dt = static_cast<float>(std::clamp(rawDt, 0.0, 0.05));
            lastTime = now;

            renderer.uiManager().update(dt);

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
                camera.sensitivity = settings.mouseSensitivity;
                const float lookAlpha = 1.0f - std::exp(-camera.lookSmoothing * dt);
                camera.yaw += (camera.targetYaw - camera.yaw) * lookAlpha;
                camera.pitch += (camera.targetPitch - camera.pitch) * lookAlpha;

                const auto& fwd = settings.bindings[static_cast<size_t>(app::ActionId::MoveForward)];
                const auto& bwd = settings.bindings[static_cast<size_t>(app::ActionId::MoveBackward)];
                const auto& lft = settings.bindings[static_cast<size_t>(app::ActionId::MoveLeft)];
                const auto& rgt = settings.bindings[static_cast<size_t>(app::ActionId::MoveRight)];
                const auto& jmp = settings.bindings[static_cast<size_t>(app::ActionId::Jump)];
                const auto& spr = settings.bindings[static_cast<size_t>(app::ActionId::Sprint)];

                glm::vec3 moveDir(0.0f);
                const glm::vec3 flatForward = glm::normalize(glm::vec3(camera.forward().x, 0.0f, camera.forward().z));
                const glm::vec3 flatRight = glm::normalize(glm::cross(flatForward, glm::vec3(0.0f, 1.0f, 0.0f)));
                if (isBindingPressed(window, fwd)) moveDir += flatForward;
                if (isBindingPressed(window, bwd)) moveDir -= flatForward;
                if (isBindingPressed(window, rgt)) moveDir += flatRight;
                if (isBindingPressed(window, lft)) moveDir -= flatRight;
                if (glm::length(moveDir) > 0.0001f) {
                    moveDir = glm::normalize(moveDir);
                }
                const float moveSpeed = camera.maxSpeed * (isBindingPressed(window, spr) ? 1.8f : 1.0f);
                camera.pos += moveDir * moveSpeed * dt;
                if (isBindingPressed(window, jmp)) camera.pos.y += moveSpeed * dt;
                if (glfwGetKey(window, GLFW_KEY_LEFT_CONTROL) == GLFW_PRESS) camera.pos.y -= moveSpeed * dt;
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
                    int px = hit.bx + hit.nx;
                    int py = hit.by + hit.ny;
                    int pz = hit.bz + hit.nz;
                    glm::ivec3 camVoxel(
                        static_cast<int>(std::floor(camera.pos.x)),
                        static_cast<int>(std::floor(camera.pos.y)),
                        static_cast<int>(std::floor(camera.pos.z)));
                    if (glm::ivec3(px, py, pz) != camVoxel) {
                        world::BlockType selected = world::BlockType::Stone;
                        if (auto* worldHud = renderer.uiManager().getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay)) {
                            selected = worldHud->currentBlock();
                        }
                        world.setBlock(px, py, pz, selected);
                    }
                }
            }

            glm::vec4 highlight(0.0f);
            if (hit.hit)
                highlight = glm::vec4(static_cast<float>(hit.bx), static_cast<float>(hit.by), static_cast<float>(hit.bz), 1.0f);

            const VkExtent2D ext = renderer.swapchainExtent();
            const float aspect = (ext.width > 0 && ext.height > 0) ? static_cast<float>(ext.width) / static_cast<float>(ext.height) : static_cast<float>(INITIAL_WIDTH) / static_cast<float>(INITIAL_HEIGHT);
            const glm::mat4 view = glm::lookAt(camera.pos, camera.pos + camera.forward(), glm::vec3(0.0f, 1.0f, 0.0f));
            glm::mat4 proj = glm::perspective(glm::radians(settings.fovDegrees), aspect, 0.1f, 500.0f);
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

            if (settings.fpsLimit > 0) {
                const double targetFrameSec = 1.0 / static_cast<double>(settings.fpsLimit);
                const double elapsed = glfwGetTime() - frameStart;
                if (elapsed < targetFrameSec) {
                    const double rem = targetFrameSec - elapsed;
                    std::this_thread::sleep_for(std::chrono::duration<double>(rem));
                }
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
