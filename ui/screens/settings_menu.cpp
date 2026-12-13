#include "ui/screens/settings_menu.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace ui {

namespace {

std::vector<char> readBinaryFile(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open settings menu shader file: " + path);
    }
    const size_t fileSize = static_cast<size_t>(file.tellg());
    std::vector<char> buffer(fileSize);
    file.seekg(0);
    file.read(buffer.data(), static_cast<std::streamsize>(fileSize));
    return buffer;
}

uint32_t packColor(VkFormat format, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
            return (static_cast<uint32_t>(a) << 24) |
                   (static_cast<uint32_t>(b) << 16) |
                   (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(r);
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_SRGB:
        default:
            return (static_cast<uint32_t>(a) << 24) |
                   (static_cast<uint32_t>(r) << 16) |
                   (static_cast<uint32_t>(g) << 8) |
                   static_cast<uint32_t>(b);
    }
}

}

SettingsMenu::SettingsMenu(
    VkPhysicalDevice physicalDevice,
    VkDevice device,
    VkRenderPass renderPass,
    const std::string& shaderDir,
    app::GameSettings& settings
)
    : physicalDevice_(physicalDevice),
      device_(device),
      renderPass_(renderPass),
      shaderDir_(shaderDir),
      settings_(settings) {
    widgets::Button gfxTab;
    gfxTab.text = "Графика";
    widgets::Button ctrlTab;
    ctrlTab.text = "Управление";
    tabButtons_.push_back(gfxTab);
    tabButtons_.push_back(ctrlTab);

    backButton_.text = "Назад";

    initCategories();
    rebuildRows();
    initPipelines();
}

SettingsMenu::~SettingsMenu() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();
    destroyStagingBuffer();
    destroyPipelines();
}

void SettingsMenu::initCategories() {
    categories_.clear();
    categories_.push_back(CategoryState{TabId::Graphics, "Изображение и FPS", true});
    categories_.push_back(CategoryState{TabId::Graphics, "Качество и камера", true});
    categories_.push_back(CategoryState{TabId::Controls, "Движение WASD", true});
    categories_.push_back(CategoryState{TabId::Controls, "ЛКМ / ПКМ и действия", true});
    categories_.push_back(CategoryState{TabId::Controls, "Особые действия", true});
}

void SettingsMenu::rebuildRows() {
    rows_.clear();

    if (activeTab_ == TabId::Graphics) {
        {
            RowItem h;
            h.kind = RowKind::CategoryHeader;
            h.groupIndex = 0;
            h.label = categories_[0].title;
            rows_.push_back(h);

            if (categories_[0].expanded) {
                RowItem fps;
                fps.kind = RowKind::FpsLimitCycle;
                fps.label = "Лимит FPS";
                rows_.push_back(fps);

                RowItem br;
                br.kind = RowKind::BrightnessSlider;
                br.label = "Яркость";
                rows_.push_back(br);
            }
        }
        {
            RowItem h;
            h.kind = RowKind::CategoryHeader;
            h.groupIndex = 1;
            h.label = categories_[1].title;
            rows_.push_back(h);

            if (categories_[1].expanded) {
                RowItem msaa;
                msaa.kind = RowKind::MsaaCycle;
                msaa.label = "Сглаживание MSAA";
                rows_.push_back(msaa);

                RowItem fov;
                fov.kind = RowKind::FovSlider;
                fov.label = "Угол обзора FOV";
                rows_.push_back(fov);
            }
        }
    } else if (activeTab_ == TabId::Controls) {
        {
            RowItem h;
            h.kind = RowKind::CategoryHeader;
            h.groupIndex = 2;
            h.label = categories_[2].title;
            rows_.push_back(h);

            if (categories_[2].expanded) {
                const app::ActionId moveActions[] = {
                    app::ActionId::MoveForward,
                    app::ActionId::MoveBackward,
                    app::ActionId::MoveLeft,
                    app::ActionId::MoveRight,
                    app::ActionId::Jump,
                    app::ActionId::Sprint,
                };
                for (app::ActionId act : moveActions) {
                    RowItem r;
                    r.kind = RowKind::KeyRebind;
                    r.action = act;
                    r.label = app::actionLabel(act);
                    rows_.push_back(r);
                }
            }
        }
        {
            RowItem h;
            h.kind = RowKind::CategoryHeader;
            h.groupIndex = 3;
            h.label = categories_[3].title;
            rows_.push_back(h);

            if (categories_[3].expanded) {
                const app::ActionId actionList[] = {
                    app::ActionId::BreakBlock,
                    app::ActionId::PlaceBlock,
                };
                for (app::ActionId act : actionList) {
                    RowItem r;
                    r.kind = RowKind::KeyRebind;
                    r.action = act;
                    r.label = app::actionLabel(act);
                    rows_.push_back(r);
                }
            }
        }
        {
            RowItem h;
            h.kind = RowKind::CategoryHeader;
            h.groupIndex = 4;
            h.label = categories_[4].title;
            rows_.push_back(h);

            if (categories_[4].expanded) {
                RowItem sens;
                sens.kind = RowKind::SensitivitySlider;
                sens.label = "Чувствительность";
                rows_.push_back(sens);

                RowItem f3;
                f3.kind = RowKind::KeyRebind;
                f3.action = app::ActionId::ToggleDebugF3;
                f3.label = app::actionLabel(app::ActionId::ToggleDebugF3);
                rows_.push_back(f3);
            }
        }
    }

    layoutWidgets();
    dirty_ = true;
}

void SettingsMenu::setVisible(bool visible) {
    if (visible_ != visible) {
        visible_ = visible;
        listeningAction_.reset();
        if (!visible_) {
            backButton_.hovered = false;
            backButton_.pressed = false;
            for (auto& t : tabButtons_) {
                t.hovered = false;
                t.pressed = false;
            }
            for (auto& r : rows_) {
                r.hovered = false;
                r.pressed = false;
                r.dragging = false;
            }
        }
        dirty_ = true;
    }
}

