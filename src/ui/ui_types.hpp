#pragma once

#include <cstdint>
#include <string>

namespace ui {

enum class UiLayer : int {
    WorldOverlay = 0,
    DebugF3 = 10,
    PauseMenu = 20,
    SettingsMenu = 25,
    Modal = 30
};

struct DebugMetrics {
    bool visible = false;
    double fps = 0.0;
    double frameMs = 0.0;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string gpuName;
    std::string cpuName;
    double processCpuPercent = 0.0;
    uint64_t processRamMb = 0;
    uint64_t processVramMb = 0;
    float camX = 0.0f;
    float camY = 0.0f;
    float camZ = 0.0f;

    uint32_t visibleChunks = 0;
    uint32_t totalChunks = 0;
    uint32_t renderedQuads = 0;
    uint32_t totalWorldQuads = 0;
    uint32_t renderedTriangles = 0;
    uint32_t renderedVertices = 0;
    uint32_t drawCalls = 0;
    std::string stageName = "IDLE";
    std::string currentBiome = "Unknown";
};

}
