#pragma once

#include "ui/ui_layer.hpp"
#include "ui/ui_types.hpp"
#include "ui/ui_renderer.hpp"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace ui {

class ProcessMonitor {
public:
    ProcessMonitor();
    ~ProcessMonitor();

    void update(double dtSeconds);
    double cpuPercent() const;
    uint64_t ramMb() const;
    uint64_t vramMb() const;

private:
    double cpuPercent_ = 0.0;
    uint64_t ramMb_ = 0;
    uint64_t vramMb_ = 0;
    bool initialized_ = false;
    uint64_t prevProcTime100ns_ = 0;
    uint64_t prevWallTime100ns_ = 0;
    uint32_t cpuCores_ = 1;
};

class DebugHud final : public IUiLayer {
public:
    DebugHud(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkQueue graphicsQueue,
        uint32_t graphicsQueueFamily,
        const std::string& shaderDir,
        UiRenderer& uiRenderer
    );
    ~DebugHud() override;

    DebugHud(const DebugHud&) = delete;
    DebugHud& operator=(const DebugHud&) = delete;

    UiLayer layer() const override { return UiLayer::DebugF3; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override;
    void update(float dt) override;

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

private:
    struct GraphHistory {
        static constexpr size_t Capacity = 60;
        std::array<float, Capacity> samples{};
        size_t count = 0;

        void push(float v) {
            if (count < Capacity) {
                samples[count++] = v;
            } else {
                for (size_t i = 1; i < Capacity; ++i) samples[i - 1] = samples[i];
                samples[Capacity - 1] = v;
            }
        }

        void clear() { count = 0; }
        float at(size_t i) const { return i < count ? samples[i] : 0.0f; }
    };

    bool visible_ = false;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily_ = 0;
    std::string shaderDir_;
    UiRenderer& uiRenderer_;

    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D extent_{};

    VkDescriptorSet textDescSet_ = VK_NULL_HANDLE;

    VkImage textImage_ = VK_NULL_HANDLE;
    VkDeviceMemory textMemory_ = VK_NULL_HANDLE;
    VkImageView textView_ = VK_NULL_HANDLE;
    uint32_t textWidth_ = 0;
    uint32_t textHeight_ = 0;
    bool textLayoutReady_ = false;

    VkBuffer stagingBuffer_[2]{};
    VkDeviceMemory stagingMemory_[2]{};
    void* stagingMapped_[2]{};
    VkDeviceSize stagingSize_[2]{};

    std::string cachedSignature_;
    std::vector<std::string> cachedLines_;
    int cachedBoxX_ = 0;
    int cachedBoxY_ = 0;
    int cachedBoxW_ = 0;
    int cachedBoxH_ = 0;
    float uiScale_ = 1.0f;

    GraphHistory fpsHistory_;
    GraphHistory frameMsHistory_;
    GraphHistory cpuHistory_;
    GraphHistory vramHistory_;
    float sampleAccumTime_ = 0.0f;
    uint64_t graphRevision_ = 0;
    DebugMetrics lastMetrics_{};

    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
};

}