void SettingsMenu::layoutWidgets() {
    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    if (fw <= 0.0f || fh <= 0.0f) return;

    const float outerPad = std::clamp(20.0f * uiScale_, 12.0f, 32.0f);
    panelBounds_.w = std::clamp(fw * 0.92f, 420.0f, fw - outerPad * 1.5f);
    panelBounds_.h = std::clamp(fh * 0.92f, 360.0f, fh - outerPad * 1.5f);
    panelBounds_.x = (fw - panelBounds_.w) * 0.5f;
    panelBounds_.y = (fh - panelBounds_.h) * 0.5f;

    const float pad = std::clamp(24.0f * uiScale_, 14.0f, 36.0f);
    const float tabH = std::clamp(44.0f * uiScale_, 34.0f, 54.0f);
    const float tabGap = std::clamp(12.0f * uiScale_, 8.0f, 18.0f);
    const float tabW = std::clamp(230.0f * uiScale_, 150.0f, (panelBounds_.w - pad * 3.0f) * 0.32f);

    for (size_t i = 0; i < tabButtons_.size(); ++i) {
        tabButtons_[i].bounds.x = panelBounds_.x + pad + static_cast<float>(i) * (tabW + tabGap);
        tabButtons_[i].bounds.y = panelBounds_.y + pad;
        tabButtons_[i].bounds.w = tabW;
        tabButtons_[i].bounds.h = tabH;
    }

    const float backW = std::clamp(160.0f * uiScale_, 110.0f, 220.0f);
    backButton_.bounds.x = panelBounds_.x + panelBounds_.w - pad - backW;
    backButton_.bounds.y = panelBounds_.y + pad;
    backButton_.bounds.w = backW;
    backButton_.bounds.h = tabH;

    const float listTop = panelBounds_.y + pad + tabH + std::clamp(18.0f * uiScale_, 12.0f, 26.0f);
    const float listBottom = panelBounds_.y + panelBounds_.h - pad;
    contentBounds_.x = panelBounds_.x + pad;
    contentBounds_.y = listTop;
    contentBounds_.w = panelBounds_.w - pad * 2.0f;
    contentBounds_.h = std::max(40.0f, listBottom - listTop);

    const float rowH = std::clamp(42.0f * uiScale_, 32.0f, 52.0f);
    const float rowGap = std::clamp(8.0f * uiScale_, 5.0f, 12.0f);
    const float valW = std::clamp(260.0f * uiScale_, 150.0f, contentBounds_.w * 0.42f);

    float totalH = 0.0f;
    for (size_t i = 0; i < rows_.size(); ++i) {
        const float h = (rows_[i].kind == RowKind::CategoryHeader) ? (rowH * 0.92f) : rowH;
        totalH += h;
        if (i + 1 < rows_.size()) totalH += rowGap;
    }

    maxScrollY_ = std::max(0.0f, totalH - contentBounds_.h);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScrollY_);

    float curY = contentBounds_.y - scrollY_;
    for (auto& r : rows_) {
        const float h = (r.kind == RowKind::CategoryHeader) ? (rowH * 0.92f) : rowH;
        r.bounds.x = contentBounds_.x;
        r.bounds.y = curY;
        r.bounds.w = contentBounds_.w;
        r.bounds.h = h;

        r.valueBounds.x = contentBounds_.x + contentBounds_.w - valW - std::clamp(10.0f * uiScale_, 6.0f, 16.0f);
        r.valueBounds.y = curY + std::clamp(6.0f * uiScale_, 4.0f, 10.0f);
        r.valueBounds.w = valW;
        r.valueBounds.h = std::max(18.0f, h - std::clamp(12.0f * uiScale_, 8.0f, 20.0f));

        curY += h + rowGap;
    }
}

void SettingsMenu::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    layoutWidgets();
    dirty_ = true;
}

void SettingsMenu::cycleFpsLimit() {
    static constexpr int presets[] = {0, 30, 60, 120, 144, 240};
    constexpr size_t count = sizeof(presets) / sizeof(presets[0]);
    size_t idx = 0;
    for (size_t i = 0; i < count; ++i) {
        if (presets[i] == settings_.fpsLimit) {
            idx = (i + 1) % count;
            break;
        }
    }
    settings_.fpsLimit = presets[idx];
    if (onApplyGraphics_) onApplyGraphics_(false);
    dirty_ = true;
}

void SettingsMenu::cycleMsaa() {
    static constexpr int presets[] = {1, 2, 4};
    constexpr size_t count = sizeof(presets) / sizeof(presets[0]);
    size_t idx = 0;
    for (size_t i = 0; i < count; ++i) {
        if (presets[i] == settings_.msaaSamples) {
            idx = (i + 1) % count;
            break;
        }
    }
    const int prev = settings_.msaaSamples;
    settings_.msaaSamples = presets[idx];
    if (onApplyGraphics_) onApplyGraphics_(settings_.msaaSamples != prev);
    dirty_ = true;
}

void SettingsMenu::updateSliderFromMouse(RowItem& row, float mx) {
    if (row.valueBounds.w <= 1.0f) return;
    const float t = std::clamp((mx - row.valueBounds.x) / row.valueBounds.w, 0.0f, 1.0f);
    if (row.kind == RowKind::BrightnessSlider) {
        settings_.brightness = 0.50f + t * 1.30f;
        if (onApplyGraphics_) onApplyGraphics_(false);
    } else if (row.kind == RowKind::FovSlider) {
        settings_.fovDegrees = std::round(45.0f + t * 65.0f);
        if (onApplyGraphics_) onApplyGraphics_(false);
    } else if (row.kind == RowKind::SensitivitySlider) {
        settings_.mouseSensitivity = 0.02f + t * 0.28f;
        if (onApplyControls_) onApplyControls_();
    }
    dirty_ = true;
}

