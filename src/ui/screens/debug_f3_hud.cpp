#include "ui/screens/debug_f3_hud.hpp"
#include "ui/font_renderer.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace ui {

namespace {

uint64_t now100ns() {
#ifdef _WIN32
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
#else
    return 0;
#endif
}

uint64_t processTime100ns() {
#ifdef _WIN32
    FILETIME createTime{}, exitTime{}, kernelTime{}, userTime{};
    if (!GetProcessTimes(GetCurrentProcess(), &createTime, &exitTime, &kernelTime, &userTime)) {
        return 0;
    }
    ULARGE_INTEGER k{};
    k.LowPart = kernelTime.dwLowDateTime;
    k.HighPart = kernelTime.dwHighDateTime;
    ULARGE_INTEGER u{};
    u.LowPart = userTime.dwLowDateTime;
    u.HighPart = userTime.dwHighDateTime;
    return k.QuadPart + u.QuadPart;
#else
    return 0;
#endif
}

uint64_t queryProcessRamMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<uint64_t>(pmc.WorkingSetSize / (1024ULL * 1024ULL));
    }
#endif
    return 0;
}

uint64_t queryProcessVramMb() {
#ifdef _WIN32
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return 0;
    }
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter1) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter1->GetDesc1(&desc))) {
            continue;
        }
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            continue;
        }
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        if (SUCCEEDED(adapter1.As(&adapter3))) {
            DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo))) {
                return static_cast<uint64_t>(memInfo.CurrentUsage / (1024ULL * 1024ULL));
            }
        }
    }
#endif
    return 0;
}

uint32_t packColor(VkFormat format, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
            return (static_cast<uint32_t>(a) << 24) |
                   (static_cast<uint32_t>(b) << 16) |
                   (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(r);
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
        default:
            return (static_cast<uint32_t>(a) << 24) |
                   (static_cast<uint32_t>(r) << 16) |
                   (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(b);
    }
}

std::string buildMetricsSignature(const DebugMetrics& m) {
    std::ostringstream oss;
    oss << m.visible << "|"
        << static_cast<int>(std::llround(m.fps)) << "|"
        << std::fixed << std::setprecision(1) << m.frameMs;
    if (m.visible) {
        oss << "|" << m.width << "x" << m.height
            << "|" << m.gpuName << "|" << m.cpuName
            << "|" << std::setprecision(1) << m.processCpuPercent
            << "|" << m.processRamMb << "|" << m.processVramMb
            << "|" << std::setprecision(1) << m.camX << "," << m.camY << "," << m.camZ
            << "|" << m.visibleChunks << "/" << m.totalChunks
            << "|" << m.renderedQuads << "/" << m.totalWorldQuads
            << "|" << m.renderedTriangles << "|" << m.drawCalls
            << "|" << m.renderedVertices
            << "|" << m.stageName
            << "|" << m.currentBiome;
    }
    return oss.str();
}

std::vector<std::string> buildHudLines(const DebugMetrics& metrics) {
    std::vector<std::string> lines;
    {
        std::ostringstream oss;
        oss << "FPS: " << static_cast<int>(std::llround(metrics.fps))
            << " (" << std::fixed << std::setprecision(1) << metrics.frameMs << " MS)";
        lines.push_back(oss.str());
    }

    if (metrics.visible) {
        lines.push_back("RES: " + std::to_string(metrics.width) + "X" + std::to_string(metrics.height));
        lines.push_back("BIOME: " + metrics.currentBiome);
        lines.push_back("STAGE: " + metrics.stageName);
        lines.push_back("CHUNKS: " + std::to_string(metrics.visibleChunks) + "/" + std::to_string(metrics.totalChunks));
        lines.push_back("QUADS: " + std::to_string(metrics.renderedQuads) + "/" + std::to_string(metrics.totalWorldQuads));
        lines.push_back("TRIS: " + std::to_string(metrics.renderedTriangles) + " | VERTS: " + std::to_string(metrics.renderedVertices));
        lines.push_back("DRAWS: " + std::to_string(metrics.drawCalls));
        lines.push_back("GPU: " + metrics.gpuName + " (" + std::to_string(metrics.processVramMb) + " MB)");
        {
            std::ostringstream oss;
            oss << "CPU: " << metrics.cpuName << " ("
                << std::fixed << std::setprecision(1) << metrics.processCpuPercent << "%)";
            lines.push_back(oss.str());
        }
        lines.push_back("RAM: " + std::to_string(metrics.processRamMb) + " MB");
        {
            std::ostringstream oss;
            oss << "XYZ: " << std::fixed << std::setprecision(1)
                << metrics.camX << " / " << metrics.camY << " / " << metrics.camZ;
            lines.push_back(oss.str());
        }
    }

    return lines;
}

}

