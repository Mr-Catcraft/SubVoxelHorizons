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

void VulkanRenderer::createDeviceLocalBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory) const {
    VkBufferCreateInfo bi{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bi.size = size; bi.usage = usage; bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateBuffer(device_, &bi, nullptr, &buffer);

    VkMemoryRequirements req; vkGetBufferMemoryRequirements(device_, buffer, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(device_, &ai, nullptr, &memory);
    vkBindBufferMemory(device_, buffer, memory, 0);
}

void VulkanRenderer::copyBuffer(VkBuffer src, VkBuffer dst, VkDeviceSize bytes) {
    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbai.commandPool = commandPool_;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device_, &cbai, &cmd);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);
    VkBufferCopy region{0, 0, bytes};
    vkCmdCopyBuffer(cmd, src, dst, 1, &region);
    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    vkCreateFence(device_, &fci, nullptr, &fence);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    vkQueueSubmit(graphicsQueue_, 1, &submit, fence);
    vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    vkDestroyFence(device_, fence, nullptr);
    vkFreeCommandBuffers(device_, commandPool_, 1, &cmd);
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

    voxelVolume_.destroy();
    voxelWorld_ = nullptr;

    if (materialUboMapped_) vkUnmapMemory(device_, materialUboMemory_);
    if (materialUbo_) vkDestroyBuffer(device_, materialUbo_, nullptr);
    if (materialUboMemory_) vkFreeMemory(device_, materialUboMemory_, nullptr);

    if (chunkInfoSsboMapped_) vkUnmapMemory(device_, chunkInfoSsboMemory_);
    if (chunkInfoSsbo_) vkDestroyBuffer(device_, chunkInfoSsbo_, nullptr);
    if (chunkInfoSsboMemory_) vkFreeMemory(device_, chunkInfoSsboMemory_, nullptr);

    if (indirectBufferMapped_) vkUnmapMemory(device_, indirectBufferMemory_);
    if (indirectBuffer_) vkDestroyBuffer(device_, indirectBuffer_, nullptr);
    if (indirectBufferMemory_) vkFreeMemory(device_, indirectBufferMemory_, nullptr);

    if (drawCountBufferMapped_) vkUnmapMemory(device_, drawCountBufferMemory_);
    if (drawCountBuffer_) vkDestroyBuffer(device_, drawCountBuffer_, nullptr);
    if (drawCountBufferMemory_) vkFreeMemory(device_, drawCountBufferMemory_, nullptr);

    if (quadStagingMapped_) vkUnmapMemory(device_, quadStagingMemory_);
    if (quadStaging_) vkDestroyBuffer(device_, quadStaging_, nullptr);
    if (quadStagingMemory_) vkFreeMemory(device_, quadStagingMemory_, nullptr);

    if (quadSsbo_) vkDestroyBuffer(device_, quadSsbo_, nullptr);
    if (quadSsboMemory_) vkFreeMemory(device_, quadSsboMemory_, nullptr);

    quadStagingFrameBytes_ = 0;
    quadStagingCapacityBytes_ = 0;
    quadSsboCapacityBytes_ = 0;
    quadArenaCapacityQuads_ = 0;
    quadFreeRanges_.clear();
    slotQuadRanges_.clear();
    retiredQuadRanges_.clear();
    chunkInfoCpu_.clear();
    chunkInfoFrameBytes_ = 0;
    chunkInfoDataBytes_ = 0;
    indirectFrameBytes_ = 0;
    indirectDataBytes_ = 0;
    drawCountFrameBytes_ = 0;
    drawCountDataBytes_ = 0;
    totalChunks_ = 0;
}

void VulkanRenderer::destroyHiZResources() {
    for (auto v : hizMipViews_) if (v) vkDestroyImageView(device_, v, nullptr);
    hizMipViews_.clear();
    hizDownsampleDescSets_.clear();
    if (hizSamplerView_) { vkDestroyImageView(device_, hizSamplerView_, nullptr); hizSamplerView_ = VK_NULL_HANDLE; }
    if (hizImage_) { vkDestroyImage(device_, hizImage_, nullptr); hizImage_ = VK_NULL_HANDLE; }
    if (hizImageMemory_) { vkFreeMemory(device_, hizImageMemory_, nullptr); hizImageMemory_ = VK_NULL_HANDLE; }
    if (hizSampler_) { vkDestroySampler(device_, hizSampler_, nullptr); hizSampler_ = VK_NULL_HANDLE; }
}