std::string SettingsMenu::rowValueText(const RowItem& row) const {
    char buf[64]{};
    switch (row.kind) {
        case RowKind::CategoryHeader: {
            if (row.groupIndex >= 0 && row.groupIndex < static_cast<int>(categories_.size())) {
                return categories_[static_cast<size_t>(row.groupIndex)].expanded ? "[-]" : "[+]";
            }
            return "";
        }
        case RowKind::FpsLimitCycle:
            if (settings_.fpsLimit <= 0) return "БЕЗ ЛИМИТА";
            return std::to_string(settings_.fpsLimit) + " FPS";
        case RowKind::MsaaCycle:
            if (settings_.msaaSamples <= 1) return "ВЫКЛ";
            return "MSAA X" + std::to_string(settings_.msaaSamples);
        case RowKind::BrightnessSlider:
            std::snprintf(buf, sizeof(buf), "%.0f%%", settings_.brightness * 100.0f);
            return std::string(buf);
        case RowKind::FovSlider:
            std::snprintf(buf, sizeof(buf), "%.0f°", settings_.fovDegrees);
            return std::string(buf);
        case RowKind::SensitivitySlider:
            std::snprintf(buf, sizeof(buf), "%.2f", settings_.mouseSensitivity);
            return std::string(buf);
        case RowKind::KeyRebind:
            if (listeningAction_.has_value() && *listeningAction_ == row.action) {
                return "< НАЖМИТЕ КЛАВИШУ >";
            }
            return app::bindingLabel(settings_.bindings[static_cast<size_t>(row.action)]);
    }
    return "";
}

bool SettingsMenu::onKeyDown(int key, int) {
    if (!visible_) return false;
    if (listeningAction_.has_value()) {
        if (key == GLFW_KEY_ESCAPE) {
            listeningAction_.reset();
            dirty_ = true;
            return true;
        }
        if (key != GLFW_KEY_UNKNOWN) {
            settings_.bindings[static_cast<size_t>(*listeningAction_)] = app::KeyBinding{0, key};
            listeningAction_.reset();
            if (onApplyControls_) onApplyControls_();
            dirty_ = true;
        }
        return true;
    }
    if (key == GLFW_KEY_ESCAPE) {
        if (onBack_) onBack_();
        return true;
    }
    return true;
}

bool SettingsMenu::onMouseMove(float mx, float my) {
    if (!visible_) return false;
    bool changed = false;

    for (auto& t : tabButtons_) {
        const bool prev = t.hovered;
        t.onMouseMove(mx, my);
        if (t.hovered != prev) changed = true;
    }

    {
        const bool prev = backButton_.hovered;
        backButton_.onMouseMove(mx, my);
        if (backButton_.hovered != prev) changed = true;
    }

    for (auto& r : rows_) {
        if (r.dragging) {
            updateSliderFromMouse(r, mx);
            changed = true;
        }
        const bool prevH = r.hovered;
        r.hovered = contentBounds_.contains(mx, my) && r.bounds.contains(mx, my);
        if (r.hovered != prevH) changed = true;
    }

    if (changed) dirty_ = true;
    return panelBounds_.contains(mx, my);
}

bool SettingsMenu::onMouseDown(float mx, float my, int button) {
    if (!visible_) return false;

    if (listeningAction_.has_value() && button >= 0) {
        settings_.bindings[static_cast<size_t>(*listeningAction_)] = app::KeyBinding{1, button};
        listeningAction_.reset();
        if (onApplyControls_) onApplyControls_();
        dirty_ = true;
        return true;
    }

    if (button != 0) return panelBounds_.contains(mx, my);

    for (auto& t : tabButtons_) {
        if (t.onMouseDown(mx, my, button)) {
            dirty_ = true;
            return true;
        }
    }

    if (backButton_.onMouseDown(mx, my, button)) {
        dirty_ = true;
        return true;
    }

    if (contentBounds_.contains(mx, my)) {
        for (auto& r : rows_) {
            if (!r.bounds.contains(mx, my)) continue;
            r.pressed = true;
            if (r.kind == RowKind::BrightnessSlider || r.kind == RowKind::FovSlider || r.kind == RowKind::SensitivitySlider) {
                r.dragging = true;
                updateSliderFromMouse(r, mx);
            }
            dirty_ = true;
            return true;
        }
    }

    return panelBounds_.contains(mx, my);
}

bool SettingsMenu::onMouseUp(float mx, float my, int button) {
    if (!visible_ || button != 0) return false;

    for (size_t i = 0; i < tabButtons_.size(); ++i) {
        auto& t = tabButtons_[i];
        const bool hadP = t.pressed;
        const bool clicked = t.onMouseUp(mx, my, button);
        if (hadP || clicked) dirty_ = true;
        if (clicked) {
            const TabId nextTab = (i == 0) ? TabId::Graphics : TabId::Controls;
            if (activeTab_ != nextTab) {
                activeTab_ = nextTab;
                scrollY_ = 0.0f;
                listeningAction_.reset();
                rebuildRows();
            }
            return true;
        }
    }

    {
        const bool hadP = backButton_.pressed;
        const bool clicked = backButton_.onMouseUp(mx, my, button);
        if (hadP || clicked) dirty_ = true;
        if (clicked) {
            if (onBack_) onBack_();
            return true;
        }
    }

    for (auto& r : rows_) {
        const bool wasPressed = r.pressed;
        const bool wasDragging = r.dragging;
        r.pressed = false;
        r.dragging = false;

        if (wasDragging) {
            updateSliderFromMouse(r, mx);
            dirty_ = true;
            return true;
        }

        if (wasPressed && contentBounds_.contains(mx, my) && r.bounds.contains(mx, my)) {
            if (r.kind == RowKind::CategoryHeader && r.groupIndex >= 0 && r.groupIndex < static_cast<int>(categories_.size())) {
                auto& cat = categories_[static_cast<size_t>(r.groupIndex)];
                cat.expanded = !cat.expanded;
                rebuildRows();
                return true;
            }
            if (r.kind == RowKind::FpsLimitCycle) {
                cycleFpsLimit();
                return true;
            }
            if (r.kind == RowKind::MsaaCycle) {
                cycleMsaa();
                return true;
            }
            if (r.kind == RowKind::KeyRebind) {
                listeningAction_ = r.action;
                dirty_ = true;
                return true;
            }
        }
    }

    return panelBounds_.contains(mx, my);
}

