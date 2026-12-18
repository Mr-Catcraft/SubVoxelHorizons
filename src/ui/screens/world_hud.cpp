#include "ui/screens/world_hud.hpp"
#include "ui/font_renderer.hpp"
#include "block/inventory.hpp"
#include "block/item.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>
#include <string>
#include <vector>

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

void drawCountOutlined(
    std::vector<uint32_t>& pixels,
    uint32_t imgW, uint32_t imgH,
    int x, int y,
    int scale,
    const std::string& text,
    uint32_t fgColor,
    uint32_t outlineColor
) {
    if (text.empty()) return;
    const int off = std::max(1, scale / 2);
    const int advance = (text.size() >= 3 ? 7 : 8) * scale;

    const int dirs[8][2] = {
        {-off, -off}, {off, -off}, {-off, off}, {off, off},
        {-off, 0},    {off, 0},    {0, -off},   {0, off}
    };

    for (int d = 0; d < 8; ++d) {
        int cursorX = x + dirs[d][0];
        const int cy = y + dirs[d][1];
        for (char ch : text) {
            font::drawChar(pixels, imgW, imgH, cursorX, cy, scale,
                           static_cast<unsigned char>(ch), outlineColor);
            cursorX += advance;
        }
    }

    int cursorX = x;
    for (char ch : text) {
        font::drawChar(pixels, imgW, imgH, cursorX, y, scale,
                       static_cast<unsigned char>(ch), fgColor);
        cursorX += advance;
    }
}

int measureCountWidth(const std::string& text, int scale) {
    if (text.empty()) return 0;
    const int advance = (text.size() >= 3 ? 7 : 8) * scale;
    return static_cast<int>(text.size() - 1) * advance + 8 * scale;
}

}

WorldHud::WorldHud(UiRenderer& uiRenderer)
    : device_(uiRenderer.device()), uiRenderer_(uiRenderer) {
    textDescSet_ = uiRenderer_.allocateTextDescriptorSet();
}

WorldHud::~WorldHud() {
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
    destroyTextImage();
    destroyStagingBuffer();
}

void WorldHud::setVisible(bool visible) {
    if (visible_ != visible) {
        visible_ = visible;
        if (visible) dirty_ = true;
    }
}

void WorldHud::update(float dt) {
    globalTime_ += dt;
    if (inventory_ && inventory_->revision() != lastInventoryRevision_) {
        lastInventoryRevision_ = inventory_->revision();
        dirty_ = true;
    }
}

void WorldHud::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    dirty_ = true;
}

uint32_t WorldHud::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(uiRenderer_.physicalDevice(), &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) return i;
    }
    throw std::runtime_error("No suitable memory type for WorldHud");
}

