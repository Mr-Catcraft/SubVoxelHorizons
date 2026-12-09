#include "core/vulkan.hpp"

#include <algorithm>
#include <cstring>
#include <iostream>

namespace core {

void VulkanRenderer::createPersistentBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory, void** mappedPtr) const {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateBuffer(device_, &bi, nullptr, &buffer);

    VkMemoryRequirements req; vkGetBufferMemoryRequirements(device_, buffer, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    vkAllocateMemory(device_, &ai, nullptr, &memory);
    vkBindBufferMemory(device_, buffer, memory, 0);
    vkMapMemory(device_, memory, 0, VK_WHOLE_SIZE, 0, mappedPtr);
}

void VulkanRenderer::collectRetiredBuffers(bool forceAll) {
    for (auto it = retiredBuffers_.begin(); it != retiredBuffers_.end();) {
        if (forceAll || (frameCounter_ >= it->retireFrame + MAX_FRAMES_IN_FLIGHT + 1)) {
            if (it->mapped) vkUnmapMemory(device_, it->memory);
            if (it->buffer) vkDestroyBuffer(device_, it->buffer, nullptr);
            if (it->memory) vkFreeMemory(device_, it->memory, nullptr);
            it = retiredBuffers_.erase(it);
        } else ++it;
    }
}

void VulkanRenderer::destroyAllWorldBuffers() {
    collectRetiredBuffers(true);
    if (materialUboMapped_) vkUnmapMemory(device_, materialUboMemory_);
    if (materialUbo_) vkDestroyBuffer(device_, materialUbo_, nullptr);
    if (materialUboMemory_) vkFreeMemory(device_, materialUboMemory_, nullptr);
    if (chunkInfoSsboMapped_) vkUnmapMemory(device_, chunkInfoSsboMemory_);
    if (chunkInfoSsbo_) vkDestroyBuffer(device_, chunkInfoSsbo_, nullptr);
    if (chunkInfoSsboMemory_) vkFreeMemory(device_, chunkInfoSsboMemory_, nullptr);
    if (indirectBufferMapped_) vkUnmapMemory(device_, indirectBufferMemory_);
    if (indirectBuffer_) vkDestroyBuffer(device_, indirectBuffer_, nullptr);
    if (indirectBufferMemory_) vkFreeMemory(device_, indirectBufferMemory_, nullptr);
    if (quadSsboMapped_) vkUnmapMemory(device_, quadSsboMemory_);
    if (quadSsbo_) vkDestroyBuffer(device_, quadSsbo_, nullptr);
    if (quadSsboMemory_) vkFreeMemory(device_, quadSsboMemory_, nullptr);
    quadSsboCapacityBytes_ = 0; totalUploadedQuads_ = 0; totalChunks_ = 0;
}

void VulkanRenderer::destroyHiZResources() {
    if (hizView_) { vkDestroyImageView(device_, hizView_, nullptr); hizView_ = VK_NULL_HANDLE; }
    if (hizImage_) { vkDestroyImage(device_, hizImage_, nullptr); hizImage_ = VK_NULL_HANDLE; }
    if (hizImageMemory_) { vkFreeMemory(device_, hizImageMemory_, nullptr); hizImageMemory_ = VK_NULL_HANDLE; }
    if (hizSampler_) { vkDestroySampler(device_, hizSampler_, nullptr); hizSampler_ = VK_NULL_HANDLE; }
}

void VulkanRenderer::ensureQuadSsbo(VkDeviceSize requiredBytes) {
    const VkDeviceSize safeBytes = std::max<VkDeviceSize>(requiredBytes, sizeof(uint64_t));
    if (quadSsbo_ != VK_NULL_HANDLE && quadSsboCapacityBytes_ >= safeBytes) return;

    if (quadSsbo_ != VK_NULL_HANDLE) {
        retiredBuffers_.push_back({quadSsbo_, quadSsboMemory_, quadSsboMapped_, frameCounter_});
        quadSsbo_ = VK_NULL_HANDLE; quadSsboMemory_ = VK_NULL_HANDLE; quadSsboMapped_ = nullptr;
    }

    const VkDeviceSize allocSize = std::max<VkDeviceSize>(safeBytes * 2, 1024ULL * 1024ULL);
    createPersistentBuffer(allocSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, quadSsbo_, quadSsboMemory_, &quadSsboMapped_);
    quadSsboCapacityBytes_ = allocSize;

    VkDescriptorBufferInfo ssboInfo{quadSsbo_, 0, VK_WHOLE_SIZE};
    VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
    write.dstSet = worldDescSet_; write.dstBinding = 0; write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.descriptorCount = 1; write.pBufferInfo = &ssboInfo;
    vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
}

void VulkanRenderer::ensureChunkBuffers(uint32_t chunkCount) {
    const VkDeviceSize infoSize = static_cast<VkDeviceSize>(chunkCount) * sizeof(world::ChunkGPUInfo);
    const VkDeviceSize indirectSize = static_cast<VkDeviceSize>(chunkCount) * sizeof(VkDrawIndirectCommand);

    if (chunkInfoSsbo_ == VK_NULL_HANDLE) {
        const VkDeviceSize infoAlloc = std::max<VkDeviceSize>(infoSize, 1024);
        const VkDeviceSize indirectAlloc = std::max<VkDeviceSize>(indirectSize, 1024);

        createPersistentBuffer(infoAlloc,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            chunkInfoSsbo_, chunkInfoSsboMemory_, &chunkInfoSsboMapped_);
        createPersistentBuffer(indirectAlloc,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            indirectBuffer_, indirectBufferMemory_, &indirectBufferMapped_);

        std::memset(chunkInfoSsboMapped_, 0, static_cast<size_t>(infoAlloc));
        std::memset(indirectBufferMapped_, 0, static_cast<size_t>(indirectAlloc));

        VkDescriptorBufferInfo chunkInfoDesc{chunkInfoSsbo_, 0, VK_WHOLE_SIZE};
        VkDescriptorBufferInfo indirectDesc{indirectBuffer_, 0, VK_WHOLE_SIZE};

        VkWriteDescriptorSet writes[3]{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = computeDescSet_; writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[0].descriptorCount = 1; writes[0].pBufferInfo = &chunkInfoDesc;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = computeDescSet_; writes[1].dstBinding = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[1].descriptorCount = 1; writes[1].pBufferInfo = &indirectDesc;

        writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[2].dstSet = worldDescSet_; writes[2].dstBinding = 2;
        writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        writes[2].descriptorCount = 1; writes[2].pBufferInfo = &chunkInfoDesc;

        vkUpdateDescriptorSets(device_, 3, writes, 0, nullptr);

        VkDescriptorImageInfo hizInfo{hizSampler_, hizView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writeHiz{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writeHiz.dstSet = computeDescSet_; writeHiz.dstBinding = 2;
        writeHiz.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writeHiz.descriptorCount = 1; writeHiz.pImageInfo = &hizInfo;
        vkUpdateDescriptorSets(device_, 1, &writeHiz, 0, nullptr);
    }
}

void VulkanRenderer::updateMaterialTable() {
    if (materialUbo_ == VK_NULL_HANDLE) {
        createPersistentBuffer(sizeof(MaterialTableUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, materialUbo_, materialUboMemory_, &materialUboMapped_);
        VkDescriptorBufferInfo uboInfo{materialUbo_, 0, sizeof(MaterialTableUbo)};
        VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        write.dstSet = worldDescSet_; write.dstBinding = 1; write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        write.descriptorCount = 1; write.pBufferInfo = &uboInfo;
        vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
    }
    MaterialTableUbo table{};
    for (auto& c : table.colors) c = glm::vec4(0.80f, 0.80f, 0.80f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Grass)]     = glm::vec4(0.28f, 0.78f, 0.32f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Dirt)]      = glm::vec4(0.55f, 0.36f, 0.20f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Stone)]     = glm::vec4(0.52f, 0.54f, 0.58f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Glowstone)] = glm::vec4(1.00f, 0.86f, 0.42f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Sand)]      = glm::vec4(0.86f, 0.80f, 0.55f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Water)]     = glm::vec4(0.20f, 0.40f, 0.75f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Snow)]      = glm::vec4(0.95f, 0.95f, 0.98f, 1.0f);
    std::memcpy(materialUboMapped_, &table, sizeof(MaterialTableUbo));
}

