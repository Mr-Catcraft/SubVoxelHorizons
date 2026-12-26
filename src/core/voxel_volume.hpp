#pragma once

#include "world/world.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <cstring>
#include <deque>
#include <stdexcept>
#include <unordered_set>
#include <vector>

namespace core {

class VoxelVolume {
public:
    static constexpr int SIZE_CHUNKS_XZ = 24;
    static constexpr int SIZE_CHUNKS_Y = world::WORLD_CHUNKS_Y;
    static constexpr uint32_t CHUNK_CELLS = SIZE_CHUNKS_XZ * SIZE_CHUNKS_XZ * SIZE_CHUNKS_Y;
    static constexpr uint32_t MAX_UPLOADS_PER_FRAME = 512;

    static constexpr VkDeviceSize FLAGS_BYTES = static_cast<VkDeviceSize>(CHUNK_CELLS) * sizeof(uint32_t);
    static constexpr VkDeviceSize VOXEL_BYTES = static_cast<VkDeviceSize>(CHUNK_CELLS) * world::CHUNK_VOLUME;
    static constexpr VkDeviceSize TOTAL_BYTES = FLAGS_BYTES + VOXEL_BYTES;

    void create(VkDevice device, VkPhysicalDevice physicalDevice, uint32_t framesInFlight) {
        device_ = device;
        physicalDevice_ = physicalDevice;
        stagingFrameBytes_ = static_cast<VkDeviceSize>(MAX_UPLOADS_PER_FRAME) * (world::CHUNK_VOLUME + sizeof(uint32_t));

        createBuffer(
            TOTAL_BYTES,
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            buffer_,
            memory_);

        createBuffer(
            stagingFrameBytes_ * framesInFlight,
            VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            staging_,
            stagingMemory_);

        if (vkMapMemory(device_, stagingMemory_, 0, VK_WHOLE_SIZE, 0, &stagingMapped_) != VK_SUCCESS) {
            throw std::runtime_error("Failed to map voxel staging memory");
        }

        needsClear_ = true;
    }

    void destroy() {
        if (device_ == VK_NULL_HANDLE) return;

        if (stagingMapped_) vkUnmapMemory(device_, stagingMemory_);
        if (staging_) vkDestroyBuffer(device_, staging_, nullptr);
        if (stagingMemory_) vkFreeMemory(device_, stagingMemory_, nullptr);
        if (buffer_) vkDestroyBuffer(device_, buffer_, nullptr);
        if (memory_) vkFreeMemory(device_, memory_, nullptr);

        stagingMapped_ = nullptr;
        staging_ = VK_NULL_HANDLE;
        stagingMemory_ = VK_NULL_HANDLE;
        buffer_ = VK_NULL_HANDLE;
        memory_ = VK_NULL_HANDLE;
        device_ = VK_NULL_HANDLE;

        queue_.clear();
        queued_.clear();
    }

    void queue(const std::vector<world::ChunkMeshUpdate>& updates) {
        for (const auto& update : updates) {
            if (queued_.insert(update.coord).second) {
                queue_.push_back(update.coord);
            }
        }
    }

    void record(VkCommandBuffer cmd, const world::World& world, uint32_t frame) {
        if (buffer_ == VK_NULL_HANDLE) return;
        if (!needsClear_ && queue_.empty()) return;

        barrier(
            cmd,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            0,
            VK_ACCESS_TRANSFER_WRITE_BIT);

        if (needsClear_) {
            vkCmdFillBuffer(cmd, buffer_, 0, VK_WHOLE_SIZE, 0);
            barrier(
                cmd,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_ACCESS_TRANSFER_WRITE_BIT);
            needsClear_ = false;
        }

        voxelCopies_.clear();
        flagCopies_.clear();

        const VkDeviceSize frameOffset = stagingFrameBytes_ * frame;
        const VkDeviceSize flagsOffset = frameOffset + static_cast<VkDeviceSize>(MAX_UPLOADS_PER_FRAME) * world::CHUNK_VOLUME;
        uint8_t* mapped = static_cast<uint8_t*>(stagingMapped_);
        uint32_t count = 0;

        while (!queue_.empty() && count < MAX_UPLOADS_PER_FRAME) {
            const world::ChunkCoord coord = queue_.front();
            queue_.pop_front();
            queued_.erase(coord);

            if (coord.y < 0 || coord.y >= SIZE_CHUNKS_Y) continue;

            const VkDeviceSize voxelSource = frameOffset + static_cast<VkDeviceSize>(count) * world::CHUNK_VOLUME;
            uint8_t* voxels = mapped + voxelSource;

            if (!world.copyVoxels(coord, voxels)) {
                std::memset(voxels, 0, world::CHUNK_VOLUME);
            }

            uint32_t occupied = 0;
            for (int i = 0; i < world::CHUNK_VOLUME; ++i) {
                const world::BlockType type = world::unpackBlockType(voxels[i]);
                if (type != world::BlockType::Air && type != world::BlockType::Water) {
                    occupied = 1;
                    break;
                }
            }

            const VkDeviceSize flagSource = flagsOffset + static_cast<VkDeviceSize>(count) * sizeof(uint32_t);
            std::memcpy(mapped + flagSource, &occupied, sizeof(uint32_t));

            const uint32_t cell = cellIndex(coord);

            voxelCopies_.push_back({
                voxelSource,
                FLAGS_BYTES + static_cast<VkDeviceSize>(cell) * world::CHUNK_VOLUME,
                static_cast<VkDeviceSize>(world::CHUNK_VOLUME)
            });

            flagCopies_.push_back({
                flagSource,
                static_cast<VkDeviceSize>(cell) * sizeof(uint32_t),
                sizeof(uint32_t)
            });

            ++count;
        }

        if (count > 0) {
            vkCmdCopyBuffer(cmd, staging_, buffer_, count, voxelCopies_.data());
            vkCmdCopyBuffer(cmd, staging_, buffer_, count, flagCopies_.data());
        }

        barrier(
            cmd,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
            VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_ACCESS_SHADER_READ_BIT);
    }

