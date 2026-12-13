#pragma once

#include "ui/ui_layer.hpp"
#include "ui/widgets/button.hpp"
#include "ui/widgets/widget.hpp"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace ui {

class PauseMenu final : public IUiLayer {
public:
    PauseMenu(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkRenderPass renderPass,
        const std::string& shaderDir
    );
    ~PauseMenu() override;

    PauseMenu(const PauseMenu&) = delete;
    PauseMenu& operator=(const PauseMenu&) = delete;

    UiLayer layer() const override { return UiLayer::PauseMenu; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override;

    void setOnResume(std::function<void()> cb) { onResume_ = std::move(cb); }
    void setOnSettings(std::function<void()> cb) { onSettings_ = std::move(cb); }
    void setOnExit(std::function<void()> cb) { onExit_ = std::move(cb); }

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

    bool onMouseMove(float mx, float my) override;
    bool onMouseDown(float mx, float my, int button) override;
    bool onMouseUp(float mx, float my, int button) override;

private:
    struct GlyphBitmap {
        uint8_t rows[8]{};
    };

    struct RectPushConstants {
        float rectMinNdc[2];
        float rectMaxNdc[2];
        float bgColor[4];
    };

    struct TextPushConstants {
        float rectMinNdc[2];
        float rectMaxNdc[2];
    };

    bool visible_ = false;
    bool dirty_ = true;

    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::string shaderDir_;

    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D extent_{};
    float uiScale_ = 1.0f;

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

    std::array<widgets::Button, 3> buttons_;
    widgets::Rect panelBounds_{};

    std::function<void()> onResume_;
    std::function<void()> onSettings_;
    std::function<void()> onExit_;

    void layoutWidgets();
    void initPipelines();
    void destroyPipelines();
    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
    VkShaderModule createShaderModule(const std::vector<char>& code) const;

    static GlyphBitmap glyphForCodepoint(uint32_t cp);
    static std::vector<uint32_t> decodeUtf8(const std::string& text);
    static void drawChar(
        std::vector<uint32_t>& pixels,
        uint32_t imgW,
        uint32_t imgH,
        int x,
        int y,
        int scale,
        uint32_t cp,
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
    static int measureStringWidth(const std::string& text, int scale);
};

}
