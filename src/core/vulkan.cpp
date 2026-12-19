#include "core/vulkan.hpp"
#include "ui/screens/debug_f3_hud.hpp"
#include "ui/screens/pause_menu.hpp"
#include "ui/screens/settings_menu.hpp"
#include "ui/screens/world_hud.hpp"
#include "ui/ui_renderer.hpp"

#include <iostream>
#include <memory>
#include <stdexcept>

namespace core {

VulkanRenderer::VulkanRenderer(GLFWwindow* window, uint32_t width, uint32_t height, std::string shaderDir, app::GameSettings& settings)
    : window_(window), width_(width), height_(height), shaderDir_(std::move(shaderDir)), settings_(settings) {
    initVulkan();
}

VulkanRenderer::~VulkanRenderer() {
    waitIdle();
    uiManager_.clear();
    uiRenderer_.reset();
    destroyItemVertexBuffer();
    destroyFarResources();
    destroyAllWorldBuffers();

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (imageAvailableSemaphores_[i] != VK_NULL_HANDLE) vkDestroySemaphore(device_, imageAvailableSemaphores_[i], nullptr);
        if (renderFinishedSemaphores_[i] != VK_NULL_HANDLE) vkDestroySemaphore(device_, renderFinishedSemaphores_[i], nullptr);
        if (inFlightFences_[i] != VK_NULL_HANDLE) vkDestroyFence(device_, inFlightFences_[i], nullptr);
    }

    cleanupSwapchain();

    destroyUiBlurResources();
    if (uiBlurPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, uiBlurPipeline_, nullptr);
    if (uiBlurPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, uiBlurPipelineLayout_, nullptr);
    if (uiBlurDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, uiBlurDescPool_, nullptr);
    if (uiBlurDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, uiBlurDescLayout_, nullptr);
    if (blurSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, blurSampler_, nullptr);

    destroyHiZResources();

    if (hizBuildPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, hizBuildPipeline_, nullptr);
    if (hizBuildPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, hizBuildPipelineLayout_, nullptr);
    if (hizBuildDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, hizBuildDescPool_, nullptr);
    if (hizBuildDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, hizBuildDescLayout_, nullptr);

    if (hizDownsamplePipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, hizDownsamplePipeline_, nullptr);
    if (hizDownsamplePipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, hizDownsamplePipelineLayout_, nullptr);
    if (hizDownsampleDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, hizDownsampleDescPool_, nullptr);
    if (hizDownsampleDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, hizDownsampleDescLayout_, nullptr);

    destroyWorldGraphicsPipelines();

    if (postPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, postPipeline_, nullptr);
    if (postPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, postPipelineLayout_, nullptr);
    if (postDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, postDescPool_, nullptr);
    if (postDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, postDescLayout_, nullptr);

    if (bloomDownPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, bloomDownPipeline_, nullptr);
    if (bloomUpPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, bloomUpPipeline_, nullptr);
    if (bloomDownPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, bloomDownPipelineLayout_, nullptr);
    if (bloomUpPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, bloomUpPipelineLayout_, nullptr);
    if (bloomDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, bloomDescPool_, nullptr);
    if (bloomDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, bloomDescLayout_, nullptr);

    if (hdrSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, hdrSampler_, nullptr);
    if (bloomSampler_ != VK_NULL_HANDLE) vkDestroySampler(device_, bloomSampler_, nullptr);

    if (commandPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, commandPool_, nullptr);
    if (computePipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, computePipeline_, nullptr);
    if (computePipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, computePipelineLayout_, nullptr);
    if (computeDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, computeDescPool_, nullptr);
    if (computeDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, computeDescLayout_, nullptr);
    if (worldDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, worldDescPool_, nullptr);
    if (worldDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, worldDescLayout_, nullptr);
    if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, renderPass_, nullptr);
    if (postRenderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, postRenderPass_, nullptr);
    if (hudRenderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, hudRenderPass_, nullptr);
    if (device_ != VK_NULL_HANDLE) vkDestroyDevice(device_, nullptr);
    if (surface_ != VK_NULL_HANDLE) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
}

void VulkanRenderer::initVulkan() {
    createInstance();
    createSurface();
    pickPhysicalDevice();
    createLogicalDevice();
    createSwapchain();
    createImageViews();
    createMsaaColorResources();
    createDepthResources();
    createRenderPass();
    createUiBlurPipeline();
    createUiBlurResources();

    uiRenderer_ = std::make_unique<ui::UiRenderer>(physicalDevice_, device_, hudRenderPass_, shaderDir_);

    uiManager_.addLayer(std::make_unique<ui::WorldHud>(*uiRenderer_));
    uiManager_.addLayer(std::make_unique<ui::DebugHud>(
        physicalDevice_, device_, graphicsQueue_, graphicsQueueFamily_, shaderDir_, *uiRenderer_
    ));
    uiManager_.addLayer(std::make_unique<ui::PauseMenu>(*uiRenderer_));
    uiManager_.addLayer(std::make_unique<ui::SettingsMenu>(*uiRenderer_, settings_));
    uiManager_.onSwapchainRecreated(swapchainFormat_, swapchainExtent_);

    createWorldDescriptorsAndPipeline();
    createComputeDescriptorsAndPipeline();
    createCommandPoolAndBuffers();

    createHiZBuildPipeline();
    createHiZDownsamplePipeline();
    createHiZResources();

    createSkyPipeline();
    createHighlightPipeline();
    createPostPipeline();
    createBloomPipelines();
    createBloomResources();
    ensureQuadArena(1u << 22);
    updateMaterialTable();
    ensureFarResources();
    createFramebuffers();
    createSyncObjects();
}

void VulkanRenderer::applyMsaaSetting(int samples) {
    waitIdle();
    const VkSampleCountFlagBits resolved = resolveSupportedMsaa(samples);
    settings_.msaaSamples = static_cast<int>(resolved);
    if (msaaSamples_ == resolved) {
        return;
    }
    msaaSamples_ = resolved;
    recreateRenderPassAndPipelines();
    recreateSwapchain();
    createUiBlurResources();
}

void VulkanRenderer::waitIdle() { if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_); }
void VulkanRenderer::onResize(uint32_t width, uint32_t height) { width_ = width; height_ = height; framebufferResized_ = true; }
std::string VulkanRenderer::gpuName() const { return gpuName_; }
VkExtent2D VulkanRenderer::swapchainExtent() const { return swapchainExtent_; }
ui::UIManager& VulkanRenderer::uiManager() { return uiManager_; }

}
