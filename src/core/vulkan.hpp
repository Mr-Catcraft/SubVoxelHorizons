#pragma once

#define GLFW_INCLUDE_VULKAN

#include "app/game_settings.hpp"
#include "core/voxel_volume.hpp"
#include "world/far_world.hpp"
#include "ui/screens/debug_f3_hud.hpp"
#include "ui/ui_manager.hpp"
#include "ui/ui_types.hpp"
#include "world/world.hpp"

#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace ui { class UiRenderer; }
namespace world { class EntityManager; }

namespace core {

struct ChunkPushConstants {
    glm::mat4 viewProj;
    glm::vec4 chunkOriginAndSun;
    glm::vec4 camPos;
    float time;
};

struct SkyPushConstants {
    glm::mat4 invViewProj;
    glm::vec4 camPos;
    glm::vec4 sunDir;
};

struct CullPushConstants {
    glm::mat4 viewProj;
    glm::mat4 prevViewProj;
    glm::vec4 camPosAndEnableView;
    glm::vec4 screenParams;
    glm::vec4 camAngVel;
    glm::vec4 hizParams;
};

struct HighlightPushConstants {
    glm::mat4 viewProj;
    glm::vec4 blockMin;
};

struct PostPushConstants {
    glm::vec4 params;
};

struct BloomPushConstants {
    glm::vec4 params;
};

struct UiBlurPushConstants {
    glm::vec4 params;
};

struct ItemPushConstants {
    glm::mat4 viewProj;
    glm::vec4 sunDirAndAmbient;
};

struct ItemVertex {
    float px, py, pz;
    float nx, ny, nz;
    float r, g, b;
};

struct MaterialTableUbo {
    glm::vec4 colors[64];
};

class VulkanRenderer {
public:
    VulkanRenderer(GLFWwindow* window, uint32_t width, uint32_t height, std::string shaderDir, app::GameSettings& settings);
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void uploadWorldQuads(const world::World& world);

    bool drawFrame(
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        const glm::vec2& camAngularVel,
        const world::World& world,
        const world::FarWorld& farWorld,
        ui::DebugMetrics& metrics,
        const glm::vec4& highlightBlock,
        const world::EntityManager* entities
    );

    void waitIdle();
    void onResize(uint32_t width, uint32_t height);
    void applyMsaaSetting(int samples);

    std::string gpuName() const;
    VkExtent2D swapchainExtent() const;
    ui::UIManager& uiManager();

private:
    struct RetiredBuffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mapped = nullptr;
        uint32_t retireFrame = 0;
    };

    GLFWwindow* window_ = nullptr;
    uint32_t width_ = 1280;
    uint32_t height_ = 720;
    std::string shaderDir_;
    app::GameSettings& settings_;
    bool framebufferResized_ = false;
    std::string gpuName_ = "Unknown GPU";

    static constexpr int MAX_FRAMES_IN_FLIGHT = 2;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    uint32_t graphicsQueueFamily_ = 0;
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkSampleCountFlagBits msaaSamples_ = VK_SAMPLE_COUNT_1_BIT;

    VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
    VkFormat swapchainFormat_ = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D swapchainExtent_{1280, 720};
    std::vector<VkImage> swapchainImages_;
    std::vector<VkImageView> swapchainImageViews_;

    VkImage msaaColorImage_ = VK_NULL_HANDLE;
    VkDeviceMemory msaaColorImageMemory_ = VK_NULL_HANDLE;
    VkImageView msaaColorImageView_ = VK_NULL_HANDLE;

    VkImage depthImage_ = VK_NULL_HANDLE;
    VkDeviceMemory depthImageMemory_ = VK_NULL_HANDLE;
    VkImageView depthImageView_ = VK_NULL_HANDLE;
    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;

    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    VkRenderPass postRenderPass_ = VK_NULL_HANDLE;
    VkRenderPass hudRenderPass_ = VK_NULL_HANDLE;

    std::vector<VkImage> hdrResolveImages_;
    std::vector<VkDeviceMemory> hdrResolveMemories_;
    std::vector<VkImageView> hdrResolveViews_;
    VkSampler hdrSampler_ = VK_NULL_HANDLE;

