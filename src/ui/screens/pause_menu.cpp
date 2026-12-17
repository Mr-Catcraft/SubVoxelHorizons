#include "ui/screens/pause_menu.hpp"
#include "ui/font_renderer.hpp"

#include <GLFW/glfw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace ui {

namespace {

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

PauseMenu::PauseMenu(UiRenderer& uiRenderer)
    : device_(uiRenderer.device()), uiRenderer_(uiRenderer) {
    buttons_[0].text = "Вернуться в игру";
    buttons_[1].text = "Настройки";
    buttons_[2].text = "Выйти из игры";
    textDescSet_ = uiRenderer_.allocateTextDescriptorSet();
}

PauseMenu::~PauseMenu() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();
    destroyStagingBuffer();
}

void PauseMenu::setVisible(bool visible) {
    if (visible_ != visible) {
        visible_ = visible;
        if (visible_) {
            focusedButton_ = 0;
        } else {
            for (auto& b : buttons_) {
                b.hovered = false;
                b.pressed = false;
            }
        }
        dirty_ = true;
    }
}

void PauseMenu::update(float dt) {
    if (extent_.width == 0 || extent_.height == 0) return;
    globalTime_ += dt;

    const float targetA = visible_ ? 1.0f : 0.0f;
    const float k = std::min(1.0f, 14.0f * dt);
    currentAlpha_ += (targetA - currentAlpha_) * k;
    if (std::abs(currentAlpha_ - targetA) < 0.002f) currentAlpha_ = targetA;

    for (size_t i = 0; i < buttons_.size(); ++i) {
        const bool isFocused = (focusedButton_ == static_cast<int>(i));
        const float th = (buttons_[i].hovered || isFocused) ? 1.0f : 0.0f;
        buttonHoverAnim_[i] += (th - buttonHoverAnim_[i]) * std::min(1.0f, 18.0f * dt);
        const float tp = buttons_[i].pressed ? 1.0f : 0.0f;
        buttonPressAnim_[i] += (tp - buttonPressAnim_[i]) * std::min(1.0f, 28.0f * dt);
    }
}

void PauseMenu::layoutWidgets() {
    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    if (fw <= 0.0f || fh <= 0.0f) return;

    const float btnW = std::clamp(340.0f * uiScale_, 200.0f, fw * 0.75f);
    const float btnH = std::clamp(48.0f * uiScale_, 34.0f, fh * 0.14f);
    const float gap = std::clamp(14.0f * uiScale_, 8.0f, fh * 0.04f);
    const float padX = std::clamp(28.0f * uiScale_, 16.0f, fw * 0.08f);
    const float padY = std::clamp(28.0f * uiScale_, 16.0f, fh * 0.08f);

    const float totalBtnsH = btnH * 3.0f + gap * 2.0f;
    panelBounds_.w = btnW + padX * 2.0f;
    panelBounds_.h = totalBtnsH + padY * 2.0f;
    panelBounds_.x = (fw - panelBounds_.w) * 0.5f;
    panelBounds_.y = (fh - panelBounds_.h) * 0.5f;

    const float startX = panelBounds_.x + padX;
    const float startY = panelBounds_.y + padY;

    for (size_t i = 0; i < buttons_.size(); ++i) {
        buttons_[i].bounds.x = startX;
        buttons_[i].bounds.y = startY + static_cast<float>(i) * (btnH + gap);
        buttons_[i].bounds.w = btnW;
        buttons_[i].bounds.h = btnH;
    }
}

void PauseMenu::moveFocus(int dir) {
    int n = static_cast<int>(buttons_.size());
    if (n == 0) return;
    focusedButton_ += dir;
    if (focusedButton_ < 0) focusedButton_ = n - 1;
    if (focusedButton_ >= n) focusedButton_ = 0;
    dirty_ = true;
}

void PauseMenu::activateFocused() {
    if (focusedButton_ == 0 && onResume_) onResume_();
    else if (focusedButton_ == 1 && onSettings_) onSettings_();
    else if (focusedButton_ == 2 && onExit_) onExit_();
}

bool PauseMenu::onKeyDown(int key, int) {
    if (!visible_) return false;

    if (key == GLFW_KEY_ESCAPE) {
        if (onResume_) onResume_();
        return true;
    }
    if (key == GLFW_KEY_UP || key == GLFW_KEY_W) {
        moveFocus(-1);
        return true;
    }
    if (key == GLFW_KEY_DOWN || key == GLFW_KEY_S) {
        moveFocus(1);
        return true;
    }
    if (key == GLFW_KEY_ENTER || key == GLFW_KEY_SPACE) {
        activateFocused();
        return true;
    }
    return true;
}

void PauseMenu::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    layoutWidgets();
    dirty_ = true;
}

uint32_t PauseMenu::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(uiRenderer_.physicalDevice(), &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable memory type for pause menu");
}

void PauseMenu::ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex) {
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
        throw std::runtime_error("Failed to create pause menu staging buffer");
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
        throw std::runtime_error("Failed to allocate pause menu staging memory");
    }

    vkBindBufferMemory(device_, stagingBuffer_[frameIndex], stagingMemory_[frameIndex], 0);
    if (vkMapMemory(device_, stagingMemory_[frameIndex], 0, memReq.size, 0, &stagingMapped_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map pause menu staging memory");
    }
    stagingSize_[frameIndex] = memReq.size;
}

