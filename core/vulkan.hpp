#pragma once

#define GLFW_INCLUDE_VULKAN
#include "gui/hud.hpp"
#include "world/world.hpp"
#include <GLFW/glfw3.h>
#include <glm/glm.hpp>
#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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

struct MaterialTableUbo {
    glm::vec4 colors[64];
};

class VulkanRenderer {
public:
    VulkanRenderer(GLFWwindow* window, uint32_t width, uint32_t height, std::string shaderDir);
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    void uploadWorldQuads(const world::World& world);
    void drawFrame(
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        const glm::vec2& camAngularVel,
        const world::World& world,
        gui::DebugMetrics& metrics,
        const glm::vec4& highlightBlock
    );
    void waitIdle();
    void onResize(uint32_t width, uint32_t height);
    std::string gpuName() const;
    VkExtent2D swapchainExtent() const;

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
    bool framebufferResized_ = false;
    std::string gpuName_ = "Unknown GPU";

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
    VkRenderPass hudRenderPass_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout worldDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool worldDescPool_ = VK_NULL_HANDLE;
    VkDescriptorSet worldDescSet_ = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline graphicsPipeline_ = VK_NULL_HANDLE;
    VkPipeline waterPipeline_ = VK_NULL_HANDLE;

    VkPipelineLayout skyPipelineLayout_ = VK_NULL_HANDLE;
    VkPipeline skyPipeline_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout computeDescLayout_ = VK_NULL_HANDLE;
    VkDescriptorPool computeDescPool_ = VK_NULL_HANDLE;
    VkDescriptorSet computeDescSet_ = VK_NULL_HANDLE;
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
    std::vector<VkFramebuffer> hudFramebuffers_;

    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    std::vector<VkCommandBuffer> commandBuffers_;

    VkBuffer quadSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory quadSsboMemory_ = VK_NULL_HANDLE;
    VkDeviceSize quadSsboCapacityBytes_ = 0;
    void* quadSsboMapped_ = nullptr;

    VkBuffer chunkInfoSsbo_ = VK_NULL_HANDLE;
    VkDeviceMemory chunkInfoSsboMemory_ = VK_NULL_HANDLE;
    void* chunkInfoSsboMapped_ = nullptr;
    uint32_t totalChunks_ = 0;

    VkBuffer indirectBuffer_ = VK_NULL_HANDLE;
    VkDeviceMemory indirectBufferMemory_ = VK_NULL_HANDLE;
    void* indirectBufferMapped_ = nullptr;

    VkBuffer materialUbo_ = VK_NULL_HANDLE;
    VkDeviceMemory materialUboMemory_ = VK_NULL_HANDLE;
    void* materialUboMapped_ = nullptr;

    std::vector<RetiredBuffer> retiredBuffers_;
    uint32_t frameCounter_ = 0;
    glm::mat4 prevViewProj_{1.0f};
    bool hasPrevViewProj_ = false;

    std::unique_ptr<gui::DebugHud> hud_;

    static constexpr int MAX_FRAMES_IN_FLIGHT = 1;
    std::vector<VkSemaphore> imageAvailableSemaphores_;
    std::vector<VkSemaphore> renderFinishedSemaphores_;
    std::vector<VkFence> inFlightFences_;
    uint32_t currentFrame_ = 0;

    void initVulkan();
    void createInstance();
    void createSurface();
    void pickPhysicalDevice();
    void createLogicalDevice();

    void createSwapchain();
    void createImageViews();
    void createMsaaColorResources();
    void createDepthResources();
    void createRenderPass();
    void createWorldDescriptorsAndPipeline();
    void createComputeDescriptorsAndPipeline();
    void createSkyPipeline();
    void createHiZResources();
    void createHiZBuildPipeline();
    void createHiZDownsamplePipeline();
    void createHighlightPipeline();
    void createFramebuffers();
    void createCommandPoolAndBuffers();
    void createSyncObjects();

    void ensureQuadSsbo(VkDeviceSize requiredBytes);
    void ensureChunkBuffers(uint32_t chunkCount);
    void updateMaterialTable();
    void collectRetiredBuffers(bool forceAll);
    void destroyAllWorldBuffers();
    void destroyHiZResources();
    void destroyMsaaResources();

    void cleanupSwapchain();
    void recreateSwapchain();

    VkShaderModule createShaderModule(const std::vector<char>& code) const;
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
    void createPersistentBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer& buffer, VkDeviceMemory& memory, void** mappedPtr) const;
    void recordHiZBuild(VkCommandBuffer cmd);
    void recordCommandBuffer(
        VkCommandBuffer cmd,
        uint32_t imageIndex,
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        const glm::vec2& camAngularVel,
        const glm::vec4& highlightBlock,
        const std::vector<world::ChunkMeshUpdate>& updates,
        gui::DebugMetrics& metrics
    );
};

}