bool SettingsMenu::onScroll(float mx, float my, float, float yOffset) {
    if (!visible_ || !contentBounds_.contains(mx, my)) return false;
    const float step = 36.0f * uiScale_;
    const float prev = scrollY_;
    scrollY_ = std::clamp(scrollY_ - yOffset * step, 0.0f, maxScrollY_);
    if (scrollY_ != prev) {
        layoutWidgets();
        dirty_ = true;
    }
    return true;
}

uint32_t SettingsMenu::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable memory type for settings menu");
}

VkShaderModule SettingsMenu::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &info, nullptr, &mod) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu shader module");
    }
    return mod;
}

void SettingsMenu::initPipelines() {
    VkDescriptorSetLayoutCreateInfo emptyLayoutInfo{};
    emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    if (vkCreateDescriptorSetLayout(device_, &emptyLayoutInfo, nullptr, &bgDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu bg descriptor set layout");
    }

    VkPushConstantRange bgPush{};
    bgPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bgPush.offset = 0;
    bgPush.size = sizeof(RectPushConstants);

    VkPipelineLayoutCreateInfo bgLayoutInfo{};
    bgLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    bgLayoutInfo.setLayoutCount = 1;
    bgLayoutInfo.pSetLayouts = &bgDescLayout_;
    bgLayoutInfo.pushConstantRangeCount = 1;
    bgLayoutInfo.pPushConstantRanges = &bgPush;

    if (vkCreatePipelineLayout(device_, &bgLayoutInfo, nullptr, &bgPipelineLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu bg pipeline layout");
    }

    VkDescriptorSetLayoutBinding samplerBinding{};
    samplerBinding.binding = 0;
    samplerBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    samplerBinding.descriptorCount = 1;
    samplerBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo textLayoutInfo{};
    textLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    textLayoutInfo.bindingCount = 1;
    textLayoutInfo.pBindings = &samplerBinding;

    if (vkCreateDescriptorSetLayout(device_, &textLayoutInfo, nullptr, &textDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu text descriptor set layout");
    }

    VkPushConstantRange textPush{};
    textPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    textPush.offset = 0;
    textPush.size = sizeof(TextPushConstants);

    VkPipelineLayoutCreateInfo textPipeLayoutInfo{};
    textPipeLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    textPipeLayoutInfo.setLayoutCount = 1;
    textPipeLayoutInfo.pSetLayouts = &textDescLayout_;
    textPipeLayoutInfo.pushConstantRangeCount = 1;
    textPipeLayoutInfo.pPushConstantRanges = &textPush;

    if (vkCreatePipelineLayout(device_, &textPipeLayoutInfo, nullptr, &textPipelineLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu text pipeline layout");
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;

    if (vkCreateDescriptorPool(device_, &poolInfo, nullptr, &descPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &textDescLayout_;

    if (vkAllocateDescriptorSets(device_, &allocInfo, &textDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate settings menu descriptor set");
    }

    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_NEAREST;
    samplerInfo.minFilter = VK_FILTER_NEAREST;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;

    if (vkCreateSampler(device_, &samplerInfo, nullptr, &textSampler_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu sampler");
    }

    auto bgVertCode = readBinaryFile(shaderDir_ + "/hud_bg.vert.spv");
    auto bgFragCode = readBinaryFile(shaderDir_ + "/hud_bg.frag.spv");
    auto textVertCode = readBinaryFile(shaderDir_ + "/hud_text.vert.spv");
    auto textFragCode = readBinaryFile(shaderDir_ + "/hud_text.frag.spv");

    VkShaderModule bgVert = createShaderModule(bgVertCode);
    VkShaderModule bgFrag = createShaderModule(bgFragCode);
    VkShaderModule textVert = createShaderModule(textVertCode);
    VkShaderModule textFrag = createShaderModule(textFragCode);

    VkPipelineVertexInputStateCreateInfo emptyVertexInput{};
    emptyVertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    std::array<VkDynamicState, 2> dynStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{};
    dynState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynState.dynamicStateCount = static_cast<uint32_t>(dynStates.size());
    dynState.pDynamicStates = dynStates.data();

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisample{};
    multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendAttachment.blendEnable = VK_TRUE;
    blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
    blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo colorBlend{};
    colorBlend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    VkPipelineShaderStageCreateInfo bgStages[2]{};
    bgStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    bgStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    bgStages[0].module = bgVert;
    bgStages[0].pName = "main";
    bgStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    bgStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    bgStages[1].module = bgFrag;
    bgStages[1].pName = "main";

    VkGraphicsPipelineCreateInfo bgPipeInfo{};
    bgPipeInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    bgPipeInfo.stageCount = 2;
    bgPipeInfo.pStages = bgStages;
    bgPipeInfo.pVertexInputState = &emptyVertexInput;
    bgPipeInfo.pInputAssemblyState = &inputAssembly;
    bgPipeInfo.pViewportState = &viewportState;
    bgPipeInfo.pRasterizationState = &rasterizer;
    bgPipeInfo.pMultisampleState = &multisample;
    bgPipeInfo.pDepthStencilState = &depthStencil;
    bgPipeInfo.pColorBlendState = &colorBlend;
    bgPipeInfo.pDynamicState = &dynState;
    bgPipeInfo.layout = bgPipelineLayout_;
    bgPipeInfo.renderPass = renderPass_;
    bgPipeInfo.subpass = 0;

    VkResult r1 = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &bgPipeInfo, nullptr, &bgPipeline_);

    VkPipelineShaderStageCreateInfo textStages[2]{};
    textStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    textStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    textStages[0].module = textVert;
    textStages[0].pName = "main";
    textStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    textStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    textStages[1].module = textFrag;
    textStages[1].pName = "main";

    VkGraphicsPipelineCreateInfo textPipeInfo = bgPipeInfo;
    textPipeInfo.pStages = textStages;
    textPipeInfo.layout = textPipelineLayout_;

    VkResult r2 = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &textPipeInfo, nullptr, &textPipeline_);

    vkDestroyShaderModule(device_, textFrag, nullptr);
    vkDestroyShaderModule(device_, textVert, nullptr);
    vkDestroyShaderModule(device_, bgFrag, nullptr);
    vkDestroyShaderModule(device_, bgVert, nullptr);

    if (r1 != VK_SUCCESS || r2 != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu graphics pipelines");
    }
}

void SettingsMenu::destroyPipelines() {
    if (textPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, textPipeline_, nullptr);
        textPipeline_ = VK_NULL_HANDLE;
    }
    if (bgPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, bgPipeline_, nullptr);
        bgPipeline_ = VK_NULL_HANDLE;
    }
    if (textPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, textPipelineLayout_, nullptr);
        textPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (bgPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, bgPipelineLayout_, nullptr);
        bgPipelineLayout_ = VK_NULL_HANDLE;
    }
    if (textSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, textSampler_, nullptr);
        textSampler_ = VK_NULL_HANDLE;
    }
    if (descPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, descPool_, nullptr);
        descPool_ = VK_NULL_HANDLE;
    }
    if (textDescLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, textDescLayout_, nullptr);
        textDescLayout_ = VK_NULL_HANDLE;
    }
    if (bgDescLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, bgDescLayout_, nullptr);
        bgDescLayout_ = VK_NULL_HANDLE;
    }
}