void PauseMenu::destroyStagingBuffer() {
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

void PauseMenu::ensureTextImage(uint32_t w, uint32_t h) {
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
        throw std::runtime_error("Failed to create pause menu text image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, textImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &textMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate pause menu text memory");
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
        throw std::runtime_error("Failed to create pause menu text ImageView");
    }

    uiRenderer_.updateTextDescriptorSet(textDescSet_, textView_);

    textWidth_ = w;
    textHeight_ = h;
    textLayoutReady_ = false;
}

void PauseMenu::destroyTextImage() {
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

void PauseMenu::updateTexture(VkCommandBuffer cmd, const DebugMetrics&, uint32_t frameIndex) {
    if (extent_.width == 0 || extent_.height == 0) return;
    if (!visible_ && currentAlpha_ < 0.02f) return;
    if (!dirty_) return;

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

    for (size_t i = 0; i < buttons_.size(); ++i) {
        const auto& btn = buttons_[i];
        if (!btn.visible) continue;

        const int tw = font::measureStringWidth(btn.text, scale);
        const int th = 8 * scale;
        const int tx = static_cast<int>(std::round(btn.bounds.x + (btn.bounds.w - static_cast<float>(tw)) * 0.5f));
        const int ty = static_cast<int>(std::round(btn.bounds.y + (btn.bounds.h - static_cast<float>(th)) * 0.5f));

        const uint32_t col = (focusedButton_ == static_cast<int>(i))
            ? packColor(swapchainFormat_, 120, 200, 255, 255)
            : packColor(swapchainFormat_, 245, 248, 252, 255);

        font::drawString(pixels, uw, uh, tx, ty, scale, btn.text, col);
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

void PauseMenu::renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics&) {
    if (!visible_ && currentAlpha_ < 0.02f) return;
    if (extent_.width == 0 || extent_.height == 0) return;

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    const float pa = std::clamp(currentAlpha_, 0.0f, 1.0f);

    if (pa > 0.001f) {
        uiRenderer_.drawRect(cmd, extent_, {0, 0, fw, fh}, {0.0f, 0.0f, 0.0f, 0.55f * pa});
    }
    if (!visible_) return;

    uiRenderer_.drawRect(cmd, extent_,
        {panelBounds_.x - 1, panelBounds_.y - 1, panelBounds_.w + 2, panelBounds_.h + 2},
        {0.20f, 0.30f, 0.45f, 0.85f * pa});
    uiRenderer_.drawRect(cmd, extent_, panelBounds_, {0.06f, 0.07f, 0.10f, 0.86f * pa});

    auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
    const float focusPulse = 0.88f + 0.12f * std::sin(globalTime_ * 6.0f);

    for (size_t i = 0; i < buttons_.size(); ++i) {
        const auto& btn = buttons_[i];
        if (!btn.visible) continue;

        const float pressOff = buttonPressAnim_[i] * 3.0f * uiScale_;
        widgets::Rect br = btn.bounds;
        br.y += pressOff;

        const bool isFocused = (focusedButton_ == static_cast<int>(i));
        if (isFocused) {
            uiRenderer_.drawRect(cmd, extent_,
                {br.x - 2, br.y - 2, br.w + 4, br.h + 4},
                {0.35f, 0.65f, 0.95f, 0.95f * pa * focusPulse});
        }

        const float h = buttonHoverAnim_[i];
        const float p = buttonPressAnim_[i];
        widgets::Color c{
            lerp(lerp(btn.normalColor.r, btn.hoverColor.r, h), btn.pressedColor.r, p),
            lerp(lerp(btn.normalColor.g, btn.hoverColor.g, h), btn.pressedColor.g, p),
            lerp(lerp(btn.normalColor.b, btn.hoverColor.b, h), btn.pressedColor.b, p),
            lerp(lerp(btn.normalColor.a, btn.hoverColor.a, h), btn.pressedColor.a, p) * pa
        };
        uiRenderer_.drawRect(cmd, extent_, br, c);
    }

    if (textLayoutReady_) {
        uiRenderer_.drawTextQuad(cmd, textDescSet_, -1.0f, -1.0f, 1.0f, 1.0f);
    }
}

bool PauseMenu::onMouseMove(float mx, float my) {
    if (!visible_) return false;
    bool anyHovered = false;
    for (size_t i = 0; i < buttons_.size(); ++i) {
        auto& btn = buttons_[i];
        btn.onMouseMove(mx, my);
        if (btn.hovered) {
            anyHovered = true;
            if (focusedButton_ != static_cast<int>(i)) {
                focusedButton_ = static_cast<int>(i);
                dirty_ = true;
            }
        }
    }
    return anyHovered || panelBounds_.contains(mx, my);
}

bool PauseMenu::onMouseDown(float mx, float my, int button) {
    if (!visible_ || button != 0) return false;
    for (auto& btn : buttons_) {
        if (btn.onMouseDown(mx, my, button)) return true;
    }
    return panelBounds_.contains(mx, my);
}

bool PauseMenu::onMouseUp(float mx, float my, int button) {
    if (!visible_ || button != 0) return false;
    for (size_t i = 0; i < buttons_.size(); ++i) {
        auto& btn = buttons_[i];
        if (btn.onMouseUp(mx, my, button)) {
            if (i == 0 && onResume_) onResume_();
            else if (i == 1 && onSettings_) onSettings_();
            else if (i == 2 && onExit_) onExit_();
            return true;
        }
    }
    return panelBounds_.contains(mx, my);
}

}
