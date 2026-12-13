#pragma once

#include "ui/ui_layer.hpp"
#include "ui/ui_types.hpp"

#include <vulkan/vulkan.h>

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
        VkRenderPass renderPass,
        const std::string& shaderDir
    );
    ~DebugHud() override;

    DebugHud(const DebugHud&) = delete;
    DebugHud& operator=(const DebugHud&) = delete;

    UiLayer layer() const override { return UiLayer::DebugF3; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override { visible_ = visible; }

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

private:
    struct GlyphBitmap {
        uint8_t rows[8]{};
    };

    struct HudPushConstants {
        float rectMinNdc[2];
        float rectMaxNdc[2];
        float bgColor[4];
    };

    bool visible_ = false;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily_ = 0;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::string shaderDir_;

    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D extent_{};

    VkDescriptorSetLayout bgDescLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout bgPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline bgPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout textDescLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout textPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline textPipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool descPool_ = VK_NULL_HANDLE;
    VkDescriptorSet textDescSet_ = VK_NULL_HANDLE;
    VkSampler textSampler_ = VK_NULL_HANDLE;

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
    int cachedBoxW_ = 0;
    int cachedBoxH_ = 0;
    float uiScale_ = 1.0f;

    void initPipelines();
    void destroyPipelines();
    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
    VkShaderModule createShaderModule(const std::vector<char>& code) const;

    static GlyphBitmap glyphForChar(char c);
    static void drawChar(
        std::vector<uint32_t>& pixels,
        uint32_t imgW,
        uint32_t imgH,
        int x,
        int y,
        int scale,
        char c,
        uint32_t fgColor
    );
    static void drawString(
        std::vector<uint32_t>& pixels,
        uint32_t imgW,
        uint32_t imgH,
        int x,
        int y,
        int scale,
        const std::string& text,
        uint32_t fgColor
    );
};

}
