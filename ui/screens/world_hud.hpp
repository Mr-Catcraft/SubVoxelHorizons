#pragma once

#include "ui/ui_layer.hpp"
#include "ui/ui_renderer.hpp"
#include "world/voxel_format.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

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

    void setActiveSlot(int slot);
    int activeSlot() const { return activeSlot_; }
    world::BlockType currentBlock() const;

    static int slotCount();
    static std::string slotLabel(int index);
    static widgets::Color slotColor(int index);
    static world::BlockType slotBlock(int index);

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

private:
    bool visible_ = true;
    bool dirty_ = true;
    int activeSlot_ = 0;
    float globalTime_ = 0.0f;

    VkDevice device_ = VK_NULL_HANDLE;
    UiRenderer& uiRenderer_;

    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D extent_{};
    float uiScale_ = 1.0f;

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

    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
};

}