ProcessMonitor::ProcessMonitor() {
    const unsigned int cores = std::thread::hardware_concurrency();
    cpuCores_ = cores > 0 ? static_cast<uint32_t>(cores) : 1u;
    prevProcTime100ns_ = processTime100ns();
    prevWallTime100ns_ = now100ns();
    ramMb_ = queryProcessRamMb();
    vramMb_ = queryProcessVramMb();
    initialized_ = true;
}

ProcessMonitor::~ProcessMonitor() = default;

void ProcessMonitor::update(double dtSeconds) {
    if (!initialized_) {
        prevProcTime100ns_ = processTime100ns();
        prevWallTime100ns_ = now100ns();
        initialized_ = true;
    }

    const uint64_t curProc = processTime100ns();
    const uint64_t curWall = now100ns();

    if (curWall > prevWallTime100ns_ && curProc >= prevProcTime100ns_) {
        const double procDelta = static_cast<double>(curProc - prevProcTime100ns_);
        const double wallDelta = static_cast<double>(curWall - prevWallTime100ns_);
        const double pct = (procDelta / (wallDelta * static_cast<double>(cpuCores_))) * 100.0;
        cpuPercent_ = std::clamp(pct, 0.0, 100.0);
    } else if (dtSeconds > 0.0) {
        cpuPercent_ = std::clamp(cpuPercent_, 0.0, 100.0);
    }

    prevProcTime100ns_ = curProc;
    prevWallTime100ns_ = curWall;
    ramMb_ = queryProcessRamMb();
    vramMb_ = queryProcessVramMb();
}

double ProcessMonitor::cpuPercent() const { return cpuPercent_; }
uint64_t ProcessMonitor::ramMb() const { return ramMb_; }
uint64_t ProcessMonitor::vramMb() const { return vramMb_; }

DebugHud::DebugHud(
    VkPhysicalDevice physicalDevice,
    VkDevice device,
    VkQueue graphicsQueue,
    uint32_t graphicsQueueFamily,
    const std::string& shaderDir,
    UiRenderer& uiRenderer
)
    : physicalDevice_(physicalDevice),
      device_(device),
      graphicsQueue_(graphicsQueue),
      graphicsQueueFamily_(graphicsQueueFamily),
      shaderDir_(shaderDir),
      uiRenderer_(uiRenderer) {
    textDescSet_ = uiRenderer_.allocateTextDescriptorSet();
}

DebugHud::~DebugHud() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();
    destroyStagingBuffer();
}

void DebugHud::setVisible(bool visible) {
    if (visible && !visible_) {
        fpsHistory_.clear();
        frameMsHistory_.clear();
        cpuHistory_.clear();
        vramHistory_.clear();
        sampleAccumTime_ = 0.0f;
        ++graphRevision_;
    }
    visible_ = visible;
}