void WorldHud::ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex) {
    if (stagingBuffer_[frameIndex] != VK_NULL_HANDLE && stagingSize_[frameIndex] >= requiredSize) return;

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
        throw std::runtime_error("Failed to create WorldHud staging buffer");
    }

    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(device_, stagingBuffer_[frameIndex], &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(
        memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &stagingMemory_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate WorldHud staging memory");
    }
    vkBindBufferMemory(device_, stagingBuffer_[frameIndex], stagingMemory_[frameIndex], 0);
    if (vkMapMemory(device_, stagingMemory_[frameIndex], 0, memReq.size, 0, &stagingMapped_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map WorldHud staging memory");
    }
    stagingSize_[frameIndex] = memReq.size;
}

void WorldHud::destroyStagingBuffer() {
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

void WorldHud::ensureTextImage(uint32_t w, uint32_t h) {
    if (textImage_ != VK_NULL_HANDLE && textWidth_ == w && textHeight_ == h) return;
    if (textImage_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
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
        throw std::runtime_error("Failed to create WorldHud text image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, textImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &textMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate WorldHud text memory");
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
        throw std::runtime_error("Failed to create WorldHud text ImageView");
    }

    uiRenderer_.updateTextDescriptorSet(textDescSet_, textView_);

    textWidth_ = w;
    textHeight_ = h;
    textLayoutReady_ = false;
}

void WorldHud::destroyTextImage() {
    if (textView_ != VK_NULL_HANDLE) { vkDestroyImageView(device_, textView_, nullptr); textView_ = VK_NULL_HANDLE; }
    if (textImage_ != VK_NULL_HANDLE) { vkDestroyImage(device_, textImage_, nullptr); textImage_ = VK_NULL_HANDLE; }
    if (textMemory_ != VK_NULL_HANDLE) { vkFreeMemory(device_, textMemory_, nullptr); textMemory_ = VK_NULL_HANDLE; }
    textWidth_ = 0; textHeight_ = 0; textLayoutReady_ = false;
}

void WorldHud::updateTexture(VkCommandBuffer cmd, const DebugMetrics&, uint32_t frameIndex) {
    if (!visible_ || !inventory_) return;
    if (extent_.width == 0 || extent_.height == 0) return;
    if (!dirty_) return;

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    const int textScale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));

    const int count = static_cast<int>(world::Inventory::HotbarSize);
    const float slotSize = std::clamp(64.0f * uiScale_, 40.0f, 96.0f);
    const float slotGap  = std::clamp(4.0f * uiScale_, 2.0f, 8.0f);
    const float totalW   = count * slotSize + (count - 1) * slotGap;
    const float hotbarX  = (fw - totalW) * 0.5f;
    const float hotbarY  = fh - 24.0f * uiScale_ - slotSize;

    const int nameCharH = 8 * textScale;
    const float nameGap = 6.0f * uiScale_;
    const float nameTextY = hotbarY - nameCharH - nameGap;

    const float pad = 4.0f * uiScale_;
    const float texX = hotbarX - pad;
    const float texY = nameTextY - pad;
    const float texW = totalW + 2.0f * pad;
    const float texH = (hotbarY + slotSize) - nameTextY + 2.0f * pad;

    const uint32_t uw = static_cast<uint32_t>(std::ceil(texW));
    const uint32_t uh = static_cast<uint32_t>(std::ceil(texH));
    if (uw == 0 || uh == 0) return;

    ensureTextImage(uw, uh);

    const VkDeviceSize regionPixels = static_cast<VkDeviceSize>(uw) * static_cast<VkDeviceSize>(uh);
    const VkDeviceSize regionBytes  = regionPixels * sizeof(uint32_t);
    ensureStagingBuffer(regionBytes, frameIndex);

    const uint32_t transparentCol = packColor(swapchainFormat_, 0, 0, 0, 0);
    const uint32_t fgCol = packColor(swapchainFormat_, 245, 248, 252, 255);
    const uint32_t blackCol = packColor(swapchainFormat_, 0, 0, 0, 255);
    std::vector<uint32_t> pixels(static_cast<size_t>(regionPixels), transparentCol);

    const int selectedSlot = inventory_->selectedHotbarSlot();
    const auto& selectedStack = inventory_->slot(static_cast<size_t>(selectedSlot));
    const std::string name = selectedStack.empty() ? std::string() : std::string(world::itemDef(selectedStack.id).name);

    if (!name.empty()) {
        const int nameW = font::measureStringWidth(name, textScale);
        const int nameX = static_cast<int>(std::round((texW - static_cast<float>(nameW)) * 0.5f));
        const int nameY = static_cast<int>(std::round(pad));
        font::drawString(pixels, uw, uh, nameX, nameY, textScale, name, fgCol);
    }

    const int countH = 8 * textScale;
    for (int i = 0; i < count; ++i) {
        const auto& s = inventory_->slot(static_cast<size_t>(i));
        if (!s.empty() && s.count > 1) {
            const std::string cntStr = std::to_string(s.count);
            const int cntW = measureCountWidth(cntStr, textScale);
            const int cntX = static_cast<int>(std::round(
                pad + i * (slotSize + slotGap) + slotSize - static_cast<float>(cntW) - 3.0f * uiScale_));
            const int cntY = static_cast<int>(std::round(
                pad + nameCharH + nameGap + slotSize - static_cast<float>(countH) - 3.0f * uiScale_));
            drawCountOutlined(pixels, uw, uh, cntX, cntY, textScale, cntStr, fgCol, blackCol);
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

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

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

    vkCmdCopyBufferToImage(cmd, stagingBuffer_[frameIndex], textImage_,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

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

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toShader);

    textLayoutReady_ = true;
    cachedTexX_ = texX;
    cachedTexY_ = texY;
    cachedTexW_ = texW;
    cachedTexH_ = texH;
    dirty_ = false;
}

void WorldHud::renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics&) {
    if (!visible_) return;
    if (extent_.width == 0 || extent_.height == 0) return;
    if (!inventory_) return;

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);

    if (showCrosshair_) {
        const float cx = fw * 0.5f;
        const float cy = fh * 0.5f;
        const float gap = std::max(2.0f, std::round(4.0f * uiScale_));
        const float length = std::max(6.0f, std::round(8.0f * uiScale_));
        const float thick = std::max(1.0f, std::round(2.0f * uiScale_));

        auto drawCross = [&](const widgets::Color& col, float expand) {
            const float xLR = cx - thick * 0.5f - expand;
            const float yLR = cy - thick * 0.5f - expand;
            uiRenderer_.drawRect(cmd, extent_, {xLR, cy - gap - length - expand, thick + 2.0f * expand, length + 2.0f * expand}, col);
            uiRenderer_.drawRect(cmd, extent_, {xLR, cy + gap - expand, thick + 2.0f * expand, length + 2.0f * expand}, col);
            uiRenderer_.drawRect(cmd, extent_, {cx - gap - length - expand, yLR, length + 2.0f * expand, thick + 2.0f * expand}, col);
            uiRenderer_.drawRect(cmd, extent_, {cx + gap - expand, yLR, length + 2.0f * expand, thick + 2.0f * expand}, col);
        };

        drawCross({0.0f, 0.0f, 0.0f, 0.72f}, 1.0f);
        drawCross({1.0f, 1.0f, 1.0f, 0.95f}, 0.0f);
    }

    const int count = static_cast<int>(world::Inventory::HotbarSize);
    const float slotSize = std::clamp(64.0f * uiScale_, 40.0f, 96.0f);
    const float slotGap  = std::clamp(4.0f * uiScale_, 2.0f, 8.0f);
    const float totalW   = count * slotSize + (count - 1) * slotGap;
    const float hotbarX  = (fw - totalW) * 0.5f;
    const float hotbarY  = fh - 24.0f * uiScale_ - slotSize;

    const int textScale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int nameCharH = 8 * textScale;
    const float nameGap = 6.0f * uiScale_;
    const float nameTextY = hotbarY - nameCharH - nameGap;

    const int selectedSlot = inventory_->selectedHotbarSlot();
    const auto& selectedStack = inventory_->slot(static_cast<size_t>(selectedSlot));

    if (!selectedStack.empty()) {
        const std::string name = world::itemDef(selectedStack.id).name;
        const int nameW = font::measureStringWidth(name, textScale);
        const float pillPad = 4.0f * uiScale_;
        const float pillX = (fw - static_cast<float>(nameW)) * 0.5f - pillPad;
        const float pillY = nameTextY - pillPad;
        const float pillW = static_cast<float>(nameW) + 2.0f * pillPad;
        const float pillH = static_cast<float>(nameCharH) + 2.0f * pillPad;
        uiRenderer_.drawRect(cmd, extent_, {pillX, pillY, pillW, pillH}, {0.02f, 0.03f, 0.05f, 0.70f});
    }

    for (int i = 0; i < count; ++i) {
        const float sx = hotbarX + i * (slotSize + slotGap);
        const float sy = hotbarY;
        const bool active = (i == selectedSlot);

        uiRenderer_.drawRect(cmd, extent_, {sx, sy, slotSize, slotSize}, {0.05f, 0.06f, 0.09f, active ? 0.88f : 0.62f});

        const auto& s = inventory_->slot(static_cast<size_t>(i));
        if (!s.empty()) {
            const auto& def = world::itemDef(s.id);
            const float inset = (active ? 3.0f : 4.0f) * uiScale_;
            uiRenderer_.drawRect(cmd, extent_,
                {sx + inset, sy + inset, slotSize - 2.0f * inset, slotSize - 2.0f * inset},
                {def.r / 255.0f, def.g / 255.0f, def.b / 255.0f, 1.0f});
        }
    }

    {
        const float sx = hotbarX + selectedSlot * (slotSize + slotGap);
        const float sy = hotbarY;
        const float bw = 2.0f * uiScale_;
        const float pulse = 0.85f + 0.15f * std::sin(globalTime_ * 6.0f);
        const widgets::Color border = {0.55f, 0.85f, 1.0f, 0.95f * pulse};

        uiRenderer_.drawRect(cmd, extent_, {sx - bw, sy - bw, slotSize + 2.0f * bw, bw}, border);
        uiRenderer_.drawRect(cmd, extent_, {sx - bw, sy + slotSize, slotSize + 2.0f * bw, bw}, border);
        uiRenderer_.drawRect(cmd, extent_, {sx - bw, sy, bw, slotSize}, border);
        uiRenderer_.drawRect(cmd, extent_, {sx + slotSize, sy, bw, slotSize}, border);
    }

    if (textLayoutReady_ && cachedTexW_ > 0.0f && cachedTexH_ > 0.0f) {
        const float x0Ndc = (cachedTexX_ / fw) * 2.0f - 1.0f;
        const float y0Ndc = (cachedTexY_ / fh) * 2.0f - 1.0f;
        const float x1Ndc = ((cachedTexX_ + cachedTexW_) / fw) * 2.0f - 1.0f;
        const float y1Ndc = ((cachedTexY_ + cachedTexH_) / fh) * 2.0f - 1.0f;
        uiRenderer_.drawTextQuad(cmd, textDescSet_, x0Ndc, y0Ndc, x1Ndc, y1Ndc);
    }
}

}