    std::vector<std::vector<VkImage>> bloomImages_;
    std::vector<std::vector<VkDeviceMemory>> bloomMemories_;
    std::vector<std::vector<VkImageView>> bloomViews_;
    VkSampler bloomSampler_ = VK_NULL_HANDLE;
    VkExtent2D bloomExtent_{};
    uint32_t bloomMipCount_ = 0;

    VkImage blurSourceImage_ = VK_NULL_HANDLE;
    VkDeviceMemory blurSourceMemory_ = VK_NULL_HANDLE;
    VkImageView blurSourceView_ = VK_NULL_HANDLE;
    VkSampler blurSampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout uiBlurDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool uiBlurDescPool_ = VK_NULL_HANDLE;
    VkDescriptorSet uiBlurDescSet_ = VK_NULL_HANDLE;
    VkPipelineLayout uiBlurPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline uiBlurPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout postDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool postDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> postDescSets_;
    VkPipelineLayout postPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline postPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout bloomDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool bloomDescPool_ = VK_NULL_HANDLE;
    std::vector<std::vector<VkDescriptorSet>> bloomDownDescSets_;
    std::vector<std::vector<VkDescriptorSet>> bloomUpDescSets_;
    VkPipelineLayout bloomDownPipelineLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout bloomUpPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline bloomDownPipeline_ = VK_NULL_HANDLE;
    VkPipeline bloomUpPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout worldDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool worldDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> worldDescSets_;

    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline graphicsPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterPipeline_ = VK_NULL_HANDLE;

    VkPipelineLayout skyPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline skyPipeline_ = VK_NULL_HANDLE;

    VkPipelineLayout itemPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline itemPipeline_ = VK_NULL_HANDLE;
    VkBuffer itemVertexBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory itemVertexMemory_ = VK_NULL_HANDLE;
    void* itemVertexMapped_ = nullptr;
    VkDeviceSize itemVertexCapacity_ = 0;
    uint32_t itemVertexCount_ = 0;

    VkDescriptorSetLayout computeDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool computeDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> computeDescSets_;
    VkPipelineLayout computePipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline computePipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout highlightDescLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout highlightPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline highlightPipeline_ = VK_NULL_HANDLE;

    VkImage hizImage_ = VK_NULL_HANDLE;
    VkDeviceMemory hizImageMemory_ = VK_NULL_HANDLE;
    std::vector<VkImageView> hizMipViews_;
    VkImageView hizSamplerView_ = VK_NULL_HANDLE;
    VkSampler hizSampler_ = VK_NULL_HANDLE;
    uint32_t hizWidth_ = 0;
    uint32_t hizHeight_ = 0;
    uint32_t hizMipCount_ = 1;

    VkDescriptorSetLayout hizBuildDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool hizBuildDescPool_ = VK_NULL_HANDLE;
    VkDescriptorSet hizBuildDescSet_ = VK_NULL_HANDLE;
    VkPipelineLayout hizBuildPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline hizBuildPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout hizDownsampleDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool hizDownsampleDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> hizDownsampleDescSets_;
    VkPipelineLayout hizDownsamplePipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline hizDownsamplePipeline_ = VK_NULL_HANDLE;

    std::vector<VkFramebuffer> framebuffers_;
    std::vector<VkFramebuffer> postFramebuffers_;
    std::vector<VkFramebuffer> hudFramebuffers_;

    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> commandBuffers_;

    struct QuadRange {
        uint32_t offset = 0;
        uint32_t count = 0;
    };

    struct RetiredQuadRange {
        uint32_t offset = 0;
        uint32_t count = 0;
        uint64_t retireFrame = 0;
    };

    VkBuffer quadSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory quadSsboMemory_ = VK_NULL_HANDLE;
    VkDeviceSize quadSsboCapacityBytes_ = 0;
    uint32_t quadArenaCapacityQuads_ = 0;
    std::vector<std::pair<uint32_t, uint32_t>> quadFreeRanges_;
    std::vector<QuadRange> slotQuadRanges_;
    std::vector<RetiredQuadRange> retiredQuadRanges_;

    VkBuffer quadStaging_ = VK_NULL_HANDLE;
    VkDeviceMemory quadStagingMemory_ = VK_NULL_HANDLE;
    void* quadStagingMapped_ = nullptr;
    VkDeviceSize quadStagingFrameBytes_ = 0;
    VkDeviceSize quadStagingCapacityBytes_ = 0;
    std::vector<VkBufferCopy> quadCopies_;