void SettingsMenu::ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex) {
    if (stagingBuffer_[frameIndex] != VK_NULL_HANDLE && stagingSize_[frameIndex] >= requiredSize) {
        return;
    }

    if (stagingMapped_[frameIndex] != nullptr && stagingMemory_[frameIndex] != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, stagingMemory_[frameIndex]);
        stagingMapped_[frameIndex] = nullptr;
    }
    if (stagingBuffer_[frameIndex] != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, stagingBuffer_[frameIndex], nullptr);
        stagingBuffer_[frameIndex] = VK_NULL_HANDLE;
    }
    if (stagingMemory_[frameIndex] != VK_NULL_HANDLE) {
        vkFreeMemory(device_, stagingMemory_[frameIndex], nullptr);
        stagingMemory_[frameIndex] = VK_NULL_HANDLE;
    }

    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = requiredSize;
    bufInfo.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device_, &bufInfo, nullptr, &stagingBuffer_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu staging buffer");
    }

    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(device_, stagingBuffer_[frameIndex], &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(
        memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
    );

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &stagingMemory_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate settings menu staging memory");
    }

    vkBindBufferMemory(device_, stagingBuffer_[frameIndex], stagingMemory_[frameIndex], 0);
    if (vkMapMemory(device_, stagingMemory_[frameIndex], 0, memReq.size, 0, &stagingMapped_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map settings menu staging memory");
    }
    stagingSize_[frameIndex] = memReq.size;
}

void SettingsMenu::destroyStagingBuffer() {
    for (int i = 0; i < 2; ++i) {
        if (stagingMapped_[i] != nullptr && stagingMemory_[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(device_, stagingMemory_[i]);
            stagingMapped_[i] = nullptr;
        }
        if (stagingBuffer_[i] != VK_NULL_HANDLE) {
            vkDestroyBuffer(device_, stagingBuffer_[i], nullptr);
            stagingBuffer_[i] = VK_NULL_HANDLE;
        }
        if (stagingMemory_[i] != VK_NULL_HANDLE) {
            vkFreeMemory(device_, stagingMemory_[i], nullptr);
            stagingMemory_[i] = VK_NULL_HANDLE;
        }
        stagingSize_[i] = 0;
    }
}

void SettingsMenu::ensureTextImage(uint32_t w, uint32_t h) {
    if (textImage_ != VK_NULL_HANDLE && textWidth_ == w && textHeight_ == h) {
        return;
    }
    if (textImage_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.extent.width = w;
    imgInfo.extent.height = h;
    imgInfo.extent.depth = 1;
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.format = swapchainFormat_;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &imgInfo, nullptr, &textImage_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu text image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, textImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &textMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate settings menu text memory");
    }

    vkBindImageMemory(device_, textImage_, textMemory_, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = textImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = swapchainFormat_;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(device_, &viewInfo, nullptr, &textView_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create settings menu text ImageView");
    }

    VkDescriptorImageInfo descImg{};
    descImg.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descImg.imageView = textView_;
    descImg.sampler = textSampler_;

    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = textDescSet_;
    write.dstBinding = 0;
    write.dstArrayElement = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &descImg;

    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);

    textWidth_ = w;
    textHeight_ = h;
    textLayoutReady_ = false;
}

void SettingsMenu::destroyTextImage() {
    if (textView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, textView_, nullptr);
        textView_ = VK_NULL_HANDLE;
    }
    if (textImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, textImage_, nullptr);
        textImage_ = VK_NULL_HANDLE;
    }
    if (textMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, textMemory_, nullptr);
        textMemory_ = VK_NULL_HANDLE;
    }
    textWidth_ = 0;
    textHeight_ = 0;
    textLayoutReady_ = false;
}