    VkBuffer buffer() const { return buffer_; }

private:
    static int wrap(int value, int size) {
        const int result = value % size;
        return result < 0 ? result + size : result;
    }

    static uint32_t cellIndex(const world::ChunkCoord& coord) {
        const int x = wrap(coord.x, SIZE_CHUNKS_XZ);
        const int z = wrap(coord.z, SIZE_CHUNKS_XZ);
        return static_cast<uint32_t>(x + SIZE_CHUNKS_XZ * (z + SIZE_CHUNKS_XZ * coord.y));
    }

    static void barrier(
        VkCommandBuffer cmd,
        VkPipelineStageFlags srcStage,
        VkPipelineStageFlags dstStage,
        VkAccessFlags srcAccess,
        VkAccessFlags dstAccess
    ) {
        VkMemoryBarrier memoryBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        memoryBarrier.srcAccessMask = srcAccess;
        memoryBarrier.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 1, &memoryBarrier, 0, nullptr, 0, nullptr);
    }

    void createBuffer(
        VkDeviceSize size,
        VkBufferUsageFlags usage,
        VkMemoryPropertyFlags properties,
        VkBuffer& buffer,
        VkDeviceMemory& memory
    ) const {
        VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
        bufferInfo.size = size;
        bufferInfo.usage = usage;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(device_, &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create voxel buffer");
        }

        VkMemoryRequirements requirements{};
        vkGetBufferMemoryRequirements(device_, buffer, &requirements);

        VkPhysicalDeviceMemoryProperties memoryProperties{};
        vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memoryProperties);

        for (uint32_t i = 0; i < memoryProperties.memoryTypeCount; ++i) {
            const bool allowed = (requirements.memoryTypeBits & (1u << i)) != 0;
            const bool suitable = (memoryProperties.memoryTypes[i].propertyFlags & properties) == properties;
            if (!allowed || !suitable) continue;

            VkMemoryAllocateInfo allocateInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            allocateInfo.allocationSize = requirements.size;
            allocateInfo.memoryTypeIndex = i;

            if (vkAllocateMemory(device_, &allocateInfo, nullptr, &memory) != VK_SUCCESS) {
                throw std::runtime_error("Failed to allocate voxel memory");
            }

            vkBindBufferMemory(device_, buffer, memory, 0);
            return;
        }

        throw std::runtime_error("No suitable memory type for voxel buffer");
    }

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;

    VkBuffer buffer_ = VK_NULL_HANDLE;
    VkDeviceMemory memory_ = VK_NULL_HANDLE;

    VkBuffer staging_ = VK_NULL_HANDLE;
    VkDeviceMemory stagingMemory_ = VK_NULL_HANDLE;
    void* stagingMapped_ = nullptr;
    VkDeviceSize stagingFrameBytes_ = 0;

    bool needsClear_ = true;

    std::deque<world::ChunkCoord> queue_;
    std::unordered_set<world::ChunkCoord, world::ChunkCoordHash> queued_;

    std::vector<VkBufferCopy> voxelCopies_;
    std::vector<VkBufferCopy> flagCopies_;
};

}
