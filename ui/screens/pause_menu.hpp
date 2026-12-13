#pragma once

#include "ui/ui_layer.hpp"

namespace ui {

class PauseMenu final : public IUiLayer {
public:
    PauseMenu() = default;
    ~PauseMenu() override = default;

    UiLayer layer() const override { return UiLayer::PauseMenu; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override { visible_ = visible; }

    void onSwapchainRecreated(VkFormat, VkExtent2D) override {}
    void updateTexture(VkCommandBuffer, const DebugMetrics&, uint32_t) override {}
    void renderInRenderPass(VkCommandBuffer, const DebugMetrics&) override {}

private:
    bool visible_ = false;
};

}