std::vector<uint32_t> SettingsMenu::decodeUtf8(const std::string& text) {
    std::vector<uint32_t> cps;
    size_t i = 0;
    while (i < text.size()) {
        const unsigned char c0 = static_cast<unsigned char>(text[i]);
        if (c0 < 0x80) {
            cps.push_back(c0);
            i += 1;
        } else if ((c0 & 0xE0) == 0xC0 && i + 1 < text.size()) {
            const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
            cps.push_back(((c0 & 0x1Fu) << 6) | (c1 & 0x3Fu));
            i += 2;
        } else if ((c0 & 0xF0) == 0xE0 && i + 2 < text.size()) {
            const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
            const unsigned char c2 = static_cast<unsigned char>(text[i + 2]);
            cps.push_back(((c0 & 0x0Fu) << 12) | ((c1 & 0x3Fu) << 6) | (c2 & 0x3Fu));
            i += 3;
        } else {
            cps.push_back(U'?');
            i += 1;
        }
    }
    return cps;
}

SettingsMenu::GlyphBitmap SettingsMenu::glyphForCodepoint(uint32_t cp) {
    if (cp >= U'a' && cp <= U'z') cp = cp - U'a' + U'A';
    if (cp >= U'а' && cp <= U'я') cp = cp - U'а' + U'А';
    if (cp == U'ё') cp = U'Ё';

    switch (cp) {
        case U'А': return {{0x18, 0x3C, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x00}};
        case U'Б': return {{0x7E, 0x60, 0x60, 0x7C, 0x66, 0x66, 0x7C, 0x00}};
        case U'В': return {{0x7C, 0x66, 0x66, 0x7C, 0x66, 0x66, 0x7C, 0x00}};
        case U'Г': return {{0x7E, 0x66, 0x60, 0x60, 0x60, 0x60, 0x60, 0x00}};
        case U'Д': return {{0x1E, 0x36, 0x36, 0x36, 0x7F, 0x63, 0x63, 0x00}};
        case U'Е':
        case U'Ё': return {{0x7E, 0x60, 0x60, 0x78, 0x60, 0x60, 0x7E, 0x00}};
        case U'Ж': return {{0x66, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00}};
        case U'З': return {{0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C, 0x00}};
        case U'И': return {{0x66, 0x66, 0x6E, 0x7A, 0x72, 0x66, 0x66, 0x00}};
        case U'Й': return {{0x3C, 0x00, 0x66, 0x6E, 0x7A, 0x72, 0x66, 0x00}};
        case U'К': return {{0x66, 0x6C, 0x78, 0x70, 0x78, 0x6C, 0x66, 0x00}};
        case U'Л': return {{0x3E, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x00}};
        case U'М': return {{0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x63, 0x00}};
        case U'Н': return {{0x66, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00}};
        case U'О': return {{0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00}};
        case U'П': return {{0x7E, 0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x00}};
        case U'Р': return {{0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60, 0x60, 0x00}};
        case U'С': return {{0x3C, 0x66, 0x60, 0x60, 0x60, 0x66, 0x3C, 0x00}};
        case U'Т': return {{0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}};
        case U'У': return {{0x66, 0x66, 0x66, 0x3E, 0x06, 0x66, 0x3C, 0x00}};
        case U'Ф': return {{0x18, 0x7E, 0xDB, 0xDB, 0x7E, 0x18, 0x18, 0x00}};
        case U'Х': return {{0x66, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0x66, 0x00}};
        case U'Ц': return {{0x66, 0x66, 0x66, 0x66, 0x66, 0x7E, 0x03, 0x00}};
        case U'Ч': return {{0x66, 0x66, 0x66, 0x3E, 0x06, 0x06, 0x06, 0x00}};
        case U'Ш': return {{0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x7F, 0x00}};
        case U'Щ': return {{0x66, 0x66, 0x66, 0x66, 0x66, 0x7F, 0x03, 0x00}};
        case U'Ъ': return {{0x70, 0x30, 0x30, 0x3C, 0x36, 0x36, 0x3C, 0x00}};
        case U'Ы': return {{0x66, 0x66, 0x66, 0x7A, 0x6E, 0x6E, 0x7A, 0x00}};
        case U'Ь': return {{0x60, 0x60, 0x60, 0x7C, 0x66, 0x66, 0x7C, 0x00}};
        case U'Э': return {{0x3C, 0x66, 0x06, 0x1E, 0x06, 0x66, 0x3C, 0x00}};
        case U'Ю': return {{0x66, 0x6E, 0x7A, 0x7E, 0x7A, 0x6E, 0x66, 0x00}};
        case U'Я': return {{0x3E, 0x66, 0x66, 0x3E, 0x1A, 0x36, 0x66, 0x00}};
        case U'0': return {{0x3C, 0x66, 0x6E, 0x7A, 0x76, 0x66, 0x3C, 0x00}};
        case U'1': return {{0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00}};
        case U'2': return {{0x3C, 0x66, 0x06, 0x1C, 0x30, 0x60, 0x7E, 0x00}};
        case U'3': return {{0x7E, 0x0C, 0x18, 0x1C, 0x06, 0x66, 0x3C, 0x00}};
        case U'4': return {{0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C, 0x00}};
        case U'5': return {{0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C, 0x00}};
        case U'6': return {{0x3C, 0x60, 0x7C, 0x66, 0x66, 0x66, 0x3C, 0x00}};
        case U'7': return {{0x7E, 0x06, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x00}};
        case U'8': return {{0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00}};
        case U'9': return {{0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00}};
        case U'/': return {{0x06, 0x0C, 0x18, 0x30, 0x60, 0x00, 0x00, 0x00}};
        case U'-': return {{0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00}};
        case U'+': return {{0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00}};
        case U'.': return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00}};
        case U'%': return {{0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00, 0x00}};
        case U'[': return {{0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00}};
        case U']': return {{0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00}};
        case U'<': return {{0x0C, 0x18, 0x30, 0x60, 0x30, 0x18, 0x0C, 0x00}};
        case U'>': return {{0x30, 0x18, 0x0C, 0x06, 0x0C, 0x18, 0x30, 0x00}};
        case U' ':
        default: return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};
    }
}

