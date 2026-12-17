#pragma once

#include "ui/ui_layer.hpp"
#include "ui/ui_renderer.hpp"
#include "ui/widgets/button.hpp"
#include "ui/widgets/widget.hpp"

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <functional>
#include <string>

namespace ui {

class PauseMenu final : public IUiLayer {
public:
    PauseMenu(UiRenderer& uiRenderer);
    ~PauseMenu() override;

    PauseMenu(const PauseMenu&) = delete;
    PauseMenu& operator=(const PauseMenu&) = delete;

    UiLayer layer() const override { return UiLayer::PauseMenu; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override;
    void update(float dt) override;
    bool wantsFrame() const override { return visible_ || currentAlpha_ > 0.02f; }

    void setOnResume(std::function<void()> cb) { onResume_ = std::move(cb); }
    void setOnSettings(std::function<void()> cb) { onSettings_ = std::move(cb); }
    void setOnExit(std::function<void()> cb) { onExit_ = std::move(cb); }

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

    bool onKeyDown(int key, int mods) override;
    bool onMouseMove(float mx, float my) override;
    bool onMouseDown(float mx, float my, int button) override;
    bool onMouseUp(float mx, float my, int button) override;

private:
    bool visible_ = false;
    bool dirty_ = true;
    float currentAlpha_ = 0.0f;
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

    std::array<widgets::Button, 3> buttons_;
    std::array<float, 3> buttonHoverAnim_{0.0f, 0.0f, 0.0f};
    std::array<float, 3> buttonPressAnim_{0.0f, 0.0f, 0.0f};
    widgets::Rect panelBounds_{};

    int focusedButton_ = 0;

    std::function<void()> onResume_;
    std::function<void()> onSettings_;
    std::function<void()> onExit_;

    void layoutWidgets();
    void moveFocus(int dir);
    void activateFocused();

    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
};

}
