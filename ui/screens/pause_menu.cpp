#include "ui/screens/pause_menu.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <fstream>
#include <stdexcept>

namespace ui {

namespace {

std::vector<char> readBinaryFile(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open pause menu shader file: " + path);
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

PauseMenu::PauseMenu(
    VkPhysicalDevice physicalDevice,
    VkDevice device,
    VkRenderPass renderPass,
    const std::string& shaderDir
)
    : physicalDevice_(physicalDevice),
      device_(device),
      renderPass_(renderPass),
      shaderDir_(shaderDir) {
    buttons_[0].text = "Вернуться в игру";
    buttons_[1].text = "Настройки";
    buttons_[2].text = "Выйти из игры";
    initPipelines();
}

PauseMenu::~PauseMenu() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();
    destroyStagingBuffer();
    destroyPipelines();
}

void PauseMenu::setVisible(bool visible) {
    if (visible_ != visible) {
        visible_ = visible;
        if (!visible_) {
            for (auto& b : buttons_) {
                b.hovered = false;
                b.pressed = false;
            }
        }
        dirty_ = true;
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

void PauseMenu::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    layoutWidgets();
    dirty_ = true;
}

uint32_t PauseMenu::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable memory type for pause menu");
}

VkShaderModule PauseMenu::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &info, nullptr, &mod) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create pause menu shader module");
    }
    return mod;
}

void PauseMenu::initPipelines() {
    VkDescriptorSetLayoutCreateInfo emptyLayoutInfo{};
    emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    if (vkCreateDescriptorSetLayout(device_, &emptyLayoutInfo, nullptr, &bgDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create pause menu bg descriptor set layout");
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
        throw std::runtime_error("Failed to create pause menu bg pipeline layout");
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
        throw std::runtime_error("Failed to create pause menu text descriptor set layout");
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
        throw std::runtime_error("Failed to create pause menu text pipeline layout");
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
        throw std::runtime_error("Failed to create pause menu descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &textDescLayout_;

    if (vkAllocateDescriptorSets(device_, &allocInfo, &textDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate pause menu descriptor set");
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
        throw std::runtime_error("Failed to create pause menu sampler");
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
        throw std::runtime_error("Failed to create pause menu graphics pipelines");
    }
}

void PauseMenu::destroyPipelines() {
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

std::vector<uint32_t> PauseMenu::decodeUtf8(const std::string& text) {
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

PauseMenu::GlyphBitmap PauseMenu::glyphForCodepoint(uint32_t cp) {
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
        case U' ':
        default: return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};
    }
}

void PauseMenu::drawChar(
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

void PauseMenu::drawString(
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

int PauseMenu::measureStringWidth(const std::string& text, int scale) {
    return static_cast<int>(decodeUtf8(text).size()) * 8 * scale;
}

void PauseMenu::updateTexture(VkCommandBuffer cmd, const DebugMetrics&, uint32_t frameIndex) {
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

    for (const auto& btn : buttons_) {
        if (!btn.visible) continue;
        const int tw = measureStringWidth(btn.text, scale);
        const int th = 8 * scale;
        const int tx = static_cast<int>(std::round(btn.bounds.x + (btn.bounds.w - static_cast<float>(tw)) * 0.5f));
        const int ty = static_cast<int>(std::round(btn.bounds.y + (btn.bounds.h - static_cast<float>(th)) * 0.5f));
        drawString(pixels, uw, uh, tx, ty, scale, btn.text, textCol);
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

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bgPipeline_);

    {
        const auto pNdc = toNdcRect(panelBounds_);
        RectPushConstants pc{};
        pc.rectMinNdc[0] = pNdc[0];
        pc.rectMinNdc[1] = pNdc[1];
        pc.rectMaxNdc[0] = pNdc[2];
        pc.rectMaxNdc[1] = pNdc[3];
        pc.bgColor[0] = 0.06f;
        pc.bgColor[1] = 0.07f;
        pc.bgColor[2] = 0.10f;
        pc.bgColor[3] = 0.78f;
        vkCmdPushConstants(cmd, bgPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    for (const auto& btn : buttons_) {
        if (!btn.visible) continue;
        const auto bNdc = toNdcRect(btn.bounds);
        RectPushConstants pc{};
        pc.rectMinNdc[0] = bNdc[0];
        pc.rectMinNdc[1] = bNdc[1];
        pc.rectMaxNdc[0] = bNdc[2];
        pc.rectMaxNdc[1] = bNdc[3];

        widgets::Color c = btn.normalColor;
        if (btn.pressed) c = btn.pressedColor;
        else if (btn.hovered) c = btn.hoverColor;

        pc.bgColor[0] = c.r;
        pc.bgColor[1] = c.g;
        pc.bgColor[2] = c.b;
        pc.bgColor[3] = c.a;

        vkCmdPushConstants(cmd, bgPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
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

bool PauseMenu::onMouseMove(float mx, float my) {
    if (!visible_) return false;
    bool anyHovered = false;
    for (auto& btn : buttons_) {
        const bool prevHover = btn.hovered;
        btn.onMouseMove(mx, my);
        if (btn.hovered != prevHover) {
            dirty_ = true;
        }
        if (btn.hovered) anyHovered = true;
    }
    return anyHovered || panelBounds_.contains(mx, my);
}

bool PauseMenu::onMouseDown(float mx, float my, int button) {
    if (!visible_ || button != 0) return false;
    for (auto& btn : buttons_) {
        if (btn.onMouseDown(mx, my, button)) {
            dirty_ = true;
            return true;
        }
    }
    return panelBounds_.contains(mx, my);
}

bool PauseMenu::onMouseUp(float mx, float my, int button) {
    if (!visible_ || button != 0) return false;

    for (size_t i = 0; i < buttons_.size(); ++i) {
        auto& btn = buttons_[i];
        const bool hadPress = btn.pressed;
        const bool clicked = btn.onMouseUp(mx, my, button);
        if (hadPress || clicked) {
            dirty_ = true;
        }
        if (clicked) {
            if (i == 0 && onResume_) onResume_();
            else if (i == 1 && onSettings_) onSettings_();
            else if (i == 2 && onExit_) onExit_();
            return true;
        }
    }
    return panelBounds_.contains(mx, my);
}

}
