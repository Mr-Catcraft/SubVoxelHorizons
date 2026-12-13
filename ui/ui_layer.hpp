#pragma once

#include "ui/ui_types.hpp"
#include <vulkan/vulkan.h>

namespace ui {

class IUiLayer {
public:
    virtual ~IUiLayer() = default;

    virtual UiLayer layer() const = 0;
    virtual bool isVisible() const = 0;
    virtual void setVisible(bool visible) = 0;

    virtual void onSwapchainRecreated(VkFormat format, VkExtent2D extent) = 0;
    virtual void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) = 0;
    virtual void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) = 0;
};

}