void SettingsMenu::drawChar(
    std::vector<uint32_t>& pixels,
    uint32_t imgW,
    uint32_t imgH,
    int x,
    int y,
    int scale,
    uint32_t cp,
    uint32_t fgColor
) {
    const GlyphBitmap glyph = glyphForCodepoint(cp);
    for (int row = 0; row < 8; ++row) {
        for (int col = 0; col < 8; ++col) {
            if (((glyph.rows[row] >> (7 - col)) & 1u) != 0) {
                const int x0 = std::max(0, x + col * scale);
                const int y0 = std::max(0, y + row * scale);
                const int x1 = std::min(static_cast<int>(imgW), x + (col + 1) * scale);
                const int y1 = std::min(static_cast<int>(imgH), y + (row + 1) * scale);
                for (int py = y0; py < y1; ++py) {
                    const size_t rowOffset = static_cast<size_t>(py) * imgW;
                    for (int px = x0; px < x1; ++px) {
                        pixels[rowOffset + static_cast<size_t>(px)] = fgColor;
                    }
                }
            }
        }
    }
}

void SettingsMenu::drawString(
    std::vector<uint32_t>& pixels,
    uint32_t imgW,
    uint32_t imgH,
    int x,
    int y,
    int scale,
    const std::string& text,
    uint32_t fgColor
) {
    const std::vector<uint32_t> cps = decodeUtf8(text);
    int cursorX = x;
    for (uint32_t cp : cps) {
        drawChar(pixels, imgW, imgH, cursorX, y, scale, cp, fgColor);
        cursorX += 8 * scale;
    }
}

int SettingsMenu::measureStringWidth(const std::string& text, int scale) {
    return static_cast<int>(decodeUtf8(text).size()) * 8 * scale;
}

void SettingsMenu::updateTexture(VkCommandBuffer cmd, const DebugMetrics&, uint32_t frameIndex) {
    if (!visible_ || extent_.width == 0 || extent_.height == 0 || !dirty_) {
        return;
    }

    layoutWidgets();

    const uint32_t uw = extent_.width;
    const uint32_t uh = extent_.height;
    ensureTextImage(uw, uh);

    const VkDeviceSize regionPixels = static_cast<VkDeviceSize>(uw) * static_cast<VkDeviceSize>(uh);
    const VkDeviceSize regionBytes = regionPixels * sizeof(uint32_t);
    ensureStagingBuffer(regionBytes, frameIndex);

    const uint32_t transparentCol = packColor(swapchainFormat_, 0, 0, 0, 0);
    std::vector<uint32_t> pixels(static_cast<size_t>(regionPixels), transparentCol);

    const int scale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const uint32_t textCol = packColor(swapchainFormat_, 245, 248, 252, 255);
    const uint32_t mutedCol = packColor(swapchainFormat_, 170, 185, 205, 255);
    const uint32_t accentCol = packColor(swapchainFormat_, 120, 200, 255, 255);

    for (size_t i = 0; i < tabButtons_.size(); ++i) {
        const auto& t = tabButtons_[i];
        const bool isActive = (i == 0 && activeTab_ == TabId::Graphics) || (i == 1 && activeTab_ == TabId::Controls);
        const int tw = measureStringWidth(t.text, scale);
        const int th = 8 * scale;
        const int tx = static_cast<int>(std::round(t.bounds.x + (t.bounds.w - static_cast<float>(tw)) * 0.5f));
        const int ty = static_cast<int>(std::round(t.bounds.y + (t.bounds.h - static_cast<float>(th)) * 0.5f));
        drawString(pixels, uw, uh, tx, ty, scale, t.text, isActive ? accentCol : textCol);
    }

    {
        const int tw = measureStringWidth(backButton_.text, scale);
        const int th = 8 * scale;
        const int tx = static_cast<int>(std::round(backButton_.bounds.x + (backButton_.bounds.w - static_cast<float>(tw)) * 0.5f));
        const int ty = static_cast<int>(std::round(backButton_.bounds.y + (backButton_.bounds.h - static_cast<float>(th)) * 0.5f));
        drawString(pixels, uw, uh, tx, ty, scale, backButton_.text, textCol);
    }

    for (const auto& r : rows_) {
        if (r.bounds.y + r.bounds.h < contentBounds_.y || r.bounds.y > contentBounds_.y + contentBounds_.h) {
            continue;
        }
        const int th = 8 * scale;
        const int ty = static_cast<int>(std::round(r.bounds.y + (r.bounds.h - static_cast<float>(th)) * 0.5f));
        const int lx = static_cast<int>(std::round(r.bounds.x + 12.0f * uiScale_));

        if (r.kind == RowKind::CategoryHeader) {
            drawString(pixels, uw, uh, lx, ty, scale, r.label, accentCol);
            const std::string tag = rowValueText(r);
            const int rw = measureStringWidth(tag, scale);
            const int rx = static_cast<int>(std::round(r.bounds.x + r.bounds.w - static_cast<float>(rw) - 12.0f * uiScale_));
            drawString(pixels, uw, uh, rx, ty, scale, tag, accentCol);
        } else {
            drawString(pixels, uw, uh, lx, ty, scale, r.label, textCol);
            const std::string val = rowValueText(r);
            const int vw = measureStringWidth(val, scale);
            const int vx = static_cast<int>(std::round(r.valueBounds.x + (r.valueBounds.w - static_cast<float>(vw)) * 0.5f));
            const uint32_t vc = (listeningAction_.has_value() && r.kind == RowKind::KeyRebind && *listeningAction_ == r.action)
                ? accentCol
                : mutedCol;
            drawString(pixels, uw, uh, vx, ty, scale, val, vc);
        }
    }

    std::memcpy(stagingMapped_[frameIndex], pixels.data(), static_cast<size_t>(regionBytes));

    VkImageMemoryBarrier toDst{};
    toDst.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toDst.oldLayout = textLayoutReady_ ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = textImage_;
    toDst.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toDst.subresourceRange.baseMipLevel = 0;
    toDst.subresourceRange.levelCount = 1;
    toDst.subresourceRange.baseArrayLayer = 0;
    toDst.subresourceRange.layerCount = 1;
    toDst.srcAccessMask = textLayoutReady_ ? VK_ACCESS_SHADER_READ_BIT : 0;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toDst
    );

    VkBufferImageCopy copyRegion{};
    copyRegion.bufferOffset = 0;
    copyRegion.bufferRowLength = uw;
    copyRegion.bufferImageHeight = uh;
    copyRegion.imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    copyRegion.imageSubresource.mipLevel = 0;
    copyRegion.imageSubresource.baseArrayLayer = 0;
    copyRegion.imageSubresource.layerCount = 1;
    copyRegion.imageOffset = {0, 0, 0};
    copyRegion.imageExtent = {uw, uh, 1};

    vkCmdCopyBufferToImage(
        cmd,
        stagingBuffer_[frameIndex],
        textImage_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1,
        &copyRegion
    );

    VkImageMemoryBarrier toShader{};
    toShader.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    toShader.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toShader.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toShader.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toShader.image = textImage_;
    toShader.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    toShader.subresourceRange.baseMipLevel = 0;
    toShader.subresourceRange.levelCount = 1;
    toShader.subresourceRange.baseArrayLayer = 0;
    toShader.subresourceRange.layerCount = 1;
    toShader.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toShader.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(
        cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toShader
    );

    textLayoutReady_ = true;
    dirty_ = false;
}

