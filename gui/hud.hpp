#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>
#include <vector>

namespace gui {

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

class DebugHud {
public:
    DebugHud(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkQueue graphicsQueue,
        uint32_t graphicsQueueFamily,
        VkRenderPass renderPass,
        const std::string& shaderDir
    );
    ~DebugHud();

    DebugHud(const DebugHud&) = delete;
    DebugHud& operator=(const DebugHud&) = delete;

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent);
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex);
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics);

private:
    struct GlyphBitmap {
        uint8_t rows[8]{};
    };

    struct HudPushConstants {
        float rectMinNdc[2];
        float rectMaxNdc[2];
        float bgColor[4];
    };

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
    VkSampleCountFlagBits msaaSamples_ = VK_SAMPLE_COUNT_1_BIT;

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
