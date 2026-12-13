#include "ui/ui_manager.hpp"
#include <algorithm>

namespace ui {

void UIManager::addLayer(std::unique_ptr<IUiLayer> layer) {
    if (!layer) return;
    layers_.push_back(std::move(layer));
    sortLayers();
}

void UIManager::clear() {
    layers_.clear();
}

void UIManager::sortLayers() {
    std::stable_sort(layers_.begin(), layers_.end(),
        [](const std::unique_ptr<IUiLayer>& a, const std::unique_ptr<IUiLayer>& b) {
            return static_cast<int>(a->layer()) < static_cast<int>(b->layer());
        });
}

IUiLayer* UIManager::findLayer(UiLayer target) const {
    for (const auto& l : layers_) {
        if (l && l->layer() == target) {
            return l.get();
        }
    }
    return nullptr;
}

void UIManager::setDebugVisible(bool visible) {
    if (auto* l = findLayer(UiLayer::DebugF3)) {
        l->setVisible(visible);
    }
}

bool UIManager::isDebugVisible() const {
    if (const auto* l = findLayer(UiLayer::DebugF3)) {
        return l->isVisible();
    }
    return false;
}

void UIManager::setPauseMenuVisible(bool visible) {
    if (auto* l = findLayer(UiLayer::PauseMenu)) {
        l->setVisible(visible);
    }
}

bool UIManager::isPauseMenuVisible() const {
    if (const auto* l = findLayer(UiLayer::PauseMenu)) {
        return l->isVisible();
    }
    return false;
}

void UIManager::setSettingsMenuVisible(bool visible) {
    if (auto* l = findLayer(UiLayer::SettingsMenu)) {
        l->setVisible(visible);
    }
}

bool UIManager::isSettingsMenuVisible() const {
    if (const auto* l = findLayer(UiLayer::SettingsMenu)) {
        return l->isVisible();
    }
    return false;
}

void UIManager::update(float dt) {
    for (const auto& l : layers_) {
        if (l) l->update(dt);
    }
}

void UIManager::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    for (const auto& l : layers_) {
        if (l) l->onSwapchainRecreated(format, extent);
    }
}

void UIManager::updateTextures(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) {
    for (const auto& l : layers_) {
        if (l && l->wantsFrame()) {
            l->updateTexture(cmd, metrics, frameIndex);
        }
    }
}

void UIManager::render(VkCommandBuffer cmd, const DebugMetrics& metrics) {
    for (const auto& l : layers_) {
        if (l && l->wantsFrame()) {
            l->renderInRenderPass(cmd, metrics);
        }
    }
}

bool UIManager::onKeyDown(int key, int mods) {
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (*it && (*it)->isVisible() && (*it)->onKeyDown(key, mods)) {
            return true;
        }
    }
    return false;
}

bool UIManager::onMouseMove(float mx, float my) {
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (*it && (*it)->isVisible() && (*it)->onMouseMove(mx, my)) {
            return true;
        }
    }
    return false;
}

bool UIManager::onMouseDown(float mx, float my, int button) {
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (*it && (*it)->isVisible() && (*it)->onMouseDown(mx, my, button)) {
            return true;
        }
    }
    return false;
}

bool UIManager::onMouseUp(float mx, float my, int button) {
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (*it && (*it)->isVisible() && (*it)->onMouseUp(mx, my, button)) {
            return true;
        }
    }
    return false;
}

bool UIManager::onScroll(float mx, float my, float xOffset, float yOffset) {
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        if (*it && (*it)->isVisible() && (*it)->onScroll(mx, my, xOffset, yOffset)) {
            return true;
        }
    }
    return false;
}

}