void DebugHud::update(float dt) {
    if (!visible_) return;
    sampleAccumTime_ += dt;
    if (sampleAccumTime_ >= 0.1f) {
        sampleAccumTime_ = 0.0f;
        fpsHistory_.push(static_cast<float>(lastMetrics_.fps));
        frameMsHistory_.push(static_cast<float>(lastMetrics_.frameMs));
        cpuHistory_.push(static_cast<float>(lastMetrics_.processCpuPercent));
        vramHistory_.push(static_cast<float>(lastMetrics_.processVramMb));
        ++graphRevision_;
    }
}

void DebugHud::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    cachedSignature_.clear();
}

uint32_t DebugHud::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable memory type for HUD");
}

void DebugHud::ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex) {
    if (stagingBuffer_[frameIndex] != VK_NULL_HANDLE && stagingSize_[frameIndex] >= requiredSize) {
        return;
    }

    if (stagingMapped_[frameIndex] != nullptr && stagingMemory_[frameIndex] != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, stagingMemory_[frameIndex]);
        stagingMapped_[frameIndex] = nullptr;
    }
    if (stagingBuffer_[frameIndex] != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, stagingBuffer_[frameIndex], nullptr);
        stagingBuffer_[frameIndex] = VK_NULL_HANDLE;
    }
    if (stagingMemory_[frameIndex] != VK_NULL_HANDLE) {
        vkFreeMemory(device_, stagingMemory_[frameIndex], nullptr);
        stagingMemory_[frameIndex] = VK_NULL_HANDLE;
    }

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = requiredSize;
    bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device_, &bufInfo, nullptr, &stagingBuffer_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD staging buffer");
    }

    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(device_, stagingBuffer_[frameIndex], &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(
        memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
    );

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &stagingMemory_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate HUD staging memory");
    }

    vkBindBufferMemory(device_, stagingBuffer_[frameIndex], stagingMemory_[frameIndex], 0);
    if (vkMapMemory(device_, stagingMemory_[frameIndex], 0, memReq.size, 0, &stagingMapped_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map HUD staging memory");
    }
    stagingSize_[frameIndex] = memReq.size;
}

void DebugHud::ensureTextImage(uint32_t w, uint32_t h) {
    if (textImage_ != VK_NULL_HANDLE && textWidth_ == w && textHeight_ == h) {
        return;
    }
    if (textImage_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.extent.width = w;
    imgInfo.extent.height = h;
    imgInfo.extent.depth = 1;
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.format = swapchainFormat_;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &imgInfo, nullptr, &textImage_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD text image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, textImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &textMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate HUD text memory");
    }

    vkBindImageMemory(device_, textImage_, textMemory_, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = textImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = swapchainFormat_;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(device_, &viewInfo, nullptr, &textView_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD text ImageView");
    }

    uiRenderer_.updateTextDescriptorSet(textDescSet_, textView_);

    textWidth_ = w;
    textHeight_ = h;
    textLayoutReady_ = false;
}

void DebugHud::destroyTextImage() {
    if (textView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, textView_, nullptr);
        textView_ = VK_NULL_HANDLE;
    }
    if (textImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, textImage_, nullptr);
        textImage_ = VK_NULL_HANDLE;
    }
    if (textMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, textMemory_, nullptr);
        textMemory_ = VK_NULL_HANDLE;
    }
    textWidth_ = 0;
    textHeight_ = 0;
    textLayoutReady_ = false;
}

void DebugHud::destroyStagingBuffer() {
    for (int i = 0; i < 2; ++i) {
        if (stagingMapped_[i] != nullptr && stagingMemory_[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(device_, stagingMemory_[i]);
            stagingMapped_[i] = nullptr;
        }
        if (stagingBuffer_[i] != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, stagingBuffer_[i], nullptr);
            stagingBuffer_[i] = VK_NULL_HANDLE;
        }
        if (stagingMemory_[i] != VK_NULL_HANDLE) {
            vkFreeMemory(device_, stagingMemory_[i], nullptr);
            stagingMemory_[i] = VK_NULL_HANDLE;
        }
        stagingSize_[i] = 0;
    }
}

