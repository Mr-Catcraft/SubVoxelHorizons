#pragma once

#include "app/game_settings.hpp"
#include "ui/ui_layer.hpp"
#include "ui/ui_renderer.hpp"
#include "ui/widgets/button.hpp"
#include "ui/widgets/widget.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace ui {

class SettingsMenu final : public IUiLayer {
public:
    SettingsMenu(UiRenderer& uiRenderer, app::GameSettings& settings);
    ~SettingsMenu() override;

    SettingsMenu(const SettingsMenu&) = delete;
    SettingsMenu& operator=(const SettingsMenu&) = delete;

    UiLayer layer() const override { return UiLayer::SettingsMenu; }
    bool isVisible() const override { return visible_; }
    void setVisible(bool visible) override;
    void update(float dt) override;
    bool wantsFrame() const override { return visible_ || currentAlpha_ > 0.02f; }

    void setOnBack(std::function<void()> cb) { onBack_ = std::move(cb); }
    void setOnApplyGraphics(std::function<void(bool msaaChanged)> cb) { onApplyGraphics_ = std::move(cb); }
    void setOnApplyControls(std::function<void()> cb) { onApplyControls_ = std::move(cb); }

    void onSwapchainRecreated(VkFormat format, VkExtent2D extent) override;
    void updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) override;
    void renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) override;

    bool onKeyDown(int key, int mods) override;
    bool onMouseMove(float mx, float my) override;
    bool onMouseDown(float mx, float my, int button) override;
    bool onMouseUp(float mx, float my, int button) override;
    bool onScroll(float mx, float my, float xOffset, float yOffset) override;

private:
    enum class TabId { Graphics = 0, Controls = 1 };

    enum class RowKind {
        CategoryHeader,
        FpsLimitCycle,
        MsaaCycle,
        FarChunksToggle,
        BrightnessSlider,
        FovSlider,
        SensitivitySlider,
        KeyRebind
    };

    struct RowItem {
        RowKind kind = RowKind::CategoryHeader;
        std::string label;
        widgets::Rect bounds{};
        widgets::Rect valueBounds{};
        bool hovered = false;
        bool pressed = false;
        bool dragging = false;
        int groupIndex = -1;
        app::ActionId action = app::ActionId::MoveForward;
        bool interactive = true;
    };

    struct RowAnim {
        float hoverT = 0.0f;
        float pressT = 0.0f;
        float focusT = 0.0f;
        float valueT = 0.0f;
    };

    struct CategoryState {
        TabId tab = TabId::Graphics;
        std::string title;
        bool expanded = true;
    };

    bool visible_ = false;
    bool dirty_ = true;
    float currentAlpha_ = 0.0f;

    VkDevice device_ = VK_NULL_HANDLE;
    UiRenderer& uiRenderer_;
    app::GameSettings& settings_;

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

    TabId activeTab_ = TabId::Graphics;
    std::vector<widgets::Button> tabButtons_;
    widgets::Button backButton_;
    widgets::Rect panelBounds_{};
    widgets::Rect contentBounds_{};

    std::vector<CategoryState> categories_;
    std::vector<RowItem> rows_;
    std::vector<RowAnim> rowAnims_;
    float scrollY_ = 0.0f;
    float maxScrollY_ = 0.0f;

    std::vector<float> tabHoverAnim_;
    float backHoverAnim_ = 0.0f;

    int focusedRow_ = -1;

    std::optional<app::ActionId> listeningAction_;
    float globalTime_ = 0.0f;
    float rebindStartTime_ = 0.0f;
    int lastRebindTickSec_ = -1;

    std::function<void()> onBack_;
    std::function<void(bool msaaChanged)> onApplyGraphics_;
    std::function<void()> onApplyControls_;

    void initCategories();
    void rebuildRows();
    void layoutWidgets();
    void updateSliderFromMouse(RowItem& row, float mx);
    void cycleFpsLimit();
    void cycleMsaa();
    std::string rowValueText(const RowItem& row) const;

    void moveFocus(int dir);
    void scrollToFocused();
    void activateFocused();
    void adjustFocusedSlider(int dir);

    void ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex);
    void destroyStagingBuffer();
    void ensureTextImage(uint32_t w, uint32_t h);
    void destroyTextImage();
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
};

}