    VkBuffer chunkInfoSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory chunkInfoSsboMemory_ = VK_NULL_HANDLE;
    void* chunkInfoSsboMapped_ = nullptr;
    VkDeviceSize chunkInfoFrameBytes_ = 0;
    VkDeviceSize chunkInfoDataBytes_ = 0;
    std::vector<world::ChunkGPUInfo> chunkInfoCpu_;
    std::array<bool, MAX_FRAMES_IN_FLIGHT> chunkInfoDirty_{};
    uint32_t totalChunks_ = 0;

    VkBuffer indirectBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory indirectBufferMemory_ = VK_NULL_HANDLE;
    void* indirectBufferMapped_ = nullptr;
    VkDeviceSize indirectFrameBytes_ = 0;
    VkDeviceSize indirectDataBytes_ = 0;

    VkBuffer drawCountBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory drawCountBufferMemory_ = VK_NULL_HANDLE;
    void* drawCountBufferMapped_ = nullptr;
    VkDeviceSize drawCountFrameBytes_ = 0;
    VkDeviceSize drawCountDataBytes_ = 0;

    VkDeviceSize bufferOffsetAlignment_ = 256;
    PFN_vkCmdDrawIndirectCount vkCmdDrawIndirectCount_ = nullptr;
    bool drawIndirectCountSupported_ = false;

    VkBuffer materialUbo_ = VK_NULL_HANDLE;
    VkDeviceMemory materialUboMemory_ = VK_NULL_HANDLE;
    void* materialUboMapped_ = nullptr;

    VoxelVolume voxelVolume_;
    const world::World* voxelWorld_ = nullptr;

    static constexpr uint32_t MAX_FAR_SLOTS = 65536;
    VkPipeline farPipeline_ = VK_NULL_HANDLE;
    VkPipeline farWaterPipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool farWorldDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> farWorldDescSets_;
    VkDescriptorPool farComputeDescPool_ = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> farComputeDescSets_;

    VkBuffer farQuadSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory farQuadSsboMemory_ = VK_NULL_HANDLE;
    VkDeviceSize farQuadSsboCapacityBytes_ = 0;
    uint32_t farQuadArenaCapacityQuads_ = 0;
    std::vector<std::pair<uint32_t, uint32_t>> farQuadFreeRanges_;
    std::vector<QuadRange> farSlotQuadRanges_;
    std::vector<RetiredQuadRange> farRetiredQuadRanges_;

    VkBuffer farQuadStaging_ = VK_NULL_HANDLE;
    VkDeviceMemory farQuadStagingMemory_ = VK_NULL_HANDLE;
    void* farQuadStagingMapped_ = nullptr;
    VkDeviceSize farQuadStagingFrameBytes_ = 0;
    VkDeviceSize farQuadStagingCapacityBytes_ = 0;
    std::vector<VkBufferCopy> farQuadCopies_;

    VkBuffer farChunkInfoSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory farChunkInfoSsboMemory_ = VK_NULL_HANDLE;
    void* farChunkInfoSsboMapped_ = nullptr;
    VkDeviceSize farChunkInfoFrameBytes_ = 0;
    VkDeviceSize farChunkInfoDataBytes_ = 0;
    std::vector<world::ChunkGPUInfo> farChunkInfoCpu_;
    uint32_t farChunkInfoDirtyMask_ = 0;

    VkBuffer farIndirectBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory farIndirectBufferMemory_ = VK_NULL_HANDLE;
    void* farIndirectBufferMapped_ = nullptr;
    VkDeviceSize farIndirectFrameBytes_ = 0;
    VkDeviceSize farIndirectDataBytes_ = 0;

    VkBuffer farDrawCountBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory farDrawCountBufferMemory_ = VK_NULL_HANDLE;
    void* farDrawCountBufferMapped_ = nullptr;
    VkDeviceSize farDrawCountFrameBytes_ = 0;
    VkDeviceSize farDrawCountDataBytes_ = 0;

    VkBuffer farWaterIndirectBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory farWaterIndirectBufferMemory_ = VK_NULL_HANDLE;
    void* farWaterIndirectBufferMapped_ = nullptr;
    VkDeviceSize farWaterIndirectFrameBytes_ = 0;
    VkDeviceSize farWaterIndirectDataBytes_ = 0;

