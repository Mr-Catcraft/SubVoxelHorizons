#pragma once

#include "ui/ui_layer.hpp"
#include <vulkan/vulkan.h>
#include <memory>
#include <vector>

namespace ui {

class UIManager {
public:
    UIManager() = default;
    ~UIManager() = default;

    UIManager(const UIManager&) = delete;
    UIManager& operator=(const UIManager&) = delete;

    void addLayer(std::unique_ptr<IUiLayer> layer);
    void clear();

    void setDebugVisible(bool visible);
    bool isDebugVisible() const;

    void setPauseMenuVisible(bool visible);
    bool isPauseMenuVisible() const;

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent);
    void updateTextures(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex);
    void render(VkCommandBuffer cmd, const DebugMetrics& metrics);

private:
    std::vector<std::unique_ptr<IUiLayer>> layers_;

    void sortLayers();
    IUiLayer* findLayer(UiLayer target) const;
};

}