void DebugHud::updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) {
    if (extent_.width == 0 || extent_.height == 0) {
        return;
    }

    lastMetrics_ = metrics;

    const int scale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int lineHeight = 8 * scale + std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int pad = std::max(3, static_cast<int>(std::round(6.0f * uiScale_)));

    const std::vector<std::string> lines = buildHudLines(metrics);
    cachedLines_ = lines;

    int maxLineWidth = 0;
    for (const auto& s : lines) {
        maxLineWidth = std::max(maxLineWidth, font::measureStringWidth(s, scale));
    }

    const int graphW = std::max(maxLineWidth, static_cast<int>(std::round(280.0f * uiScale_)));
    const int graphH = std::max(50, static_cast<int>(std::round(70.0f * uiScale_)));
    const int legendH = 8 * scale + 4 * scale;
    const int hudLinesH = static_cast<int>(lines.size()) * lineHeight;

    const int boxX = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxY = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxW = graphW + pad * 2;
    const int graphY = pad + hudLinesH + 2 * scale;
    const int legendY = graphY + graphH + 4 * scale;
    const int boxH = legendY + legendH + pad;

    if (boxW <= 0 || boxH <= 0 ||
        boxX >= static_cast<int>(extent_.width) ||
        boxY >= static_cast<int>(extent_.height)) {
        return;
    }

    cachedBoxX_ = boxX;
    cachedBoxY_ = boxY;
    cachedBoxW_ = boxW;
    cachedBoxH_ = boxH;

    const uint32_t uw = static_cast<uint32_t>(boxW);
    const uint32_t uh = static_cast<uint32_t>(boxH);
    ensureTextImage(uw, uh);

    const std::string sig = buildMetricsSignature(metrics) + "|r" + std::to_string(graphRevision_);
    if (sig == cachedSignature_ && cachedBoxW_ == boxW && cachedBoxH_ == boxH) {
        return;
    }

    const VkDeviceSize regionPixels = static_cast<VkDeviceSize>(uw) * static_cast<VkDeviceSize>(uh);
    const VkDeviceSize regionBytes = regionPixels * sizeof(uint32_t);
    ensureStagingBuffer(regionBytes, frameIndex);

    const uint32_t transparentCol = packColor(swapchainFormat_, 0, 0, 0, 0);
    std::vector<uint32_t> pixels(static_cast<size_t>(regionPixels), transparentCol);

    const uint32_t fgCol = packColor(swapchainFormat_, 245, 248, 252, 255);
    const uint32_t accentCol = packColor(swapchainFormat_, 120, 235, 140, 255);

    auto setPixel = [&](int x, int y, uint32_t col) {
        if (x < 0 || y < 0 || x >= static_cast<int>(uw) || y >= static_cast<int>(uh)) return;
        pixels[static_cast<size_t>(y) * uw + static_cast<size_t>(x)] = col;
    };
    auto fillRect = [&](int x, int y, int w, int h, uint32_t col) {
        const int x0 = std::max(0, x);
        const int y0 = std::max(0, y);
        const int x1 = std::min(static_cast<int>(uw), x + w);
        const int y1 = std::min(static_cast<int>(uh), y + h);
        for (int py = y0; py < y1; ++py) {
            for (int px = x0; px < x1; ++px) {
                pixels[static_cast<size_t>(py) * uw + static_cast<size_t>(px)] = col;
            }
        }
    };

    for (size_t i = 0; i < lines.size(); ++i) {
        const int ty = pad + static_cast<int>(i) * lineHeight;
        const uint32_t col = (i == 0) ? accentCol : fgCol;
        font::drawString(pixels, uw, uh, pad, ty, scale, lines[i], col);
    }

    const int gx = pad;
    const int gy = graphY;
    fillRect(gx, gy, graphW, graphH, packColor(swapchainFormat_, 8, 10, 14, 170));

    const uint32_t gridCol = packColor(swapchainFormat_, 70, 85, 105, 140);
    const int innerH = graphH - 4;
    const int baseY = gy + graphH - 2;
    for (int f = 1; f <= 3; ++f) {
        const float frac = 0.25f * static_cast<float>(f);
        const int ly = baseY - static_cast<int>(std::round(frac * static_cast<float>(innerH)));
        fillRect(gx + 1, ly, graphW - 2, 1, gridCol);
    }

    const uint32_t borderCol = packColor(swapchainFormat_, 90, 110, 140, 180);
    fillRect(gx, gy, graphW, 1, borderCol);
    fillRect(gx, gy + graphH - 1, graphW, 1, borderCol);
    fillRect(gx, gy, 1, graphH, borderCol);
    fillRect(gx + graphW - 1, gy, 1, graphH, borderCol);

    auto drawSeries = [&](const GraphHistory& hist, float maxValue, uint8_t cr, uint8_t cg, uint8_t cb) {
        if (hist.count == 0) return;
        const uint32_t col = packColor(swapchainFormat_, cr, cg, cb, 255);
        const float xMax = static_cast<float>(graphW - 3);
        const float samplesCap = static_cast<float>(GraphHistory::Capacity - 1);
        const float activeMaxX = xMax * (static_cast<float>(hist.count - 1) / samplesCap);
        const int maxPx = static_cast<int>(std::floor(activeMaxX));

        int prevY = -1;
        for (int x = 0; x <= maxPx; x += 2) {
            const float samplePos = (static_cast<float>(x) / xMax) * samplesCap;
            const size_t idx0 = std::min(static_cast<size_t>(samplePos), hist.count - 1);
            const size_t idx1 = std::min(idx0 + 1, hist.count - 1);
            const float frac = std::clamp(samplePos - static_cast<float>(idx0), 0.0f, 1.0f);
            const float v = hist.at(idx0) + (hist.at(idx1) - hist.at(idx0)) * frac;
            const float vn = std::clamp(v / maxValue, 0.0f, 1.0f);
            int y = baseY - static_cast<int>(std::round(vn * static_cast<float>(innerH)));
            y = std::clamp(y, gy + 1, gy + graphH - 2);

            if (prevY >= 0) {
                const int yMin = std::min(prevY, y);
                const int yMax = std::max(prevY, y);
                for (int yy = yMin; yy <= yMax; ++yy) {
                    setPixel(gx + 1 + x, yy, col);
                    setPixel(gx + 1 + x + 1, yy, col);
                }
            } else {
                setPixel(gx + 1 + x, y, col);
                setPixel(gx + 1 + x + 1, y, col);
            }
            prevY = y;
        }
    };

    drawSeries(cpuHistory_, 100.0f, 240, 140, 60);
    drawSeries(vramHistory_, 1024.0f, 165, 115, 240);
    drawSeries(frameMsHistory_, 33.3f, 240, 215, 80);
    drawSeries(fpsHistory_, 500.0f, 90, 230, 100);

    const int sqSize = 6 * scale;
    const int sqY = legendY + (8 * scale - sqSize) / 2;
    const struct LegendItem {
        const char* label;
        uint8_t r, g, b;
    } legend[4] = {
        {"FPS", 90, 230, 100},
        {"MS", 240, 215, 80},
        {"CPU", 240, 140, 60},
        {"VRAM", 165, 115, 240}
    };
    const uint32_t legendTextCol = packColor(swapchainFormat_, 220, 225, 235, 255);
    int curX = pad;
    for (int i = 0; i < 4; ++i) {
        const uint32_t sqCol = packColor(swapchainFormat_, legend[i].r, legend[i].g, legend[i].b, 255);
        fillRect(curX, sqY, sqSize, sqSize, sqCol);
        const int tx = curX + sqSize + 4 * scale;
        font::drawString(pixels, uw, uh, tx, legendY, scale, legend[i].label, legendTextCol);
        const int tw = font::measureStringWidth(legend[i].label, scale);
        curX = tx + tw + 14 * scale;
    }

    std::memcpy(stagingMapped_[frameIndex], pixels.data(), static_cast<size_t>(regionBytes));

    VkImageMemoryBarrier toDst{};
    toDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toDst.oldLayout = textLayoutReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = textImage_;
    toDst.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toDst.subresourceRange.baseMipLevel = 0;
    toDst.subresourceRange.levelCount = 1;
    toDst.subresourceRange.baseArrayLayer = 0;
    toDst.subresourceRange.layerCount = 1;
    toDst.srcAccessMask = textLayoutReady_ ? VK_ACCESS_SHADER_READ_BIT : 0;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toDst
    );

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset = 0;
    copyRegion.bufferRowLength = uw;
    copyRegion.bufferImageHeight = uh;
    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.mipLevel = 0;
    copyRegion.imageSubresource.baseArrayLayer = 0;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageOffset = {0, 0, 0};
    copyRegion.imageExtent = {uw, uh, 1};

    vkCmdCopyBufferToImage(
        cmd,
        stagingBuffer_[frameIndex],
        textImage_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &copyRegion
    );

    VkImageMemoryBarrier toShader{};
    toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toShader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.image = textImage_;
    toShader.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toShader.subresourceRange.baseMipLevel = 0;
    toShader.subresourceRange.levelCount = 1;
    toShader.subresourceRange.baseArrayLayer = 0;
    toShader.subresourceRange.layerCount = 1;
    toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toShader
    );

    textLayoutReady_ = true;
    cachedSignature_ = sig;
    cachedBoxW_ = boxW;
    cachedBoxH_ = boxH;
}