    std::vector<RetiredBuffer> retiredBuffers_;
    uint32_t frameCounter_ = 0;
    uint64_t submitCounter_ = 0;
    glm::mat4 prevViewProj_{1.0f};
    bool hasPrevViewProj_ = false;

    double lastHudUpdateTime_ = 0.0;
    std::unique_ptr<ui::UiRenderer> uiRenderer_;
    ui::UIManager uiManager_;

    std::vector<VkSemaphore> imageAvailableSemaphores_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> inFlightFences_;
    uint32_t currentFrame_ = 0;

    void initVulkan();
    void createInstance();
    void createSurface();
    void pickPhysicalDevice();
    void createLogicalDevice();
    VkSampleCountFlagBits resolveSupportedMsaa(int requestedSamples) const;
    void recreateRenderPassAndPipelines();
    void destroyWorldGraphicsPipelines();
    void createSwapchain();
    void createImageViews();
    void createMsaaColorResources();
    void createDepthResources();
    void createRenderPass();
    void createWorldDescriptorsAndPipeline();
    void createComputeDescriptorsAndPipeline();
    void createSkyPipeline();
    void createItemPipeline();
    void createFarPipeline();
    void createFarWaterPipeline();
    void createHiZResources();
    void createHiZBuildPipeline();
    void createHiZDownsamplePipeline();
    void createHighlightPipeline();
    void createPostPipeline();
    void createBloomPipelines();
    void createBloomResources();
    void destroyBloomResources();
    void updatePostDescriptors();
    void createUiBlurPipeline();
    void createUiBlurResources();
    void destroyUiBlurResources();
    void createFramebuffers();
    void createCommandPoolAndBuffers();
    void createSyncObjects();

    void ensureQuadArena(uint32_t requiredQuads);
    void ensureQuadStaging(VkDeviceSize perFrameBytes);
    bool allocQuadRange(uint32_t count, uint32_t& offset);
    void releaseQuadRange(uint32_t offset, uint32_t count);
    void processRetiredQuadRanges();
    void applyChunkUpdates(VkCommandBuffer cmd, const std::vector<world::ChunkMeshUpdate>& updates);
    void updateWorldDescriptors();
    void ensureChunkBuffers(uint32_t chunkCount);
    void updateMaterialTable();
    void collectRetiredBuffers(bool forceAll);
    void destroyAllWorldBuffers();
    void destroyHiZResources();
    void destroyMsaaResources();
    void destroyItemVertexBuffer();
    void ensureItemVertexBuffer(VkDeviceSize requiredBytes);
    void buildItemVertices(const world::EntityManager* entities);

    void ensureFarResources();
    void destroyFarResources();
    void updateFarDescriptors();
    void ensureFarQuadArena(uint32_t requiredQuads);
    void ensureFarQuadStaging(VkDeviceSize perFrameBytes);
    bool allocFarQuadRange(uint32_t count, uint32_t& offset);
    void releaseFarQuadRange(uint32_t offset, uint32_t count);
    void processRetiredFarQuadRanges();
    void applyFarChunkUpdates(VkCommandBuffer cmd, const std::vector<world::FarChunkUpdate>& updates);

    void cleanupSwapchain();
    void recreateSwapchain();

    VkShaderModule createShaderModule(const std::vector<char>& code) const;
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
    void createPersistentBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory, void** mappedPtr) const;
    void createDeviceLocalBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory) const;
    void copyBuffer(VkBuffer src, VkBuffer dst, VkDeviceSize bytes);

    void recordHiZBuild(VkCommandBuffer cmd);
    void recordBloom(VkCommandBuffer cmd);
    void recordPost(VkCommandBuffer cmd, uint32_t imageIndex);
    void recordFarCull(VkCommandBuffer cmd, const glm::mat4& viewProj, const glm::vec3& camPos);
    void recordCommandBuffer(
        VkCommandBuffer cmd,
        uint32_t imageIndex,
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        const glm::vec2& camAngularVel,
        const glm::vec4& highlightBlock,
        const std::vector<world::ChunkMeshUpdate>& updates,
        const std::vector<world::FarChunkUpdate>& farUpdates,
        uint32_t farActiveColumns,
        ui::DebugMetrics& metrics
    );
};

}