void SettingsMenu::renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics&) {
    if (!visible_ || extent_.width == 0 || extent_.height == 0) {
        return;
    }

    layoutWidgets();

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);

    auto toNdcRect = [&](const widgets::Rect& r) {
        std::array<float, 4> ndc{};
        ndc[0] = (r.x / fw) * 2.0f - 1.0f;
        ndc[1] = (r.y / fh) * 2.0f - 1.0f;
        ndc[2] = ((r.x + r.w) / fw) * 2.0f - 1.0f;
        ndc[3] = ((r.y + r.h) / fh) * 2.0f - 1.0f;
        return ndc;
    };

    auto drawRect = [&](const widgets::Rect& r, float cr, float cg, float cb, float ca) {
        const auto n = toNdcRect(r);
        RectPushConstants pc{};
        pc.rectMinNdc[0] = n[0];
        pc.rectMinNdc[1] = n[1];
        pc.rectMaxNdc[0] = n[2];
        pc.rectMaxNdc[1] = n[3];
        pc.bgColor[0] = cr;
        pc.bgColor[1] = cg;
        pc.bgColor[2] = cb;
        pc.bgColor[3] = ca;
        vkCmdPushConstants(cmd, bgPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bgPipeline_);

    drawRect(panelBounds_, 0.05f, 0.06f, 0.09f, 0.86f);

    for (size_t i = 0; i < tabButtons_.size(); ++i) {
        const auto& t = tabButtons_[i];
        const bool isActive = (i == 0 && activeTab_ == TabId::Graphics) || (i == 1 && activeTab_ == TabId::Controls);
        if (isActive) drawRect(t.bounds, 0.16f, 0.28f, 0.42f, 0.92f);
        else if (t.hovered) drawRect(t.bounds, 0.18f, 0.20f, 0.26f, 0.88f);
        else drawRect(t.bounds, 0.11f, 0.13f, 0.17f, 0.85f);
    }

    {
        widgets::Color c = backButton_.normalColor;
        if (backButton_.pressed) c = backButton_.pressedColor;
        else if (backButton_.hovered) c = backButton_.hoverColor;
        drawRect(backButton_.bounds, c.r, c.g, c.b, c.a);
    }

    for (const auto& r : rows_) {
        if (r.bounds.y + r.bounds.h < contentBounds_.y || r.bounds.y > contentBounds_.y + contentBounds_.h) {
            continue;
        }
        if (r.kind == RowKind::CategoryHeader) {
            drawRect(r.bounds, r.hovered ? 0.17f : 0.13f, r.hovered ? 0.21f : 0.16f, r.hovered ? 0.28f : 0.22f, 0.90f);
        } else {
            drawRect(r.bounds, r.hovered ? 0.14f : 0.09f, r.hovered ? 0.16f : 0.11f, r.hovered ? 0.21f : 0.15f, 0.80f);
            drawRect(r.valueBounds, 0.06f, 0.07f, 0.10f, 0.90f);

            float frac = -1.0f;
            if (r.kind == RowKind::BrightnessSlider) {
                frac = std::clamp((settings_.brightness - 0.50f) / 1.30f, 0.0f, 1.0f);
            } else if (r.kind == RowKind::FovSlider) {
                frac = std::clamp((settings_.fovDegrees - 45.0f) / 65.0f, 0.0f, 1.0f);
            } else if (r.kind == RowKind::SensitivitySlider) {
                frac = std::clamp((settings_.mouseSensitivity - 0.02f) / 0.28f, 0.0f, 1.0f);
            }

            if (frac >= 0.0f) {
                widgets::Rect fill = r.valueBounds;
                fill.w = r.valueBounds.w * frac;
                drawRect(fill, 0.22f, 0.45f, 0.68f, 0.75f);
            }
        }
    }

    if (textLayoutReady_) {
        TextPushConstants tpc{};
        tpc.rectMinNdc[0] = -1.0f;
        tpc.rectMinNdc[1] = -1.0f;
        tpc.rectMaxNdc[0] = 1.0f;
        tpc.rectMaxNdc[1] = 1.0f;

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipelineLayout_, 0, 1, &textDescSet_, 0, nullptr);
        vkCmdPushConstants(cmd, textPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(tpc), &tpc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
}

}