void DebugHud::renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) {
    if (extent_.width == 0 || extent_.height == 0) {
        return;
    }
    lastMetrics_ = metrics;

    const int scale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int lineHeight = 8 * scale + std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int pad = std::max(3, static_cast<int>(std::round(6.0f * uiScale_)));
    const std::vector<std::string> lines = cachedLines_.empty() ? buildHudLines(metrics) : cachedLines_;

    int maxLineWidth = 0;
    for (const auto& s : lines) {
        maxLineWidth = std::max(maxLineWidth, font::measureStringWidth(s, scale));
    }

    const int graphW = std::max(maxLineWidth, static_cast<int>(std::round(280.0f * uiScale_)));
    const int graphH = std::max(50, static_cast<int>(std::round(70.0f * uiScale_)));
    const int legendH = 8 * scale + 4 * scale;
    const int hudLinesH = static_cast<int>(lines.size()) * lineHeight;

    const int boxX = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxY = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxW = graphW + pad * 2;
    const int boxH = pad + hudLinesH + 2 * scale + graphH + 4 * scale + legendH + pad;

    if (boxW <= 0 || boxH <= 0 ||
        boxX >= static_cast<int>(extent_.width) ||
        boxY >= static_cast<int>(extent_.height)) {
        return;
    }

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    const float x0Ndc = (static_cast<float>(boxX) / fw) * 2.0f - 1.0f;
    const float y0Ndc = (static_cast<float>(boxY) / fh) * 2.0f - 1.0f;
    const float x1Ndc = (static_cast<float>(boxX + boxW) / fw) * 2.0f - 1.0f;
    const float y1Ndc = (static_cast<float>(boxY + boxH) / fh) * 2.0f - 1.0f;

    uiRenderer_.drawRect(
        cmd, extent_,
        widgets::Rect{static_cast<float>(boxX), static_cast<float>(boxY),
                      static_cast<float>(boxW), static_cast<float>(boxH)},
        widgets::Color{0.055f, 0.067f, 0.086f, 0.52f}
    );

    if (textLayoutReady_) {
        uiRenderer_.drawTextQuad(cmd, textDescSet_, x0Ndc, y0Ndc, x1Ndc, y1Ndc);
    }

    (void)graphicsQueue_;
    (void)graphicsQueueFamily_;
}

}
