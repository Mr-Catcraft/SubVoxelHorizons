#pragma once

#include "ui/ui_layer.hpp"
#include "ui/ui_renderer.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>

namespace world { class Inventory; }

namespace ui {

class WorldHud final : public IUiLayer {
public:
    explicit WorldHud(UiRenderer& uiRenderer);
    ~WorldHud() override;

    WorldHud(const WorldHud&) = delete;
    WorldHud& operator=(const WorldHud&) = delete;

    UiLayer layer() const override { return UiLayer::WorldOverlay; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override;
    void update(float dt) override;

    void setInventory(const world::Inventory* inventory) { inventory_ = inventory; }
    void setCrosshairVisible(bool visible) { showCrosshair_ = visible; }

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

private:
    bool visible_ = true;
    bool dirty_ = true;
    bool showCrosshair_ = true;
    float globalTime_ = 0.0f;
    float uiScale_ = 1.0f;

    VkDevice device_ = VK_NULL_HANDLE;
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

    float cachedTexX_ = 0.0f;
    float cachedTexY_ = 0.0f;
    float cachedTexW_ = 0.0f;
    float cachedTexH_ = 0.0f;

    const world::Inventory* inventory_ = nullptr;
    uint64_t lastInventoryRevision_ = ~uint64_t(0);

    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
};

}