void VulkanRenderer::uploadWorldQuads(const world::World& world) {
    totalChunks_ = world.slotCapacity();
    if (totalChunks_ == 0) return;

    const VkDeviceSize quadBytes =
        static_cast<VkDeviceSize>(totalChunks_) *
        world::World::QUAD_SLOT_CAPACITY * sizeof(uint64_t);
    ensureQuadSsbo(quadBytes);
    ensureChunkBuffers(totalChunks_);

    std::cout << "[Vulkan] Allocated " << totalChunks_ << " chunk slots ("
              << quadBytes / (1024 * 1024) << " MB quads SSBO)" << std::endl;
}

void VulkanRenderer::createCommandPoolAndBuffers() {
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_);

    commandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = commandPool_;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    vkAllocateCommandBuffers(device_, &ai, commandBuffers_.data());
}

void VulkanRenderer::createSyncObjects() {
    imageAvailableSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    renderFinishedSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    inFlightFences_.resize(MAX_FRAMES_IN_FLIGHT);

    VkSemaphoreCreateInfo semInfo{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        vkCreateSemaphore(device_, &semInfo, nullptr, &imageAvailableSemaphores_[i]);
        vkCreateSemaphore(device_, &semInfo, nullptr, &renderFinishedSemaphores_[i]);
        vkCreateFence(device_, &fenceInfo, nullptr, &inFlightFences_[i]);
    }
}

} // namespace core
