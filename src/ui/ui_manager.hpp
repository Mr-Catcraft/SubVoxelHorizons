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

    void setSettingsMenuVisible(bool visible);
    bool isSettingsMenuVisible() const;

    template <typename T>
    T* getLayer(UiLayer target) const {
        return dynamic_cast<T*>(findLayer(target));
    }

    void update(float dt);
    void onSwapchainRecreated(VkFormat format, VkExtent2D extent);
    void updateTextures(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex);
    void render(VkCommandBuffer cmd, const DebugMetrics& metrics);

    bool onKeyDown(int key, int mods);
    bool onMouseMove(float mx, float my);
    bool onMouseDown(float mx, float my, int button);
    bool onMouseUp(float mx, float my, int button);
    bool onScroll(float mx, float my, float xOffset, float yOffset);

private:
    std::vector<std::unique_ptr<IUiLayer>> layers_;

    void sortLayers();
    IUiLayer* findLayer(UiLayer target) const;
};

}
