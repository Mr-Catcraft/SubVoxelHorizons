#include "core/vulkan.hpp"
#include "entity/entity.hpp"
#include "entity/entity_manager.hpp"
#include "block/item.hpp"
#include "ui/screens/pause_menu.hpp"
#include "ui/screens/settings_menu.hpp"
#include "ui/screens/world_hud.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <ios>
#include <stdexcept>

namespace core {

namespace {
float computeSunShadeFactor() {
    const glm::vec3 sunDir = glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f));
    const float dirLight = std::clamp(sunDir.y, 0.25f, 1.0f);
    return 0.85f + (1.15f - 0.85f) * dirLight;
}

void transitionImageLayoutCmd(
    VkCommandBuffer cmd, VkImage image,
    VkImageLayout oldLayout, VkImageLayout newLayout,
    VkAccessFlags srcAccess, VkAccessFlags dstAccess,
    VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage
) {
    VkImageMemoryBarrier bar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    bar.oldLayout = oldLayout;
    bar.newLayout = newLayout;
    bar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    bar.image = image;
    bar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    bar.srcAccessMask = srcAccess;
    bar.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &bar);
}
}

void VulkanRenderer::createUiBlurPipeline() {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount = 1;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dsInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    dsInfo.bindingCount = 1;
    dsInfo.pBindings = &binding;
    if (vkCreateDescriptorSetLayout(device_, &dsInfo, nullptr, &uiBlurDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur descriptor set layout");
    }

    VkPushConstantRange push{};
    push.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    push.offset = 0;
    push.size = sizeof(UiBlurPushConstants);

    VkPipelineLayoutCreateInfo pipeLayoutInfo{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    pipeLayoutInfo.setLayoutCount = 1;
    pipeLayoutInfo.pSetLayouts = &uiBlurDescLayout_;
    pipeLayoutInfo.pushConstantRangeCount = 1;
    pipeLayoutInfo.pPushConstantRanges = &push;
    if (vkCreatePipelineLayout(device_, &pipeLayoutInfo, nullptr, &uiBlurPipelineLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur pipeline layout");
    }

    VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    if (vkCreateDescriptorPool(device_, &poolInfo, nullptr, &uiBlurDescPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = uiBlurDescPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &uiBlurDescLayout_;
    if (vkAllocateDescriptorSets(device_, &allocInfo, &uiBlurDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate UI blur descriptor set");
    }

    VkSamplerCreateInfo samplerInfo{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (vkCreateSampler(device_, &samplerInfo, nullptr, &blurSampler_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur sampler");
    }

    std::ifstream vertFile(shaderDir_ + "/ui_blur.vert.spv", std::ios::ate | std::ios::binary);
    std::ifstream fragFile(shaderDir_ + "/ui_blur.frag.spv", std::ios::ate | std::ios::binary);
    if (!vertFile.is_open() || !fragFile.is_open()) {
        throw std::runtime_error("Failed to open UI blur shaders");
    }
    std::vector<char> vertCode(static_cast<size_t>(vertFile.tellg()));
    std::vector<char> fragCode(static_cast<size_t>(fragFile.tellg()));
    vertFile.seekg(0);
    vertFile.read(vertCode.data(), static_cast<std::streamsize>(vertCode.size()));
    fragFile.seekg(0);
    fragFile.read(fragCode.data(), static_cast<std::streamsize>(fragCode.size()));

    VkShaderModule vertMod = createShaderModule(vertCode);
    VkShaderModule fragMod = createShaderModule(fragCode);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName = "main";
    stages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName = "main";

    VkPipelineVertexInputStateCreateInfo vertexInput{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo inputAssembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo viewportState{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    std::array<VkDynamicState, 2> dynStates = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynState{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynState.dynamicStateCount = static_cast<uint32_t>(dynStates.size());
    dynState.pDynamicStates = dynStates.data();

    VkPipelineRasterizationStateCreateInfo rasterizer{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisample{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthStencil{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depthStencil.depthTestEnable = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState blendAttachment{};
    blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    blendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    colorBlend.attachmentCount = 1;
    colorBlend.pAttachments = &blendAttachment;

    VkGraphicsPipelineCreateInfo pipeInfo{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pipeInfo.stageCount = 2;
    pipeInfo.pStages = stages;
    pipeInfo.pVertexInputState = &vertexInput;
    pipeInfo.pInputAssemblyState = &inputAssembly;
    pipeInfo.pViewportState = &viewportState;
    pipeInfo.pRasterizationState = &rasterizer;
    pipeInfo.pMultisampleState = &multisample;
    pipeInfo.pDepthStencilState = &depthStencil;
    pipeInfo.pColorBlendState = &colorBlend;
    pipeInfo.pDynamicState = &dynState;
    pipeInfo.layout = uiBlurPipelineLayout_;
    pipeInfo.renderPass = hudRenderPass_;
    pipeInfo.subpass = 0;

    VkResult res = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeInfo, nullptr, &uiBlurPipeline_);
    vkDestroyShaderModule(device_, fragMod, nullptr);
    vkDestroyShaderModule(device_, vertMod, nullptr);
    if (res != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur graphics pipeline");
    }
}

void VulkanRenderer::createUiBlurResources() {
    destroyUiBlurResources();
    if (swapchainExtent_.width == 0 || swapchainExtent_.height == 0) return;

    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.extent.width = swapchainExtent_.width;
    imgInfo.extent.height = swapchainExtent_.height;
    imgInfo.extent.depth = 1;
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.format = swapchainFormat_;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &imgInfo, nullptr, &blurSourceImage_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur source image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, blurSourceImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &blurSourceMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate UI blur source image memory");
    }
    vkBindImageMemory(device_, blurSourceImage_, blurSourceMemory_, 0);

    VkImageViewCreateInfo viewInfo{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    viewInfo.image = blurSourceImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = swapchainFormat_;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(device_, &viewInfo, nullptr, &blurSourceView_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create UI blur source image view");
    }

    VkDescriptorImageInfo descImg{};
    descImg.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    descImg.imageView = blurSourceView_;
    descImg.sampler = blurSampler_;

    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = uiBlurDescSet_;
    write.dstBinding = 0;
    write.dstArrayElement = 0;
    write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = 1;
    write.pImageInfo = &descImg;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void VulkanRenderer::destroyUiBlurResources() {
    if (blurSourceView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, blurSourceView_, nullptr);
        blurSourceView_ = VK_NULL_HANDLE;
    }
    if (blurSourceImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, blurSourceImage_, nullptr);
        blurSourceImage_ = VK_NULL_HANDLE;
    }
    if (blurSourceMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, blurSourceMemory_, nullptr);
        blurSourceMemory_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::recordBloom(VkCommandBuffer cmd) {
    if (bloomMipCount_ == 0) return;
    const int f = static_cast<int>(currentFrame_);

    VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomDownPipeline_);
    for (uint32_t mip = 0; mip < bloomMipCount_; ++mip) {
        if (mip > 0) {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomDownPipelineLayout_, 0, 1, &bloomDownDescSets_[f][mip], 0, nullptr);
        BloomPushConstants pc{};
        pc.params = glm::vec4(1.0f, mip == 0 ? 1.0f : 0.0f, 0.0f, 0.0f);
        vkCmdPushConstants(cmd, bloomDownPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        const uint32_t w = std::max(1u, bloomExtent_.width >> mip);
        const uint32_t h = std::max(1u, bloomExtent_.height >> mip);
        vkCmdDispatch(cmd, (w + 7) / 8, (h + 7) / 8, 1);
    }

    if (bloomMipCount_ > 1) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomUpPipeline_);
        for (uint32_t i = bloomMipCount_ - 1; i >= 1; --i) {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomUpPipelineLayout_, 0, 1, &bloomUpDescSets_[f][i - 1], 0, nullptr);
            BloomPushConstants pc{};
            vkCmdPushConstants(cmd, bloomUpPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            const uint32_t w = std::max(1u, bloomExtent_.width >> (i - 1));
            const uint32_t h = std::max(1u, bloomExtent_.height >> (i - 1));
            vkCmdDispatch(cmd, (w + 7) / 8, (h + 7) / 8, 1);
        }
    }

    VkMemoryBarrier toPost{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    toPost.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toPost.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &toPost, 0, nullptr, 0, nullptr);
}

void VulkanRenderer::recordPost(VkCommandBuffer cmd, uint32_t imageIndex) {
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = postRenderPass_;
    rp.framebuffer = postFramebuffers_[imageIndex];
    rp.renderArea = {{0, 0}, swapchainExtent_};
    rp.clearValueCount = 0;
    rp.pClearValues = nullptr;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0, 0, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0, 1};
    VkRect2D sc{{0, 0}, swapchainExtent_};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);

    PostPushConstants pc{};
    pc.params = glm::vec4(settings_.brightness, 0.12f, 0.20f, 1.05f);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipelineLayout_, 0, 1, &postDescSets_[currentFrame_], 0, nullptr);
    vkCmdPushConstants(cmd, postPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    vkCmdEndRenderPass(cmd);
}

void VulkanRenderer::recordHiZBuild(VkCommandBuffer cmd) {
    VkImageMemoryBarrier depthBar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    depthBar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    depthBar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    depthBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depthBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depthBar.image = depthImage_;
    depthBar.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    depthBar.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depthBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &depthBar);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipelineLayout_, 0, 1, &hizBuildDescSet_, 0, nullptr);
    vkCmdDispatch(cmd, (hizWidth_ + 7) / 8, (hizHeight_ + 7) / 8, 1);

    if (hizMipCount_ <= 1) return;

    VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizDownsamplePipeline_);
    for (uint32_t mip = 1; mip < hizMipCount_; ++mip) {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizDownsamplePipelineLayout_, 0, 1, &hizDownsampleDescSets_[mip - 1], 0, nullptr);
        const uint32_t mipW = std::max(1u, hizWidth_ >> mip);
        const uint32_t mipH = std::max(1u, hizHeight_ >> mip);
        vkCmdDispatch(cmd, (mipW + 7) / 8, (mipH + 7) / 8, 1);
    }
}

void VulkanRenderer::recordFarCull(VkCommandBuffer cmd, const glm::mat4& viewProj, const glm::vec3& camPos) {
    if (computePipeline_ == VK_NULL_HANDLE) return;
    if (farComputeDescSets_.empty()) return;

    CullPushConstants pc{};
    pc.viewProj = viewProj;
    pc.prevViewProj = viewProj;
    pc.camPosAndEnableView = glm::vec4(camPos, 0.0f);
    pc.screenParams = glm::vec4(
        static_cast<float>(swapchainExtent_.width),
        static_cast<float>(swapchainExtent_.height),
        static_cast<float>(hizWidth_),
        static_cast<float>(hizHeight_));
    pc.camAngVel = glm::vec4(0.0f);
    pc.hizParams = glm::vec4(
        static_cast<float>(hizMipCount_),
        0.0f,
        0.0f,
        drawIndirectCountSupported_ ? 1.0f : 0.0f);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &farComputeDescSets_[currentFrame_], 0, nullptr);
    vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
    vkCmdDispatch(cmd, (MAX_FAR_SLOTS + 63) / 64, 1, 1);

    VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
        0, 1, &bar, 0, nullptr, 0, nullptr);
}

void VulkanRenderer::ensureItemVertexBuffer(VkDeviceSize requiredBytes) {
    if (itemVertexBuffer_ != VK_NULL_HANDLE && itemVertexCapacity_ >= requiredBytes) return;

    VkDeviceSize newCap = 256 * 1024;
    while (newCap < requiredBytes) newCap *= 2;

    if (itemVertexMapped_) { vkUnmapMemory(device_, itemVertexMemory_); itemVertexMapped_ = nullptr; }
    if (itemVertexBuffer_) { vkDestroyBuffer(device_, itemVertexBuffer_, nullptr); itemVertexBuffer_ = VK_NULL_HANDLE; }
    if (itemVertexMemory_) { vkFreeMemory(device_, itemVertexMemory_, nullptr); itemVertexMemory_ = VK_NULL_HANDLE; }

    VkBufferCreateInfo bi{};
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = newCap;
    bi.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(device_, &bi, nullptr, &itemVertexBuffer_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create item vertex buffer");
    }

    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(device_, itemVertexBuffer_, &memReq);

    VkMemoryAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = memReq.size;
    ai.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(device_, &ai, nullptr, &itemVertexMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate item vertex memory");
    }
    vkBindBufferMemory(device_, itemVertexBuffer_, itemVertexMemory_, 0);
    if (vkMapMemory(device_, itemVertexMemory_, 0, newCap, 0, &itemVertexMapped_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map item vertex memory");
    }
    itemVertexCapacity_ = newCap;
}

void VulkanRenderer::destroyItemVertexBuffer() {
    if (itemVertexMapped_) { vkUnmapMemory(device_, itemVertexMemory_); itemVertexMapped_ = nullptr; }
    if (itemVertexBuffer_) { vkDestroyBuffer(device_, itemVertexBuffer_, nullptr); itemVertexBuffer_ = VK_NULL_HANDLE; }
    if (itemVertexMemory_) { vkFreeMemory(device_, itemVertexMemory_, nullptr); itemVertexMemory_ = VK_NULL_HANDLE; }
    itemVertexCapacity_ = 0;
    itemVertexCount_ = 0;
}

void VulkanRenderer::buildItemVertices(const world::EntityManager* entities) {
    itemVertexCount_ = 0;
    if (!entities) return;

    const auto& list = entities->entities();
    if (list.empty()) return;

    const VkDeviceSize needed = static_cast<VkDeviceSize>(list.size()) * 36u * sizeof(ItemVertex);
    if (needed > itemVertexCapacity_) {
        ensureItemVertexBuffer(needed);
    }
    if (!itemVertexMapped_) return;

    ItemVertex* dst = static_cast<ItemVertex*>(itemVertexMapped_);
    uint32_t count = 0;

    auto pushVert = [&](float px, float py, float pz, float nx, float ny, float nz, float r, float g, float b) {
        ItemVertex& v = dst[count++];
        v.px = px; v.py = py; v.pz = pz;
        v.nx = nx; v.ny = ny; v.nz = nz;
        v.r = r; v.g = g; v.b = b;
    };

    for (const auto& e : list) {
        if (!e->alive || e->type() != world::EntityType::Item) continue;
        auto* item = static_cast<const world::ItemEntity*>(e.get());
        if (item->stack.empty()) continue;

        const auto& def = world::itemDef(item->stack.id);
        const float r = def.r / 255.0f;
        const float g = def.g / 255.0f;
        const float b = def.b / 255.0f;

        constexpr float kHalf = 0.125f;
        const float x0 = item->position.x - kHalf, x1 = item->position.x + kHalf;
        const float y0 = item->position.y - kHalf, y1 = item->position.y + kHalf;
        const float z0 = item->position.z - kHalf, z1 = item->position.z + kHalf;

        pushVert(x1,y0,z0, 1,0,0, r,g,b); pushVert(x1,y1,z0, 1,0,0, r,g,b); pushVert(x1,y1,z1, 1,0,0, r,g,b);
        pushVert(x1,y0,z0, 1,0,0, r,g,b); pushVert(x1,y1,z1, 1,0,0, r,g,b); pushVert(x1,y0,z1, 1,0,0, r,g,b);

        pushVert(x0,y0,z1, -1,0,0, r,g,b); pushVert(x0,y1,z1, -1,0,0, r,g,b); pushVert(x0,y1,z0, -1,0,0, r,g,b);
        pushVert(x0,y0,z1, -1,0,0, r,g,b); pushVert(x0,y1,z0, -1,0,0, r,g,b); pushVert(x0,y0,z0, -1,0,0, r,g,b);

        pushVert(x0,y1,z0, 0,1,0, r,g,b); pushVert(x0,y1,z1, 0,1,0, r,g,b); pushVert(x1,y1,z1, 0,1,0, r,g,b);
        pushVert(x0,y1,z0, 0,1,0, r,g,b); pushVert(x1,y1,z1, 0,1,0, r,g,b); pushVert(x1,y1,z0, 0,1,0, r,g,b);

        pushVert(x0,y0,z1, 0,-1,0, r,g,b); pushVert(x0,y0,z0, 0,-1,0, r,g,b); pushVert(x1,y0,z0, 0,-1,0, r,g,b);
        pushVert(x0,y0,z1, 0,-1,0, r,g,b); pushVert(x1,y0,z0, 0,-1,0, r,g,b); pushVert(x1,y0,z1, 0,-1,0, r,g,b);

        pushVert(x0,y0,z1, 0,0,1, r,g,b); pushVert(x1,y0,z1, 0,0,1, r,g,b); pushVert(x1,y1,z1, 0,0,1, r,g,b);
        pushVert(x0,y0,z1, 0,0,1, r,g,b); pushVert(x1,y1,z1, 0,0,1, r,g,b); pushVert(x0,y1,z1, 0,0,1, r,g,b);

        pushVert(x1,y0,z0, 0,0,-1, r,g,b); pushVert(x0,y0,z0, 0,0,-1, r,g,b); pushVert(x0,y1,z0, 0,0,-1, r,g,b);
        pushVert(x1,y0,z0, 0,0,-1, r,g,b); pushVert(x0,y1,z0, 0,0,-1, r,g,b); pushVert(x1,y1,z0, 0,0,-1, r,g,b);
    }

    itemVertexCount_ = count;
}

void VulkanRenderer::recordCommandBuffer(
    VkCommandBuffer cmd, uint32_t imageIndex, const glm::mat4& viewProj,
    const glm::vec3& camPos, const glm::vec2& camAngularVel, const glm::vec4& highlightBlock,
    const std::vector<world::ChunkMeshUpdate>& updates,
    const std::vector<world::FarChunkUpdate>& farUpdates,
    uint32_t farActiveColumns,
    ui::DebugMetrics& metrics)
{
    (void)farActiveColumns;

    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmd, &beginInfo);

    const double now = glfwGetTime();
    if (now - lastHudUpdateTime_ >= 0.1) {
        uiManager_.updateTextures(cmd, metrics, currentFrame_);
        lastHudUpdateTime_ = now;
    } else {
        if (auto* worldHud = uiManager_.getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay)) {
            if (worldHud->wantsFrame()) worldHud->updateTexture(cmd, metrics, currentFrame_);
        }
        if (auto* pause = uiManager_.getLayer<ui::PauseMenu>(ui::UiLayer::PauseMenu)) {
            if (pause->wantsFrame()) pause->updateTexture(cmd, metrics, currentFrame_);
        }
        if (auto* settingsMenu = uiManager_.getLayer<ui::SettingsMenu>(ui::UiLayer::SettingsMenu)) {
            if (settingsMenu->wantsFrame()) settingsMenu->updateTexture(cmd, metrics, currentFrame_);
        }
    }

    applyChunkUpdates(cmd, updates);
    applyFarChunkUpdates(cmd, farUpdates);

    if (drawCountBufferMapped_) {
        std::memset(static_cast<uint8_t*>(drawCountBufferMapped_) + currentFrame_ * drawCountFrameBytes_,
            0, static_cast<size_t>(drawCountDataBytes_));
    }
    if (farDrawCountBufferMapped_) {
        std::memset(static_cast<uint8_t*>(farDrawCountBufferMapped_) + currentFrame_ * farDrawCountFrameBytes_,
            0, static_cast<size_t>(farDrawCountDataBytes_));
    }

    VkMemoryBarrier hostBar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    hostBar.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    hostBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT
                          | VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_HOST_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT
        | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
        0, 1, &hostBar, 0, nullptr, 0, nullptr);

    if (totalChunks_ > 0 && computePipeline_ != VK_NULL_HANDLE) {
        CullPushConstants pc{};
        pc.viewProj = viewProj;
        pc.prevViewProj = hasPrevViewProj_ ? prevViewProj_ : viewProj;
        pc.camPosAndEnableView = glm::vec4(camPos, 1.0f);
        pc.screenParams = glm::vec4(
            static_cast<float>(swapchainExtent_.width),
            static_cast<float>(swapchainExtent_.height),
            static_cast<float>(hizWidth_),
            static_cast<float>(hizHeight_));
        pc.camAngVel = glm::vec4(camAngularVel.x, camAngularVel.y, 0.0f, 0.0f);
        pc.hizParams = glm::vec4(
            static_cast<float>(hizMipCount_),
            0.0f,
            0.0f,
            drawIndirectCountSupported_ ? 1.0f : 0.0f);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &computeDescSets_[currentFrame_], 0, nullptr);
        vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (totalChunks_ + 63) / 64, 1, 1);

        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &bar, 0, nullptr, 0, nullptr);
    }

    recordFarCull(cmd, viewProj, camPos);

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[currentFrame_];
    rpBegin.renderArea = {{0, 0}, swapchainExtent_};
    rpBegin.clearValueCount = 2;
    rpBegin.pClearValues = clearValues.data();
    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0, 0, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0, 1};
    VkRect2D sc{{0, 0}, swapchainExtent_};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);

    SkyPushConstants skyPc{};
    skyPc.invViewProj = glm::inverse(viewProj);
    skyPc.camPos = glm::vec4(camPos, 1.0f);
    skyPc.sunDir = glm::vec4(glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f)), 0.0f);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
    vkCmdPushConstants(cmd, skyPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(skyPc), &skyPc);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    if (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) {
        ChunkPushConstants pc{};
        pc.viewProj = viewProj;
        pc.chunkOriginAndSun = glm::vec4(0.0f, 0.0f, 0.0f, computeSunShadeFactor());
        pc.camPos = glm::vec4(camPos, 1.0f);
        pc.time = static_cast<float>(glfwGetTime());

        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

        const VkDeviceSize frameOffset = static_cast<VkDeviceSize>(currentFrame_) * indirectFrameBytes_;
        const VkDeviceSize waterOffset = frameOffset + static_cast<VkDeviceSize>(totalChunks_) * sizeof(VkDrawIndirectCommand);
        const VkDeviceSize countOffset = static_cast<VkDeviceSize>(currentFrame_) * drawCountFrameBytes_;

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSets_[currentFrame_], 0, nullptr);
        if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
            vkCmdDrawIndirectCount_(cmd, indirectBuffer_, frameOffset, drawCountBuffer_, countOffset,
                totalChunks_, sizeof(VkDrawIndirectCommand));
        } else {
            vkCmdDrawIndirect(cmd, indirectBuffer_, frameOffset, totalChunks_, sizeof(VkDrawIndirectCommand));
        }

        if (farPipeline_ != VK_NULL_HANDLE && farIndirectBuffer_ != VK_NULL_HANDLE && farDrawCountBuffer_ != VK_NULL_HANDLE
            && !farWorldDescSets_.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, farPipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &farWorldDescSets_[currentFrame_], 0, nullptr);
            vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

            const VkDeviceSize farFrameOffset = static_cast<VkDeviceSize>(currentFrame_) * farIndirectFrameBytes_;
            const VkDeviceSize farCountOffset = static_cast<VkDeviceSize>(currentFrame_) * farDrawCountFrameBytes_;
            if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
                vkCmdDrawIndirectCount_(cmd, farIndirectBuffer_, farFrameOffset, farDrawCountBuffer_, farCountOffset,
                    MAX_FAR_SLOTS, sizeof(VkDrawIndirectCommand));
            } else {
                vkCmdDrawIndirect(cmd, farIndirectBuffer_, farFrameOffset, MAX_FAR_SLOTS, sizeof(VkDrawIndirectCommand));
            }
        }

        if (farWaterPipeline_ != VK_NULL_HANDLE && farIndirectBuffer_ != VK_NULL_HANDLE
            && farDrawCountBuffer_ != VK_NULL_HANDLE && !farWorldDescSets_.empty()) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, farWaterPipeline_);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &farWorldDescSets_[currentFrame_], 0, nullptr);
            vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

            const VkDeviceSize farFrameOffset = static_cast<VkDeviceSize>(currentFrame_) * farIndirectFrameBytes_;
            const VkDeviceSize farWaterOffset = farFrameOffset + static_cast<VkDeviceSize>(MAX_FAR_SLOTS) * sizeof(VkDrawIndirectCommand);
            const VkDeviceSize farCountOffset = static_cast<VkDeviceSize>(currentFrame_) * farDrawCountFrameBytes_;
            if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
                vkCmdDrawIndirectCount_(cmd, farIndirectBuffer_, farWaterOffset, farDrawCountBuffer_, farCountOffset + sizeof(uint32_t),
                    MAX_FAR_SLOTS, sizeof(VkDrawIndirectCommand));
            } else {
                vkCmdDrawIndirect(cmd, farIndirectBuffer_, farWaterOffset, MAX_FAR_SLOTS, sizeof(VkDrawIndirectCommand));
            }
        }

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSets_[currentFrame_], 0, nullptr);
        if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
            vkCmdDrawIndirectCount_(cmd, indirectBuffer_, waterOffset, drawCountBuffer_, countOffset + sizeof(uint32_t),
                totalChunks_, sizeof(VkDrawIndirectCommand));
        } else {
            vkCmdDrawIndirect(cmd, indirectBuffer_, waterOffset, totalChunks_, sizeof(VkDrawIndirectCommand));
        }

        if (itemVertexCount_ > 0 && itemPipeline_ != VK_NULL_HANDLE && itemVertexBuffer_ != VK_NULL_HANDLE) {
            ItemPushConstants ipc{};
            ipc.viewProj = viewProj;
            ipc.sunDirAndAmbient = glm::vec4(glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f)), 0.35f);

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, itemPipeline_);
            vkCmdPushConstants(cmd, itemPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ipc), &ipc);
            VkDeviceSize off = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &itemVertexBuffer_, &off);
            vkCmdDraw(cmd, itemVertexCount_, 1, 0, 0);
        }
    }

    if (highlightBlock.w > 0.5f) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, highlightPipeline_);
        HighlightPushConstants hpc{viewProj, highlightBlock};
        vkCmdPushConstants(cmd, highlightPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(hpc), &hpc);
        vkCmdDraw(cmd, 24, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);

    VkImageMemoryBarrier hdrBar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hdrBar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdrBar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdrBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hdrBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hdrBar.image = hdrResolveImages_[currentFrame_];
    hdrBar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hdrBar.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    hdrBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &hdrBar);

    VkImageMemoryBarrier hizToGen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToGen.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToGen.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToGen.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.image = hizImage_;
    hizToGen.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    hizToGen.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    hizToGen.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToGen);

    recordHiZBuild(cmd);

    VkImageMemoryBarrier hizToRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToRead.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.image = hizImage_;
    hizToRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    hizToRead.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    hizToRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToRead);

    recordBloom(cmd);
    recordPost(cmd, imageIndex);

    auto* pauseMenu = uiManager_.getLayer<ui::PauseMenu>(ui::UiLayer::PauseMenu);
    auto* settingsMenu = uiManager_.getLayer<ui::SettingsMenu>(ui::UiLayer::SettingsMenu);
    auto* worldHud = uiManager_.getLayer<ui::WorldHud>(ui::UiLayer::WorldOverlay);
    auto* debugHud = uiManager_.getLayer<ui::DebugHud>(ui::UiLayer::DebugF3);

    const bool pauseVisible = pauseMenu && pauseMenu->wantsFrame();
    const bool settingsVisible = settingsMenu && settingsMenu->wantsFrame();
    const bool menuOverlayActive = pauseVisible || settingsVisible;

    const bool worldHudVisible = worldHud && worldHud->isVisible();
    const bool debugHudVisible = debugHud && debugHud->isVisible();
    const bool anyHudVisible = worldHudVisible || debugHudVisible;

    if (anyHudVisible) {
        VkRenderPassBeginInfo hudRp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        hudRp.renderPass = hudRenderPass_;
        hudRp.framebuffer = hudFramebuffers_[imageIndex];
        hudRp.renderArea = {{0, 0}, swapchainExtent_};
        hudRp.clearValueCount = 0;
        hudRp.pClearValues = nullptr;
        vkCmdBeginRenderPass(cmd, &hudRp, VK_SUBPASS_CONTENTS_INLINE);

        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);

        if (worldHudVisible) worldHud->renderInRenderPass(cmd, metrics);
        if (debugHudVisible) debugHud->renderInRenderPass(cmd, metrics);

        vkCmdEndRenderPass(cmd);
    }

    if (menuOverlayActive && blurSourceImage_ != VK_NULL_HANDLE && uiBlurPipeline_ != VK_NULL_HANDLE) {
        transitionImageLayoutCmd(cmd, swapchainImages_[imageIndex],
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        transitionImageLayoutCmd(cmd, blurSourceImage_,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

        VkImageCopy copyRegion{};
        copyRegion.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.srcOffset = {0, 0, 0};
        copyRegion.dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copyRegion.dstOffset = {0, 0, 0};
        copyRegion.extent = {swapchainExtent_.width, swapchainExtent_.height, 1};
        vkCmdCopyImage(cmd, swapchainImages_[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
            blurSourceImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copyRegion);

        transitionImageLayoutCmd(cmd, blurSourceImage_,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
        transitionImageLayoutCmd(cmd, swapchainImages_[imageIndex],
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
            VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT);

        VkRenderPassBeginInfo hudRp2{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        hudRp2.renderPass = hudRenderPass_;
        hudRp2.framebuffer = hudFramebuffers_[imageIndex];
        hudRp2.renderArea = {{0, 0}, swapchainExtent_};
        hudRp2.clearValueCount = 0;
        hudRp2.pClearValues = nullptr;
        vkCmdBeginRenderPass(cmd, &hudRp2, VK_SUBPASS_CONTENTS_INLINE);

        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);

        UiBlurPushConstants blurPc{};
        blurPc.params = glm::vec4(
            1.0f / static_cast<float>(std::max(1u, swapchainExtent_.width)),
            1.0f / static_cast<float>(std::max(1u, swapchainExtent_.height)),
            3.2f, 0.35f);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, uiBlurPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, uiBlurPipelineLayout_, 0, 1, &uiBlurDescSet_, 0, nullptr);
        vkCmdPushConstants(cmd, uiBlurPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(blurPc), &blurPc);
        vkCmdDraw(cmd, 3, 1, 0, 0);

        if (pauseVisible) pauseMenu->renderInRenderPass(cmd, metrics);
        if (settingsVisible) settingsMenu->renderInRenderPass(cmd, metrics);

        vkCmdEndRenderPass(cmd);
    }

    prevViewProj_ = viewProj;
    hasPrevViewProj_ = true;

    vkEndCommandBuffer(cmd);
}

bool VulkanRenderer::drawFrame(
    const glm::mat4& viewProj, const glm::vec3& camPos,
    const glm::vec2& camAngularVel,
    const world::World& world, const world::FarWorld& farWorld,
    ui::DebugMetrics& metrics,
    const glm::vec4& highlightBlock,
    const world::EntityManager* entities)
{
    ++frameCounter_;
    collectRetiredBuffers(false);

    int fbW, fbH;
    glfwGetFramebufferSize(window_, &fbW, &fbH);
    if (fbW > 0 && fbH > 0 && (framebufferResized_ ||
        static_cast<uint32_t>(fbW) != swapchainExtent_.width ||
        static_cast<uint32_t>(fbH) != swapchainExtent_.height)) {
        framebufferResized_ = false;
        recreateSwapchain();
        createUiBlurResources();
    }

    vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX);
    processRetiredQuadRanges();
    processRetiredFarQuadRanges();

    uint32_t imageIndex;
    VkResult acquireRes = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, imageAvailableSemaphores_[currentFrame_], VK_NULL_HANDLE, &imageIndex);

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        createUiBlurResources();
        return false;
    }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error("Failed to acquire Swapchain image");

    const uint32_t worldQuads = static_cast<uint32_t>(world.totalQuadCount());
    metrics.visibleChunks = static_cast<uint32_t>(world.totalChunkCount());
    metrics.totalChunks = totalChunks_;
    metrics.renderedQuads = worldQuads;
    metrics.totalWorldQuads = worldQuads;
    metrics.renderedTriangles = worldQuads * 2u;
    metrics.renderedVertices = worldQuads * 6u;
    metrics.drawCalls = (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) ? 2u : 0u;

    buildItemVertices(entities);

    vkResetFences(device_, 1, &inFlightFences_[currentFrame_]);
    vkResetCommandBuffer(commandBuffers_[currentFrame_], 0);
    recordCommandBuffer(commandBuffers_[currentFrame_], imageIndex, viewProj, camPos, camAngularVel, highlightBlock, world.pendingUpdates(), farWorld.pendingUpdates(), farWorld.activeColumnCount(), metrics);

    VkSemaphore waitSemaphores[] = {imageAvailableSemaphores_[currentFrame_]};
    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSemaphore signalSemaphores[] = {renderFinishedSemaphores_[currentFrame_]};

    VkSubmitInfo submitInfo{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffers_[currentFrame_];
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;
    vkQueueSubmit(graphicsQueue_, 1, &submitInfo, inFlightFences_[currentFrame_]);
    ++submitCounter_;

    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;
    VkResult presentRes = vkQueuePresentKHR(graphicsQueue_, &presentInfo);

    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_ERROR_SURFACE_LOST_KHR
        || presentRes == VK_SUBOPTIMAL_KHR || framebufferResized_) {
        framebufferResized_ = false;
        recreateSwapchain();
        createUiBlurResources();
    }

    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;
    return true;
}

}