void VulkanRenderer::updateWorldDescriptors() {
    if (voxelVolume_.buffer() == VK_NULL_HANDLE) {
        voxelVolume_.create(device_, physicalDevice_, MAX_FRAMES_IN_FLIGHT);
    }

    std::vector<VkDescriptorBufferInfo> quadInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> matInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> chunkInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> voxelInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(MAX_FRAMES_IN_FLIGHT * 4);

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VkDescriptorSet set = worldDescSets_[f];

        if (quadSsbo_ != VK_NULL_HANDLE) {
            quadInfos[f] = {quadSsbo_, 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 0; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &quadInfos[f];
            writes.push_back(w);
        }

        if (materialUbo_ != VK_NULL_HANDLE) {
            matInfos[f] = {materialUbo_, 0, sizeof(MaterialTableUbo)};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &matInfos[f];
            writes.push_back(w);
        }

        if (chunkInfoSsbo_ != VK_NULL_HANDLE) {
            chunkInfos[f] = {chunkInfoSsbo_, f * chunkInfoFrameBytes_, chunkInfoDataBytes_};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 2; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &chunkInfos[f];
            writes.push_back(w);
        }

        voxelInfos[f] = {voxelVolume_.buffer(), 0, VK_WHOLE_SIZE};
        VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w.dstSet = set; w.dstBinding = 3; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w.descriptorCount = 1; w.pBufferInfo = &voxelInfos[f];
        writes.push_back(w);
    }

    if (!writes.empty()) {
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
}

void VulkanRenderer::ensureQuadArena(uint32_t requiredQuads) {
    if (quadSsbo_ != VK_NULL_HANDLE && quadArenaCapacityQuads_ >= requiredQuads) return;

    uint32_t newCap = quadArenaCapacityQuads_ ? quadArenaCapacityQuads_ : (1u << 22);
    while (newCap < requiredQuads) newCap *= 2;

    if (quadSsbo_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);

    VkBuffer newBuffer = VK_NULL_HANDLE;
    VkDeviceMemory newMemory = VK_NULL_HANDLE;
    createDeviceLocalBuffer(static_cast<VkDeviceSize>(newCap) * sizeof(uint64_t),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        newBuffer, newMemory);

    if (quadSsbo_ != VK_NULL_HANDLE) {
        copyBuffer(quadSsbo_, newBuffer, quadSsboCapacityBytes_);
        vkDestroyBuffer(device_, quadSsbo_, nullptr);
        vkFreeMemory(device_, quadSsboMemory_, nullptr);
        quadFreeRanges_.push_back({quadArenaCapacityQuads_, newCap - quadArenaCapacityQuads_});
    } else {
        quadFreeRanges_.push_back({0, newCap});
    }

    quadSsbo_ = newBuffer;
    quadSsboMemory_ = newMemory;
    quadArenaCapacityQuads_ = newCap;
    quadSsboCapacityBytes_ = static_cast<VkDeviceSize>(newCap) * sizeof(uint64_t);
    updateWorldDescriptors();
}

void VulkanRenderer::ensureQuadStaging(VkDeviceSize perFrameBytes) {
    const VkDeviceSize minFrameBytes = 4ull * 1024ull * 1024ull;
    if (perFrameBytes < minFrameBytes) perFrameBytes = minFrameBytes;
    if (quadStaging_ != VK_NULL_HANDLE && quadStagingFrameBytes_ >= perFrameBytes) return;

    if (quadStaging_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        vkUnmapMemory(device_, quadStagingMemory_);
        vkDestroyBuffer(device_, quadStaging_, nullptr);
        vkFreeMemory(device_, quadStagingMemory_, nullptr);
    }

    quadStagingFrameBytes_ = perFrameBytes;
    quadStagingCapacityBytes_ = perFrameBytes * MAX_FRAMES_IN_FLIGHT;
    createPersistentBuffer(quadStagingCapacityBytes_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        quadStaging_, quadStagingMemory_, &quadStagingMapped_);
}

bool VulkanRenderer::allocQuadRange(uint32_t count, uint32_t& offset) {
    if (count == 0) { offset = 0; return true; }

    for (size_t i = 0; i < quadFreeRanges_.size(); ++i) {
        auto& range = quadFreeRanges_[i];
        if (range.second >= count) {
            offset = range.first;
            range.first += count;
            range.second -= count;
            if (range.second == 0) quadFreeRanges_.erase(quadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }

    uint32_t newCap = quadArenaCapacityQuads_ ? quadArenaCapacityQuads_ * 2 : (1u << 20);
    while (newCap < quadArenaCapacityQuads_ + count) newCap *= 2;
    ensureQuadArena(newCap);

    for (size_t i = 0; i < quadFreeRanges_.size(); ++i) {
        auto& range = quadFreeRanges_[i];
        if (range.second >= count) {
            offset = range.first;
            range.first += count;
            range.second -= count;
            if (range.second == 0) quadFreeRanges_.erase(quadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }

    return false;
}

void VulkanRenderer::releaseQuadRange(uint32_t offset, uint32_t count) {
    if (count == 0) return;
    retiredQuadRanges_.push_back({offset, count, submitCounter_});
}

void VulkanRenderer::processRetiredQuadRanges() {
    for (size_t i = 0; i < retiredQuadRanges_.size();) {
        const auto& r = retiredQuadRanges_[i];
        if (submitCounter_ < r.retireFrame + MAX_FRAMES_IN_FLIGHT + 1) { ++i; continue; }

        uint32_t offset = r.offset;
        uint32_t count = r.count;
        size_t insertAt = 0;
        while (insertAt < quadFreeRanges_.size() && quadFreeRanges_[insertAt].first < offset) ++insertAt;
        quadFreeRanges_.insert(quadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt), {offset, count});

        if (insertAt + 1 < quadFreeRanges_.size()) {
            auto& cur = quadFreeRanges_[insertAt];
            auto& next = quadFreeRanges_[insertAt + 1];
            if (cur.first + cur.second == next.first) {
                cur.second += next.second;
                quadFreeRanges_.erase(quadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt + 1));
            }
        }

        if (insertAt > 0) {
            auto& prev = quadFreeRanges_[insertAt - 1];
            auto& cur = quadFreeRanges_[insertAt];
            if (prev.first + prev.second == cur.first) {
                prev.second += cur.second;
                quadFreeRanges_.erase(quadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt));
            }
        }

        retiredQuadRanges_.erase(retiredQuadRanges_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void VulkanRenderer::applyChunkUpdates(VkCommandBuffer cmd, const std::vector<world::ChunkMeshUpdate>& updates) {
    voxelVolume_.queue(updates);
    if (voxelWorld_) voxelVolume_.record(cmd, *voxelWorld_, currentFrame_);

    VkDeviceSize totalBytes = 0;
    for (const auto& upd : updates) {
        if (upd.mesh && !upd.mesh->quads.empty()) {
            totalBytes += static_cast<VkDeviceSize>(upd.mesh->quads.size()) * sizeof(uint64_t);
        }
    }

    if (totalBytes > 0) ensureQuadStaging(totalBytes);

    for (const auto& upd : updates) {
        const uint32_t slot = upd.slotIndex;
        if (slot >= chunkInfoCpu_.size()) continue;

        const QuadRange oldRange = slotQuadRanges_[slot];
        if (oldRange.count > 0) releaseQuadRange(oldRange.offset, oldRange.count);

        world::ChunkGPUInfo info{};
        info.offsetCount = glm::uvec4(0u);

        if (upd.mesh && !upd.mesh->quads.empty()) {
            const uint32_t count = static_cast<uint32_t>(upd.mesh->quads.size());
            uint32_t offset = 0;
            if (allocQuadRange(count, offset)) {
                info.offsetCount.x = offset;
                info.offsetCount.y = upd.mesh->waterOffset;
                info.offsetCount.z = upd.mesh->waterCount;
                info.aabbMin = glm::vec4(
                    static_cast<float>(upd.coord.x * world::CHUNK_SIZE_X),
                    static_cast<float>(upd.coord.y * world::CHUNK_SIZE_Y),
                    static_cast<float>(upd.coord.z * world::CHUNK_SIZE_Z), 0.0f);
                info.aabbMax = info.aabbMin + glm::vec4(
                    static_cast<float>(world::CHUNK_SIZE_X),
                    static_cast<float>(world::CHUNK_SIZE_Y),
                    static_cast<float>(world::CHUNK_SIZE_Z), 0.0f);
                slotQuadRanges_[slot] = {offset, count};
            } else {
                slotQuadRanges_[slot] = {0, 0};
            }
        } else {
            slotQuadRanges_[slot] = {0, 0};
        }

        chunkInfoCpu_[slot] = info;
    }

    if (!updates.empty()) {
        for (auto& d : chunkInfoDirty_) d = true;
    }
    if (!chunkInfoCpu_.empty() && chunkInfoDirty_[currentFrame_]) {
        std::memcpy(static_cast<uint8_t*>(chunkInfoSsboMapped_) + currentFrame_ * chunkInfoFrameBytes_,
            chunkInfoCpu_.data(), static_cast<size_t>(chunkInfoDataBytes_));
        chunkInfoDirty_[currentFrame_] = false;
    }

    if (totalBytes > 0 && quadStaging_ != VK_NULL_HANDLE && quadSsbo_ != VK_NULL_HANDLE) {
        VkMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
            0, 1, &toTransfer, 0, nullptr, 0, nullptr);

        quadCopies_.clear();
        VkDeviceSize stagingOffset = static_cast<VkDeviceSize>(currentFrame_) * quadStagingFrameBytes_;

        for (const auto& upd : updates) {
            if (!upd.mesh || upd.mesh->quads.empty()) continue;
            const uint32_t slot = upd.slotIndex;
            if (slot >= slotQuadRanges_.size()) continue;
            const QuadRange range = slotQuadRanges_[slot];
            if (range.count != static_cast<uint32_t>(upd.mesh->quads.size())) continue;

            const VkDeviceSize bytes = static_cast<VkDeviceSize>(range.count) * sizeof(uint64_t);
            std::memcpy(static_cast<uint8_t*>(quadStagingMapped_) + stagingOffset,
                upd.mesh->quads.data(), static_cast<size_t>(bytes));

            VkBufferCopy copy{};
            copy.srcOffset = stagingOffset;
            copy.dstOffset = static_cast<VkDeviceSize>(range.offset) * sizeof(uint64_t);
            copy.size = bytes;
            quadCopies_.push_back(copy);
            stagingOffset += bytes;
        }

        if (!quadCopies_.empty()) {
            vkCmdCopyBuffer(cmd, quadStaging_, quadSsbo_,
                static_cast<uint32_t>(quadCopies_.size()), quadCopies_.data());

            VkMemoryBarrier toVertex{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            toVertex.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toVertex.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
                0, 1, &toVertex, 0, nullptr, 0, nullptr);
        }
    }
}

void VulkanRenderer::ensureChunkBuffers(uint32_t chunkCount) {
    const VkDeviceSize infoBytes = static_cast<VkDeviceSize>(chunkCount) * sizeof(world::ChunkGPUInfo);
    const VkDeviceSize indirectBytes = static_cast<VkDeviceSize>(chunkCount) * 2 * sizeof(VkDrawIndirectCommand);
    const VkDeviceSize countBytes = 2 * sizeof(uint32_t);
    const VkDeviceSize align = bufferOffsetAlignment_ ? bufferOffsetAlignment_ : 1;
    const VkDeviceSize infoStride = (infoBytes + align - 1) / align * align;
    const VkDeviceSize indirectStride = (indirectBytes + align - 1) / align * align;
    const VkDeviceSize countStride = (countBytes + align - 1) / align * align;

    if (chunkInfoSsbo_ != VK_NULL_HANDLE &&
        chunkInfoFrameBytes_ == infoStride &&
        chunkInfoDataBytes_ == infoBytes &&
        indirectFrameBytes_ == indirectStride &&
        indirectDataBytes_ == indirectBytes &&
        drawCountFrameBytes_ == countStride &&
        drawCountDataBytes_ == countBytes &&
        totalChunks_ == chunkCount) {
        return;
    }

    if (chunkInfoSsbo_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        vkUnmapMemory(device_, chunkInfoSsboMemory_);
        vkDestroyBuffer(device_, chunkInfoSsbo_, nullptr);
        vkFreeMemory(device_, chunkInfoSsboMemory_, nullptr);
        vkUnmapMemory(device_, indirectBufferMemory_);
        vkDestroyBuffer(device_, indirectBuffer_, nullptr);
        vkFreeMemory(device_, indirectBufferMemory_, nullptr);
        vkUnmapMemory(device_, drawCountBufferMemory_);
        vkDestroyBuffer(device_, drawCountBuffer_, nullptr);
        vkFreeMemory(device_, drawCountBufferMemory_, nullptr);
        chunkInfoSsbo_ = VK_NULL_HANDLE;
        indirectBuffer_ = VK_NULL_HANDLE;
        drawCountBuffer_ = VK_NULL_HANDLE;
    }

    chunkInfoFrameBytes_ = infoStride;
    chunkInfoDataBytes_ = infoBytes;
    indirectFrameBytes_ = indirectStride;
    indirectDataBytes_ = indirectBytes;
    drawCountFrameBytes_ = countStride;
    drawCountDataBytes_ = countBytes;

    createPersistentBuffer(infoStride * MAX_FRAMES_IN_FLIGHT,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        chunkInfoSsbo_, chunkInfoSsboMemory_, &chunkInfoSsboMapped_);
    createPersistentBuffer(indirectStride * MAX_FRAMES_IN_FLIGHT,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
        indirectBuffer_, indirectBufferMemory_, &indirectBufferMapped_);
    createPersistentBuffer(countStride * MAX_FRAMES_IN_FLIGHT,
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
        drawCountBuffer_, drawCountBufferMemory_, &drawCountBufferMapped_);

    std::memset(chunkInfoSsboMapped_, 0, static_cast<size_t>(infoStride * MAX_FRAMES_IN_FLIGHT));
    std::memset(indirectBufferMapped_, 0, static_cast<size_t>(indirectStride * MAX_FRAMES_IN_FLIGHT));
    std::memset(drawCountBufferMapped_, 0, static_cast<size_t>(countStride * MAX_FRAMES_IN_FLIGHT));

    chunkInfoCpu_.assign(chunkCount, world::ChunkGPUInfo{});
    slotQuadRanges_.assign(chunkCount, QuadRange{});
    totalChunks_ = chunkCount;

    updateWorldDescriptors();

    std::vector<VkDescriptorBufferInfo> chunkInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> indirectInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> countInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorImageInfo> hizInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkWriteDescriptorSet> writes;
    writes.reserve(MAX_FRAMES_IN_FLIGHT * 4);

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VkDescriptorSet set = computeDescSets_[f];
        chunkInfos[f] = {chunkInfoSsbo_, f * chunkInfoFrameBytes_, chunkInfoDataBytes_};
        indirectInfos[f] = {indirectBuffer_, f * indirectFrameBytes_, indirectDataBytes_};
        countInfos[f] = {drawCountBuffer_, f * drawCountFrameBytes_, drawCountDataBytes_};

        VkWriteDescriptorSet w0{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w0.dstSet = set; w0.dstBinding = 0; w0.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w0.descriptorCount = 1; w0.pBufferInfo = &chunkInfos[f];
        writes.push_back(w0);

        VkWriteDescriptorSet w1{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w1.dstSet = set; w1.dstBinding = 1; w1.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w1.descriptorCount = 1; w1.pBufferInfo = &indirectInfos[f];
        writes.push_back(w1);

        VkWriteDescriptorSet w3{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        w3.dstSet = set; w3.dstBinding = 3; w3.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        w3.descriptorCount = 1; w3.pBufferInfo = &countInfos[f];
        writes.push_back(w3);

        if (hizSamplerView_ != VK_NULL_HANDLE) {
            hizInfos[f] = {hizSampler_, hizSamplerView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w2{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w2.dstSet = set; w2.dstBinding = 2; w2.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w2.descriptorCount = 1; w2.pImageInfo = &hizInfos[f];
            writes.push_back(w2);
        }
    }

    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void VulkanRenderer::updateMaterialTable() {
    if (materialUbo_ == VK_NULL_HANDLE) {
        createPersistentBuffer(sizeof(MaterialTableUbo), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, materialUbo_, materialUboMemory_, &materialUboMapped_);
        updateWorldDescriptors();
        updateFarDescriptors();
    }

    MaterialTableUbo table{};
    for (auto& c : table.colors) c = glm::vec4(0.80f, 0.80f, 0.80f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Grass)] = glm::vec4(0.28f, 0.78f, 0.32f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Dirt)] = glm::vec4(0.55f, 0.36f, 0.20f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Stone)] = glm::vec4(0.52f, 0.54f, 0.58f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Glowstone)] = glm::vec4(1.00f, 0.86f, 0.42f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Sand)] = glm::vec4(0.86f, 0.80f, 0.55f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Water)] = glm::vec4(0.20f, 0.40f, 0.75f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Snow)] = glm::vec4(0.95f, 0.95f, 0.98f, 1.0f);

    std::memcpy(materialUboMapped_, &table, sizeof(MaterialTableUbo));
}

void VulkanRenderer::uploadWorldQuads(const world::World& world) {
    voxelWorld_ = &world;

    const uint32_t capacity = world.slotCapacity();
    if (capacity == 0) return;

    ensureQuadArena(1u << 22);
    ensureChunkBuffers(capacity);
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

void VulkanRenderer::createBloomResources() {
    const VkFormat hdrFormat = VK_FORMAT_R16G16B16A16_SFLOAT;
    bloomExtent_ = {
        std::max(1u, swapchainExtent_.width / 2),
        std::max(1u, swapchainExtent_.height / 2)
    };
    bloomMipCount_ = 1;
    {
        uint32_t w = bloomExtent_.width;
        uint32_t h = bloomExtent_.height;
        while ((w > 1 || h > 1) && bloomMipCount_ < 4) {
            w = std::max(1u, w / 2);
            h = std::max(1u, h / 2);
            ++bloomMipCount_;
        }
    }

    bloomImages_.assign(MAX_FRAMES_IN_FLIGHT, {});
    bloomMemories_.assign(MAX_FRAMES_IN_FLIGHT, {});
    bloomViews_.assign(MAX_FRAMES_IN_FLIGHT, {});

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        bloomImages_[f].resize(bloomMipCount_, VK_NULL_HANDLE);
        bloomMemories_[f].resize(bloomMipCount_, VK_NULL_HANDLE);
        bloomViews_[f].resize(bloomMipCount_, VK_NULL_HANDLE);

        for (uint32_t mip = 0; mip < bloomMipCount_; ++mip) {
            VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
            imgInfo.imageType = VK_IMAGE_TYPE_2D;
            imgInfo.extent = {std::max(1u, bloomExtent_.width >> mip), std::max(1u, bloomExtent_.height >> mip), 1};
            imgInfo.mipLevels = 1;
            imgInfo.arrayLayers = 1;
            imgInfo.format = hdrFormat;
            imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
            imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            imgInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
            imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            vkCreateImage(device_, &imgInfo, nullptr, &bloomImages_[f][mip]);

            VkMemoryRequirements memReq; vkGetImageMemoryRequirements(device_, bloomImages_[f][mip], &memReq);
            VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            ai.allocationSize = memReq.size;
            ai.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            vkAllocateMemory(device_, &ai, nullptr, &bloomMemories_[f][mip]);
            vkBindImageMemory(device_, bloomImages_[f][mip], bloomMemories_[f][mip], 0);

            VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            vi.image = bloomImages_[f][mip];
            vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
            vi.format = hdrFormat;
            vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            vkCreateImageView(device_, &vi, nullptr, &bloomViews_[f][mip]);
        }
    }

    {
        VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
        cbai.commandPool = commandPool_;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = 1;
        VkCommandBuffer cmd;
        vkAllocateCommandBuffers(device_, &cbai, &cmd);

        VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(cmd, &bi);

        for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
            for (uint32_t mip = 0; mip < bloomMipCount_; ++mip) {
                VkImageMemoryBarrier b{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
                b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
                b.newLayout = VK_IMAGE_LAYOUT_GENERAL;
                b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
                b.image = bloomImages_[f][mip];
                b.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
                b.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
                vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                    0, 0, nullptr, 0, nullptr, 1, &b);
            }
        }

        vkEndCommandBuffer(cmd);

        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        VkFence fence;
        vkCreateFence(device_, &fci, nullptr, &fence);
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &cmd;
        vkQueueSubmit(graphicsQueue_, 1, &submit, fence);
        vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
        vkDestroyFence(device_, fence, nullptr);
        vkFreeCommandBuffers(device_, commandPool_, 1, &cmd);
    }

    if (bloomSampler_ == VK_NULL_HANDLE) {
        VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
        si.magFilter = VK_FILTER_LINEAR;
        si.minFilter = VK_FILTER_LINEAR;
        si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        si.maxLod = 0.0f;
        vkCreateSampler(device_, &si, nullptr, &bloomSampler_);
    }

    vkResetDescriptorPool(device_, bloomDescPool_, 0);
    bloomDownDescSets_.assign(MAX_FRAMES_IN_FLIGHT, {});
    bloomUpDescSets_.assign(MAX_FRAMES_IN_FLIGHT, {});

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        const uint32_t downCount = bloomMipCount_;
        const uint32_t upCount = bloomMipCount_ > 1 ? bloomMipCount_ - 1 : 0;

        bloomDownDescSets_[f].resize(downCount);
        if (downCount > 0) {
            std::vector<VkDescriptorSetLayout> layouts(downCount, bloomDescLayout_);
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = bloomDescPool_;
            ai.descriptorSetCount = downCount;
            ai.pSetLayouts = layouts.data();
            vkAllocateDescriptorSets(device_, &ai, bloomDownDescSets_[f].data());
        }

        if (upCount > 0) {
            bloomUpDescSets_[f].resize(upCount);
            std::vector<VkDescriptorSetLayout> layouts(upCount, bloomDescLayout_);
            VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
            ai.descriptorPool = bloomDescPool_;
            ai.descriptorSetCount = upCount;
            ai.pSetLayouts = layouts.data();
            vkAllocateDescriptorSets(device_, &ai, bloomUpDescSets_[f].data());
        }

        for (uint32_t mip = 0; mip < bloomMipCount_; ++mip) {
            VkDescriptorImageInfo src = (mip == 0)
                ? VkDescriptorImageInfo{hdrSampler_, hdrResolveViews_[f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}
                : VkDescriptorImageInfo{bloomSampler_, bloomViews_[f][mip - 1], VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo dst{VK_NULL_HANDLE, bloomViews_[f][mip], VK_IMAGE_LAYOUT_GENERAL};

            VkWriteDescriptorSet w[2]{};
            w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[0].dstSet = bloomDownDescSets_[f][mip];
            w[0].dstBinding = 0;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[0].descriptorCount = 1;
            w[0].pImageInfo = &src;
            w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[1].dstSet = bloomDownDescSets_[f][mip];
            w[1].dstBinding = 1;
            w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[1].descriptorCount = 1;
            w[1].pImageInfo = &dst;
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
        }

        for (uint32_t i = 1; i < bloomMipCount_; ++i) {
            VkDescriptorImageInfo src{bloomSampler_, bloomViews_[f][i], VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo dst{VK_NULL_HANDLE, bloomViews_[f][i - 1], VK_IMAGE_LAYOUT_GENERAL};

            VkWriteDescriptorSet w[2]{};
            w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[0].dstSet = bloomUpDescSets_[f][i - 1];
            w[0].dstBinding = 0;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w[0].descriptorCount = 1;
            w[0].pImageInfo = &src;
            w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w[1].dstSet = bloomUpDescSets_[f][i - 1];
            w[1].dstBinding = 1;
            w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
            w[1].descriptorCount = 1;
            w[1].pImageInfo = &dst;
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
        }
    }

    updatePostDescriptors();
}

void VulkanRenderer::destroyBloomResources() {
    for (size_t f = 0; f < bloomViews_.size(); ++f) {
        for (size_t mip = 0; mip < bloomViews_[f].size(); ++mip) {
            if (bloomViews_[f][mip]) vkDestroyImageView(device_, bloomViews_[f][mip], nullptr);
            if (bloomImages_[f][mip]) vkDestroyImage(device_, bloomImages_[f][mip], nullptr);
            if (bloomMemories_[f][mip]) vkFreeMemory(device_, bloomMemories_[f][mip], nullptr);
        }
    }
    bloomViews_.clear();
    bloomImages_.clear();
    bloomMemories_.clear();
    bloomDownDescSets_.clear();
    bloomUpDescSets_.clear();
    bloomMipCount_ = 0;
}

void VulkanRenderer::updatePostDescriptors() {
    if (postDescSets_.empty() || hdrResolveViews_.empty() || bloomViews_.empty()) return;

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        VkDescriptorImageInfo hdrInfo{hdrSampler_, hdrResolveViews_[f], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo bloomInfo{bloomSampler_, bloomViews_[f][0], VK_IMAGE_LAYOUT_GENERAL};

        VkWriteDescriptorSet w[2]{};
        w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[0].dstSet = postDescSets_[f];
        w[0].dstBinding = 0;
        w[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[0].descriptorCount = 1;
        w[0].pImageInfo = &hdrInfo;
        w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        w[1].dstSet = postDescSets_[f];
        w[1].dstBinding = 1;
        w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        w[1].descriptorCount = 1;
        w[1].pImageInfo = &bloomInfo;
        vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
    }
}

void VulkanRenderer::createHiZResources() {
    hizWidth_  = std::max(1u, swapchainExtent_.width  / 4);
    hizHeight_ = std::max(1u, swapchainExtent_.height / 4);
    hizMipCount_ = 1;
    for (uint32_t w = hizWidth_, h = hizHeight_; w > 1 || h > 1; ) {
        w = std::max(1u, w >> 1);
        h = std::max(1u, h >> 1);
        ++hizMipCount_;
    }

    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R32_SFLOAT;
    imgInfo.extent = {hizWidth_, hizHeight_, 1};
    imgInfo.mipLevels = hizMipCount_;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    vkCreateImage(device_, &imgInfo, nullptr, &hizImage_);

    VkMemoryRequirements req; vkGetImageMemoryRequirements(device_, hizImage_, &req);
    VkMemoryAllocateInfo ai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    ai.allocationSize = req.size;
    ai.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(device_, &ai, nullptr, &hizImageMemory_);
    vkBindImageMemory(device_, hizImage_, hizImageMemory_, 0);

    hizMipViews_.resize(hizMipCount_);
    for (uint32_t i = 0; i < hizMipCount_; ++i) {
        VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
        vi.image = hizImage_; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_R32_SFLOAT;
        vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, i, 1, 0, 1};
        vkCreateImageView(device_, &vi, nullptr, &hizMipViews_[i]);
    }

    VkImageViewCreateInfo svi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    svi.image = hizImage_; svi.viewType = VK_IMAGE_VIEW_TYPE_2D; svi.format = VK_FORMAT_R32_SFLOAT;
    svi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    vkCreateImageView(device_, &svi, nullptr, &hizSamplerView_);

    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    si.maxLod = VK_LOD_CLAMP_NONE;
    vkCreateSampler(device_, &si, nullptr, &hizSampler_);

    if (!computeDescSets_.empty()) {
        std::vector<VkDescriptorImageInfo> hizInfos(MAX_FRAMES_IN_FLIGHT);
        std::vector<VkWriteDescriptorSet> writes(MAX_FRAMES_IN_FLIGHT);
        for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
            hizInfos[f] = {hizSampler_, hizSamplerView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[f] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[f].dstSet = computeDescSets_[f];
            writes[f].dstBinding = 2;
            writes[f].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[f].descriptorCount = 1;
            writes[f].pImageInfo = &hizInfos[f];
        }
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }

    if (!farComputeDescSets_.empty()) {
        std::vector<VkDescriptorImageInfo> hizInfos(MAX_FRAMES_IN_FLIGHT);
        std::vector<VkWriteDescriptorSet> writes(MAX_FRAMES_IN_FLIGHT);
        for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
            hizInfos[f] = {hizSampler_, hizSamplerView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            writes[f] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            writes[f].dstSet = farComputeDescSets_[f];
            writes[f].dstBinding = 2;
            writes[f].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            writes[f].descriptorCount = 1;
            writes[f].pImageInfo = &hizInfos[f];
        }
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }

    if (hizBuildDescSet_ != VK_NULL_HANDLE) {
        VkDescriptorImageInfo depthInfo{hizSampler_, depthImageView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkDescriptorImageInfo hizBuildDst{VK_NULL_HANDLE, hizMipViews_[0], VK_IMAGE_LAYOUT_GENERAL};

        VkWriteDescriptorSet wb[2]{};
        wb[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; wb[0].dstSet = hizBuildDescSet_; wb[0].dstBinding = 0;
        wb[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; wb[0].descriptorCount = 1; wb[0].pImageInfo = &depthInfo;
        wb[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; wb[1].dstSet = hizBuildDescSet_; wb[1].dstBinding = 1;
        wb[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; wb[1].descriptorCount = 1; wb[1].pImageInfo = &hizBuildDst;
        vkUpdateDescriptorSets(device_, 2, wb, 0, nullptr);
    }

    vkResetDescriptorPool(device_, hizDownsampleDescPool_, 0);
    hizDownsampleDescSets_.clear();

    if (hizMipCount_ > 1) {
        std::vector<VkDescriptorSetLayout> layouts(hizMipCount_ - 1, hizDownsampleDescLayout_);
        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsai.descriptorPool = hizDownsampleDescPool_;
        dsai.descriptorSetCount = hizMipCount_ - 1;
        dsai.pSetLayouts = layouts.data();
        hizDownsampleDescSets_.resize(hizMipCount_ - 1);
        vkAllocateDescriptorSets(device_, &dsai, hizDownsampleDescSets_.data());

        for (uint32_t mip = 1; mip < hizMipCount_; ++mip) {
            VkDescriptorImageInfo src{hizSampler_, hizMipViews_[mip - 1], VK_IMAGE_LAYOUT_GENERAL};
            VkDescriptorImageInfo dst{VK_NULL_HANDLE, hizMipViews_[mip], VK_IMAGE_LAYOUT_GENERAL};

            VkWriteDescriptorSet w[2]{};
            w[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[0].dstSet = hizDownsampleDescSets_[mip - 1]; w[0].dstBinding = 0;
            w[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[0].descriptorCount = 1; w[0].pImageInfo = &src;
            w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; w[1].dstSet = hizDownsampleDescSets_[mip - 1]; w[1].dstBinding = 1;
            w[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; w[1].descriptorCount = 1; w[1].pImageInfo = &dst;
            vkUpdateDescriptorSets(device_, 2, w, 0, nullptr);
        }
    }

    VkCommandBufferAllocateInfo cbai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    cbai.commandPool = commandPool_;
    cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    cbai.commandBufferCount = 1;
    VkCommandBuffer cmd;
    vkAllocateCommandBuffers(device_, &cbai, &cmd);

    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(cmd, &bi);

    VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toDst.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toDst.image = hizImage_;
    toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toDst);

    VkClearColorValue clearColor{};
    clearColor.float32[0] = 1.0f;
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    vkCmdClearColorImage(cmd, hizImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearColor, 1, &range);

    VkImageMemoryBarrier toRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toRead.image = hizImage_;
    toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toRead);

    vkEndCommandBuffer(cmd);

    VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
    VkFence fence;
    vkCreateFence(device_, &fci, nullptr, &fence);
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &cmd;
    vkQueueSubmit(graphicsQueue_, 1, &submit, fence);
    vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX);
    vkDestroyFence(device_, fence, nullptr);
    vkFreeCommandBuffers(device_, commandPool_, 1, &cmd);
}

void VulkanRenderer::ensureFarResources() {
    const VkDeviceSize infoDataBytes = static_cast<VkDeviceSize>(MAX_FAR_SLOTS) * sizeof(world::ChunkGPUInfo);
    const VkDeviceSize align = bufferOffsetAlignment_ ? bufferOffsetAlignment_ : 1;
    const VkDeviceSize infoStride = (infoDataBytes + align - 1) / align * align;
    const VkDeviceSize indirectDataBytes = static_cast<VkDeviceSize>(MAX_FAR_SLOTS) * 2 * sizeof(VkDrawIndirectCommand);
    const VkDeviceSize indirectStride = (indirectDataBytes + align - 1) / align * align;
    const VkDeviceSize countDataBytes = 2 * sizeof(uint32_t);
    const VkDeviceSize countStride = (countDataBytes + align - 1) / align * align;

    farChunkInfoDataBytes_ = infoDataBytes;
    farChunkInfoFrameBytes_ = infoStride;
    farIndirectDataBytes_ = indirectDataBytes;
    farIndirectFrameBytes_ = indirectStride;
    farDrawCountDataBytes_ = countDataBytes;
    farDrawCountFrameBytes_ = countStride;

    if (farChunkInfoSsbo_ == VK_NULL_HANDLE) {
        createPersistentBuffer(infoStride * MAX_FRAMES_IN_FLIGHT,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            farChunkInfoSsbo_, farChunkInfoSsboMemory_, &farChunkInfoSsboMapped_);
        createPersistentBuffer(indirectStride * MAX_FRAMES_IN_FLIGHT,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            farIndirectBuffer_, farIndirectBufferMemory_, &farIndirectBufferMapped_);
        createPersistentBuffer(countStride * MAX_FRAMES_IN_FLIGHT,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            farDrawCountBuffer_, farDrawCountBufferMemory_, &farDrawCountBufferMapped_);

        std::memset(farChunkInfoSsboMapped_, 0, static_cast<size_t>(infoStride * MAX_FRAMES_IN_FLIGHT));
        std::memset(farIndirectBufferMapped_, 0, static_cast<size_t>(indirectStride * MAX_FRAMES_IN_FLIGHT));
        std::memset(farDrawCountBufferMapped_, 0, static_cast<size_t>(countStride * MAX_FRAMES_IN_FLIGHT));
    }

    farChunkInfoCpu_.assign(MAX_FAR_SLOTS, world::ChunkGPUInfo{});
    farSlotQuadRanges_.assign(MAX_FAR_SLOTS, QuadRange{});

    if (farWorldDescPool_ == VK_NULL_HANDLE) {
        std::array<VkDescriptorPoolSize, 2> poolSizes{};
        poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * MAX_FRAMES_IN_FLIGHT};
        poolSizes[1] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_FRAMES_IN_FLIGHT};

        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT;
        poolInfo.poolSizeCount = 2;
        poolInfo.pPoolSizes = poolSizes.data();
        vkCreateDescriptorPool(device_, &poolInfo, nullptr, &farWorldDescPool_);

        std::vector<VkDescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, worldDescLayout_);
        farWorldDescSets_.resize(MAX_FRAMES_IN_FLIGHT);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = farWorldDescPool_;
        ai.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
        ai.pSetLayouts = layouts.data();
        vkAllocateDescriptorSets(device_, &ai, farWorldDescSets_.data());
    }

    if (farComputeDescPool_ == VK_NULL_HANDLE) {
        std::array<VkDescriptorPoolSize, 2> poolSizes{};
        poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 * MAX_FRAMES_IN_FLIGHT};
        poolSizes[1] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_FRAMES_IN_FLIGHT};

        VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT;
        poolInfo.poolSizeCount = 2;
        poolInfo.pPoolSizes = poolSizes.data();
        vkCreateDescriptorPool(device_, &poolInfo, nullptr, &farComputeDescPool_);

        std::vector<VkDescriptorSetLayout> layouts(MAX_FRAMES_IN_FLIGHT, computeDescLayout_);
        farComputeDescSets_.resize(MAX_FRAMES_IN_FLIGHT);
        VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        ai.descriptorPool = farComputeDescPool_;
        ai.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
        ai.pSetLayouts = layouts.data();
        vkAllocateDescriptorSets(device_, &ai, farComputeDescSets_.data());
    }

    ensureFarQuadArena(1u << 20);
    ensureFarQuadStaging(4ull * 1024ull * 1024ull);
    updateFarDescriptors();
}

void VulkanRenderer::destroyFarResources() {
    if (farQuadStagingMapped_) vkUnmapMemory(device_, farQuadStagingMemory_);
    if (farQuadStaging_) vkDestroyBuffer(device_, farQuadStaging_, nullptr);
    if (farQuadStagingMemory_) vkFreeMemory(device_, farQuadStagingMemory_, nullptr);
    farQuadStagingMapped_ = nullptr;
    farQuadStaging_ = VK_NULL_HANDLE;
    farQuadStagingMemory_ = VK_NULL_HANDLE;

    if (farQuadSsbo_) vkDestroyBuffer(device_, farQuadSsbo_, nullptr);
    if (farQuadSsboMemory_) vkFreeMemory(device_, farQuadSsboMemory_, nullptr);
    farQuadSsbo_ = VK_NULL_HANDLE;
    farQuadSsboMemory_ = VK_NULL_HANDLE;

    if (farChunkInfoSsboMapped_) vkUnmapMemory(device_, farChunkInfoSsboMemory_);
    if (farChunkInfoSsbo_) vkDestroyBuffer(device_, farChunkInfoSsbo_, nullptr);
    if (farChunkInfoSsboMemory_) vkFreeMemory(device_, farChunkInfoSsboMemory_, nullptr);
    farChunkInfoSsboMapped_ = nullptr;
    farChunkInfoSsbo_ = VK_NULL_HANDLE;
    farChunkInfoSsboMemory_ = VK_NULL_HANDLE;

    if (farIndirectBufferMapped_) vkUnmapMemory(device_, farIndirectBufferMemory_);
    if (farIndirectBuffer_) vkDestroyBuffer(device_, farIndirectBuffer_, nullptr);
    if (farIndirectBufferMemory_) vkFreeMemory(device_, farIndirectBufferMemory_, nullptr);
    farIndirectBufferMapped_ = nullptr;
    farIndirectBuffer_ = VK_NULL_HANDLE;
    farIndirectBufferMemory_ = VK_NULL_HANDLE;

    if (farDrawCountBufferMapped_) vkUnmapMemory(device_, farDrawCountBufferMemory_);
    if (farDrawCountBuffer_) vkDestroyBuffer(device_, farDrawCountBuffer_, nullptr);
    if (farDrawCountBufferMemory_) vkFreeMemory(device_, farDrawCountBufferMemory_, nullptr);
    farDrawCountBufferMapped_ = nullptr;
    farDrawCountBuffer_ = VK_NULL_HANDLE;
    farDrawCountBufferMemory_ = VK_NULL_HANDLE;

    if (farWorldDescPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, farWorldDescPool_, nullptr);
        farWorldDescPool_ = VK_NULL_HANDLE;
        farWorldDescSets_.clear();
    }
    if (farComputeDescPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, farComputeDescPool_, nullptr);
        farComputeDescPool_ = VK_NULL_HANDLE;
        farComputeDescSets_.clear();
    }

    farQuadFreeRanges_.clear();
    farSlotQuadRanges_.clear();
    farRetiredQuadRanges_.clear();
    farQuadCopies_.clear();
    farChunkInfoCpu_.clear();
    farQuadArenaCapacityQuads_ = 0;
    farQuadSsboCapacityBytes_ = 0;
    farQuadStagingFrameBytes_ = 0;
    farQuadStagingCapacityBytes_ = 0;
    farChunkInfoFrameBytes_ = 0;
    farChunkInfoDataBytes_ = 0;
    farIndirectFrameBytes_ = 0;
    farIndirectDataBytes_ = 0;
    farDrawCountFrameBytes_ = 0;
    farDrawCountDataBytes_ = 0;
}

void VulkanRenderer::updateFarDescriptors() {
    std::vector<VkDescriptorBufferInfo> quadInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> matInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> chunkInfosW(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> voxelInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkWriteDescriptorSet> writesW;
    writesW.reserve(MAX_FRAMES_IN_FLIGHT * 4);

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        if (f >= static_cast<int>(farWorldDescSets_.size())) break;
        VkDescriptorSet set = farWorldDescSets_[f];

        if (farQuadSsbo_ != VK_NULL_HANDLE) {
            quadInfos[f] = {farQuadSsbo_, 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 0; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &quadInfos[f];
            writesW.push_back(w);
        }
        if (materialUbo_ != VK_NULL_HANDLE) {
            matInfos[f] = {materialUbo_, 0, sizeof(MaterialTableUbo)};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &matInfos[f];
            writesW.push_back(w);
        }
        if (farChunkInfoSsbo_ != VK_NULL_HANDLE) {
            chunkInfosW[f] = {farChunkInfoSsbo_, f * farChunkInfoFrameBytes_, farChunkInfoDataBytes_};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 2; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &chunkInfosW[f];
            writesW.push_back(w);
        }
        if (voxelVolume_.buffer() != VK_NULL_HANDLE) {
            voxelInfos[f] = {voxelVolume_.buffer(), 0, VK_WHOLE_SIZE};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 3; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &voxelInfos[f];
            writesW.push_back(w);
        }
    }
    if (!writesW.empty()) {
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writesW.size()), writesW.data(), 0, nullptr);
    }

    std::vector<VkDescriptorBufferInfo> chunkInfosC(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> indirectInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorBufferInfo> countInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkDescriptorImageInfo> hizInfos(MAX_FRAMES_IN_FLIGHT);
    std::vector<VkWriteDescriptorSet> writesC;
    writesC.reserve(MAX_FRAMES_IN_FLIGHT * 4);

    for (int f = 0; f < MAX_FRAMES_IN_FLIGHT; ++f) {
        if (f >= static_cast<int>(farComputeDescSets_.size())) break;
        VkDescriptorSet set = farComputeDescSets_[f];

        if (farChunkInfoSsbo_ != VK_NULL_HANDLE) {
            chunkInfosC[f] = {farChunkInfoSsbo_, f * farChunkInfoFrameBytes_, farChunkInfoDataBytes_};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 0; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &chunkInfosC[f];
            writesC.push_back(w);
        }
        if (farIndirectBuffer_ != VK_NULL_HANDLE) {
            indirectInfos[f] = {farIndirectBuffer_, f * farIndirectFrameBytes_, farIndirectDataBytes_};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &indirectInfos[f];
            writesC.push_back(w);
        }
        if (hizSamplerView_ != VK_NULL_HANDLE) {
            hizInfos[f] = {hizSampler_, hizSamplerView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 2; w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.descriptorCount = 1; w.pImageInfo = &hizInfos[f];
            writesC.push_back(w);
        }
        if (farDrawCountBuffer_ != VK_NULL_HANDLE) {
            countInfos[f] = {farDrawCountBuffer_, f * farDrawCountFrameBytes_, farDrawCountDataBytes_};
            VkWriteDescriptorSet w{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
            w.dstSet = set; w.dstBinding = 3; w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            w.descriptorCount = 1; w.pBufferInfo = &countInfos[f];
            writesC.push_back(w);
        }
    }
    if (!writesC.empty()) {
        vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writesC.size()), writesC.data(), 0, nullptr);
    }
}

void VulkanRenderer::ensureFarQuadArena(uint32_t requiredQuads) {
    if (farQuadSsbo_ != VK_NULL_HANDLE && farQuadArenaCapacityQuads_ >= requiredQuads) return;

    uint32_t newCap = farQuadArenaCapacityQuads_ ? farQuadArenaCapacityQuads_ : (1u << 20);
    while (newCap < requiredQuads) newCap *= 2;

    if (farQuadSsbo_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);

    VkBuffer newBuffer = VK_NULL_HANDLE;
    VkDeviceMemory newMemory = VK_NULL_HANDLE;
    createDeviceLocalBuffer(static_cast<VkDeviceSize>(newCap) * sizeof(uint64_t),
        VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        newBuffer, newMemory);

    if (farQuadSsbo_ != VK_NULL_HANDLE) {
        copyBuffer(farQuadSsbo_, newBuffer, farQuadSsboCapacityBytes_);
        vkDestroyBuffer(device_, farQuadSsbo_, nullptr);
        vkFreeMemory(device_, farQuadSsboMemory_, nullptr);
        farQuadFreeRanges_.push_back({farQuadArenaCapacityQuads_, newCap - farQuadArenaCapacityQuads_});
    } else {
        farQuadFreeRanges_.push_back({0, newCap});
    }

    farQuadSsbo_ = newBuffer;
    farQuadSsboMemory_ = newMemory;
    farQuadArenaCapacityQuads_ = newCap;
    farQuadSsboCapacityBytes_ = static_cast<VkDeviceSize>(newCap) * sizeof(uint64_t);
    updateFarDescriptors();
}

void VulkanRenderer::ensureFarQuadStaging(VkDeviceSize perFrameBytes) {
    const VkDeviceSize minFrameBytes = 2ull * 1024ull * 1024ull;
    if (perFrameBytes < minFrameBytes) perFrameBytes = minFrameBytes;
    if (farQuadStaging_ != VK_NULL_HANDLE && farQuadStagingFrameBytes_ >= perFrameBytes) return;

    if (farQuadStaging_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
        vkUnmapMemory(device_, farQuadStagingMemory_);
        vkDestroyBuffer(device_, farQuadStaging_, nullptr);
        vkFreeMemory(device_, farQuadStagingMemory_, nullptr);
    }

    farQuadStagingFrameBytes_ = perFrameBytes;
    farQuadStagingCapacityBytes_ = perFrameBytes * MAX_FRAMES_IN_FLIGHT;
    createPersistentBuffer(farQuadStagingCapacityBytes_, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        farQuadStaging_, farQuadStagingMemory_, &farQuadStagingMapped_);
}

bool VulkanRenderer::allocFarQuadRange(uint32_t count, uint32_t& offset) {
    if (count == 0) { offset = 0; return true; }

    for (size_t i = 0; i < farQuadFreeRanges_.size(); ++i) {
        auto& range = farQuadFreeRanges_[i];
        if (range.second >= count) {
            offset = range.first;
            range.first += count;
            range.second -= count;
            if (range.second == 0) farQuadFreeRanges_.erase(farQuadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }

    uint32_t newCap = farQuadArenaCapacityQuads_ ? farQuadArenaCapacityQuads_ * 2 : (1u << 20);
    while (newCap < farQuadArenaCapacityQuads_ + count) newCap *= 2;
    ensureFarQuadArena(newCap);

    for (size_t i = 0; i < farQuadFreeRanges_.size(); ++i) {
        auto& range = farQuadFreeRanges_[i];
        if (range.second >= count) {
            offset = range.first;
            range.first += count;
            range.second -= count;
            if (range.second == 0) farQuadFreeRanges_.erase(farQuadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
    }

    return false;
}

void VulkanRenderer::releaseFarQuadRange(uint32_t offset, uint32_t count) {
    if (count == 0) return;
    farRetiredQuadRanges_.push_back({offset, count, submitCounter_});
}

void VulkanRenderer::processRetiredFarQuadRanges() {
    for (size_t i = 0; i < farRetiredQuadRanges_.size();) {
        const auto& r = farRetiredQuadRanges_[i];
        if (submitCounter_ < r.retireFrame + MAX_FRAMES_IN_FLIGHT + 1) { ++i; continue; }

        uint32_t offset = r.offset;
        uint32_t count = r.count;
        size_t insertAt = 0;
        while (insertAt < farQuadFreeRanges_.size() && farQuadFreeRanges_[insertAt].first < offset) ++insertAt;
        farQuadFreeRanges_.insert(farQuadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt), {offset, count});

        if (insertAt + 1 < farQuadFreeRanges_.size()) {
            auto& cur = farQuadFreeRanges_[insertAt];
            auto& next = farQuadFreeRanges_[insertAt + 1];
            if (cur.first + cur.second == next.first) {
                cur.second += next.second;
                farQuadFreeRanges_.erase(farQuadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt + 1));
            }
        }

        if (insertAt > 0) {
            auto& prev = farQuadFreeRanges_[insertAt - 1];
            auto& cur = farQuadFreeRanges_[insertAt];
            if (prev.first + prev.second == cur.first) {
                prev.second += cur.second;
                farQuadFreeRanges_.erase(farQuadFreeRanges_.begin() + static_cast<std::ptrdiff_t>(insertAt));
            }
        }

        farRetiredQuadRanges_.erase(farRetiredQuadRanges_.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void VulkanRenderer::applyFarChunkUpdates(VkCommandBuffer cmd, const std::vector<world::FarChunkUpdate>& updates) {
    if (!updates.empty()) {
        farChunkInfoDirtyMask_ = ~0u;
    }

    VkDeviceSize totalBytes = 0;
    for (const auto& upd : updates) {
        if (upd.mesh && !upd.mesh->quads.empty()) {
            totalBytes += static_cast<VkDeviceSize>(upd.mesh->quads.size()) * sizeof(uint64_t);
        }
    }

    if (totalBytes > 0) ensureFarQuadStaging(totalBytes);

    for (const auto& upd : updates) {
        const uint32_t slot = upd.slot;
        if (slot >= farChunkInfoCpu_.size()) continue;

        const QuadRange oldRange = farSlotQuadRanges_[slot];
        if (oldRange.count > 0) releaseFarQuadRange(oldRange.offset, oldRange.count);

        world::ChunkGPUInfo info{};
        info.offsetCount = glm::uvec4(0u);

        if (upd.mesh && !upd.mesh->quads.empty()) {
            const uint32_t count = static_cast<uint32_t>(upd.mesh->quads.size());
            uint32_t offset = 0;
            if (allocFarQuadRange(count, offset)) {
                info.offsetCount.x = offset;
                info.offsetCount.y = upd.mesh->solidCount;
                info.offsetCount.z = upd.waterSuppressed ? 0u : upd.mesh->waterCount;
                info.offsetCount.w = upd.waterSuppressed ? 1u : 0u;
                info.aabbMin = glm::vec4(
                    static_cast<float>(upd.cx * world::CHUNK_SIZE_X),
                    0.0f,
                    static_cast<float>(upd.cz * world::CHUNK_SIZE_Z), 0.0f);
                info.aabbMax = info.aabbMin + glm::vec4(
                    static_cast<float>(world::CHUNK_SIZE_X),
                    static_cast<float>(world::WORLD_MAX_Y),
                    static_cast<float>(world::CHUNK_SIZE_Z), 0.0f);
                farSlotQuadRanges_[slot] = {offset, count};
            } else {
                farSlotQuadRanges_[slot] = {0, 0};
            }
        } else {
            farSlotQuadRanges_[slot] = {0, 0};
        }

        farChunkInfoCpu_[slot] = info;
    }

    if (!farChunkInfoCpu_.empty() && (farChunkInfoDirtyMask_ & (1u << currentFrame_))) {
        std::memcpy(static_cast<uint8_t*>(farChunkInfoSsboMapped_) + currentFrame_ * farChunkInfoFrameBytes_,
            farChunkInfoCpu_.data(), static_cast<size_t>(farChunkInfoDataBytes_));
        farChunkInfoDirtyMask_ &= ~(1u << currentFrame_);
    }

    if (totalBytes > 0 && farQuadStaging_ != VK_NULL_HANDLE && farQuadSsbo_ != VK_NULL_HANDLE) {
        VkMemoryBarrier toTransfer{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        toTransfer.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        toTransfer.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_HOST_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &toTransfer, 0, nullptr, 0, nullptr);

        farQuadCopies_.clear();
        VkDeviceSize stagingOffset = static_cast<VkDeviceSize>(currentFrame_) * farQuadStagingFrameBytes_;

        for (const auto& upd : updates) {
            if (!upd.mesh || upd.mesh->quads.empty()) continue;
            const uint32_t slot = upd.slot;
            if (slot >= farSlotQuadRanges_.size()) continue;
            const QuadRange range = farSlotQuadRanges_[slot];
            if (range.count != static_cast<uint32_t>(upd.mesh->quads.size())) continue;

            const VkDeviceSize bytes = static_cast<VkDeviceSize>(range.count) * sizeof(uint64_t);
            std::memcpy(static_cast<uint8_t*>(farQuadStagingMapped_) + stagingOffset, upd.mesh->quads.data(), static_cast<size_t>(bytes));

            VkBufferCopy copy{};
            copy.srcOffset = stagingOffset;
            copy.dstOffset = static_cast<VkDeviceSize>(range.offset) * sizeof(uint64_t);
            copy.size = bytes;
            farQuadCopies_.push_back(copy);
            stagingOffset += bytes;
        }

        if (!farQuadCopies_.empty()) {
            vkCmdCopyBuffer(cmd, farQuadStaging_, farQuadSsbo_, static_cast<uint32_t>(farQuadCopies_.size()), farQuadCopies_.data());

            VkMemoryBarrier toVertex{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
            toVertex.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toVertex.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_VERTEX_SHADER_BIT, 0, 1, &toVertex, 0, nullptr, 0, nullptr);
        }
    }
}

}
