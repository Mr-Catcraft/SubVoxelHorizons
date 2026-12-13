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

void UIManager::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    for (const auto& l : layers_) {
        if (l) l->onSwapchainRecreated(format, extent);
    }
}

void UIManager::updateTextures(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) {
    for (const auto& l : layers_) {
        if (l && l->isVisible()) {
            l->updateTexture(cmd, metrics, frameIndex);
        }
    }
}

void UIManager::render(VkCommandBuffer cmd, const DebugMetrics& metrics) {
    for (const auto& l : layers_) {
        if (l && l->isVisible()) {
            l->renderInRenderPass(cmd, metrics);
        }
    }
}

}
