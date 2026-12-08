#include "core/vulkan.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace core {

namespace {

std::vector<char> readBinaryFile(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open shader file: " + path);
    }
    const size_t fileSize = static_cast<size_t>(file.tellg());
    std::vector<char> buffer(fileSize);
    file.seekg(0);
    file.read(buffer.data(), static_cast<std::streamsize>(fileSize));
    return buffer;
}

float computeSunShadeFactor() {
    const glm::vec3 sunDir = glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f));
    const float dirLight = std::clamp(sunDir.y, 0.25f, 1.0f);
    return 0.85f + (1.15f - 0.85f) * dirLight;
}

}

VulkanRenderer::VulkanRenderer(GLFWwindow* window, uint32_t width, uint32_t height, std::string shaderDir)
    : window_(window), width_(width), height_(height), shaderDir_(std::move(shaderDir)) {
    initVulkan();
}

VulkanRenderer::~VulkanRenderer() {
    waitIdle();

    hud_.reset();
    destroyAllWorldBuffers();

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (imageAvailableSemaphores_[i] != VK_NULL_HANDLE) {
            vkDestroySemaphore(device_, imageAvailableSemaphores_[i], nullptr);
        }
        if (renderFinishedSemaphores_[i] != VK_NULL_HANDLE) {
            vkDestroySemaphore(device_, renderFinishedSemaphores_[i], nullptr);
        }
        if (inFlightFences_[i] != VK_NULL_HANDLE) {
            vkDestroyFence(device_, inFlightFences_[i], nullptr);
        }
    }

    cleanupSwapchain();

    destroyHiZResources();
    if (hizBuildPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, hizBuildPipeline_, nullptr);
    }
    if (hizBuildPipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, hizBuildPipelineLayout_, nullptr);
    }
    if (hizBuildDescPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, hizBuildDescPool_, nullptr);
    }
    if (hizBuildDescLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, hizBuildDescLayout_, nullptr);
    }

    if (commandPool_ != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device_, commandPool_, nullptr);
    }
    if (computePipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, computePipeline_, nullptr);
    }
    if (computePipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, computePipelineLayout_, nullptr);
    }
    if (computeDescPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, computeDescPool_, nullptr);
    }
    if (computeDescLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, computeDescLayout_, nullptr);
    }
    if (graphicsPipeline_ != VK_NULL_HANDLE) {
        vkDestroyPipeline(device_, graphicsPipeline_, nullptr);
    }
    if (pipelineLayout_ != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    }
    if (worldDescPool_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device_, worldDescPool_, nullptr);
    }
    if (worldDescLayout_ != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(device_, worldDescLayout_, nullptr);
    }
    if (renderPass_ != VK_NULL_HANDLE) {
        vkDestroyRenderPass(device_, renderPass_, nullptr);
    }
    if (device_ != VK_NULL_HANDLE) {
        vkDestroyDevice(device_, nullptr);
    }
    if (surface_ != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(instance_, surface_, nullptr);
    }
    if (instance_ != VK_NULL_HANDLE) {
        vkDestroyInstance(instance_, nullptr);
    }
}

void VulkanRenderer::waitIdle() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
}

void VulkanRenderer::onResize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
    framebufferResized_ = true;
}

std::string VulkanRenderer::gpuName() const {
    return gpuName_;
}

VkExtent2D VulkanRenderer::swapchainExtent() const {
    return swapchainExtent_;
}

void VulkanRenderer::initVulkan() {
    createInstance();
    createSurface();
    pickPhysicalDevice();
    createLogicalDevice();
    createSwapchain();
    createImageViews();
    createDepthResources();
    createRenderPass();
    hud_ = std::make_unique<gui::DebugHud>(
        physicalDevice_, device_, graphicsQueue_, graphicsQueueFamily_,
        renderPass_, shaderDir_);
    hud_->onSwapchainRecreated(swapchainFormat_, swapchainExtent_);
    createWorldDescriptorsAndPipeline();
    createComputeDescriptorsAndPipeline();
    createHiZResources();
    createHiZBuildPipeline();
    ensureQuadSsbo(1024ULL * 1024ULL);
    updateMaterialTable();
    createFramebuffers();
    createCommandPoolAndBuffers();
    createSyncObjects();
}

void VulkanRenderer::createInstance() {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Voxel Game";
    appInfo.applicationVersion = VK_MAKE_VERSION(0, 3, 0);
    appInfo.pEngineName = "Custom Voxel Engine";
    appInfo.engineVersion = VK_MAKE_VERSION(0, 3, 0);
    appInfo.apiVersion = VK_API_VERSION_1_2;

    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = glfwExtCount;
    createInfo.ppEnabledExtensionNames = glfwExts;
    createInfo.enabledLayerCount = 0;

    if (vkCreateInstance(&createInfo, nullptr, &instance_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VkInstance");
    }
}

void VulkanRenderer::createSurface() {
    if (glfwCreateWindowSurface(instance_, window_, nullptr, &surface_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VkSurfaceKHR");
    }
}

void VulkanRenderer::pickPhysicalDevice() {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr);
    if (deviceCount == 0) {
        throw std::runtime_error("No Vulkan-capable GPU found");
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance_, &deviceCount, devices.data());

    for (const auto& dev : devices) {
        uint32_t queueFamilyCount = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &queueFamilyCount, nullptr);
        std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
        vkGetPhysicalDeviceQueueFamilyProperties(dev, &queueFamilyCount, queueFamilies.data());

        for (uint32_t i = 0; i < queueFamilyCount; ++i) {
            VkBool32 presentSupport = VK_FALSE;
            vkGetPhysicalDeviceSurfaceSupportKHR(dev, i, surface_, &presentSupport);

            if ((queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presentSupport == VK_TRUE) {
                physicalDevice_ = dev;
                graphicsQueueFamily_ = i;

                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(dev, &props);
                gpuName_ = props.deviceName;
                std::cout << "[Vulkan] GPU: " << gpuName_ << std::endl;
                return;
            }
        }
    }

    throw std::runtime_error("No suitable GPU found");
}

void VulkanRenderer::createLogicalDevice() {
    float queuePriority = 1.0f;
    VkDeviceQueueCreateInfo queueCreateInfo{};
    queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    queueCreateInfo.queueFamilyIndex = graphicsQueueFamily_;
    queueCreateInfo.queueCount = 1;
    queueCreateInfo.pQueuePriorities = &queuePriority;

    const char* deviceExtensions[] = {
        VK_KHR_SWAPCHAIN_EXTENSION_NAME
    };

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.queueCreateInfoCount = 1;
    createInfo.pQueueCreateInfos = &queueCreateInfo;
    createInfo.enabledExtensionCount = 1;
    createInfo.ppEnabledExtensionNames = deviceExtensions;

    if (vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VkDevice");
    }

    vkGetDeviceQueue(device_, graphicsQueueFamily_, 0, &graphicsQueue_);
}

void VulkanRenderer::createSwapchain() {
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &caps);

    uint32_t formatCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(physicalDevice_, surface_, &formatCount, formats.data());

    VkSurfaceFormatKHR chosenFormat = formats[0];
    for (const auto& fmt : formats) {
        if (fmt.format == VK_FORMAT_B8G8R8A8_SRGB && fmt.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosenFormat = fmt;
            break;
        }
    }

    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, presentModes.data());

    VkPresentModeKHR chosenPresentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (VkPresentModeKHR mode : presentModes) {
        if (mode == VK_PRESENT_MODE_MAILBOX_KHR) {
            chosenPresentMode = mode;
            break;
        }
    }
    if (chosenPresentMode == VK_PRESENT_MODE_FIFO_KHR) {
        for (VkPresentModeKHR mode : presentModes) {
            if (mode == VK_PRESENT_MODE_IMMEDIATE_KHR) {
                chosenPresentMode = mode;
                break;
            }
        }
    }

    VkExtent2D extent{};
    if (caps.currentExtent.width != UINT32_MAX) {
        extent = caps.currentExtent;
    } else {
        extent.width = std::clamp(width_, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(height_, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) {
        imageCount = caps.maxImageCount;
    }

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface_;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = chosenFormat.format;
    createInfo.imageColorSpace = chosenFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = caps.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = chosenPresentMode;
    createInfo.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Swapchain");
    }

    swapchainFormat_ = chosenFormat.format;
    swapchainExtent_ = extent;

    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, nullptr);
    swapchainImages_.resize(imageCount);
    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, swapchainImages_.data());

    if (hud_) {
        hud_->onSwapchainRecreated(swapchainFormat_, swapchainExtent_);
    }
}

void VulkanRenderer::createImageViews() {
    swapchainImageViews_.resize(swapchainImages_.size());
    for (size_t i = 0; i < swapchainImages_.size(); ++i) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = swapchainImages_[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = swapchainFormat_;
        viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        viewInfo.subresourceRange.baseMipLevel = 0;
        viewInfo.subresourceRange.levelCount = 1;
        viewInfo.subresourceRange.baseArrayLayer = 0;
        viewInfo.subresourceRange.layerCount = 1;

        if (vkCreateImageView(device_, &viewInfo, nullptr, &swapchainImageViews_[i]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create Swapchain ImageView");
        }
    }
}

void VulkanRenderer::createDepthResources() {
    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.extent.width = swapchainExtent_.width;
    imgInfo.extent.height = swapchainExtent_.height;
    imgInfo.extent.depth = 1;
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.format = depthFormat_;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device_, &imgInfo, nullptr, &depthImage_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create depth image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, depthImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &depthImageMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate depth image memory");
    }

    vkBindImageMemory(device_, depthImage_, depthImageMemory_, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = depthImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = depthFormat_;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(device_, &viewInfo, nullptr, &depthImageView_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create depth ImageView");
    }
}

void VulkanRenderer::createRenderPass() {
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapchainFormat_;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorRef{};
    colorRef.attachment = 0;
    colorRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = depthFormat_;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthRef{};
    depthRef.attachment = 1;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                            | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT
                            | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependency.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT
                            | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT
                             | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    std::array<VkAttachmentDescription, 2> attachments = {colorAttachment, depthAttachment};

    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    rpInfo.pAttachments = attachments.data();
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;
    rpInfo.dependencyCount = 1;
    rpInfo.pDependencies = &dependency;

    if (vkCreateRenderPass(device_, &rpInfo, nullptr, &renderPass_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create RenderPass");
    }
}

VkShaderModule VulkanRenderer::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule module = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &createInfo, nullptr, &module) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VkShaderModule");
    }
    return module;
}

void VulkanRenderer::createWorldDescriptorsAndPipeline() {
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo setLayoutInfo{};
    setLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setLayoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    setLayoutInfo.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &worldDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create World descriptor set layout");
    }

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = 2;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    poolSizes[1].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();

    if (vkCreateDescriptorPool(device_, &poolInfo, nullptr, &worldDescPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create World descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = worldDescPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &worldDescLayout_;

    if (vkAllocateDescriptorSets(device_, &allocInfo, &worldDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate World descriptor set");
    }

    auto vertCode = readBinaryFile(shaderDir_ + "/cube.vert.spv");
    auto fragCode = readBinaryFile(shaderDir_ + "/cube.frag.spv");

    VkShaderModule vertModule = createShaderModule(vertCode);
    VkShaderModule fragModule = createShaderModule(fragCode);

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";

    VkPipelineShaderStageCreateInfo fragStage{};
    fragStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStage.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStage.module = fragModule;
    fragStage.pName = "main";

    VkPipelineShaderStageCreateInfo stages[] = {vertStage, fragStage};

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(swapchainExtent_.width);
    viewport.height = static_cast<float>(swapchainExtent_.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = swapchainExtent_;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.pViewports = &viewport;
    viewportState.scissorCount = 1;
    viewportState.pScissors = &scissor;

    std::array<VkDynamicState, 2> dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };

    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_BACK_BIT;
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_FALSE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS;
    depthStencil.depthBoundsTestEnable = VK_FALSE;
    depthStencil.stencilTestEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask =
        VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments = &colorBlendAttachment;

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(ChunkPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &worldDescLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;

    if (vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &pipelineLayout_) != VK_SUCCESS) {
        vkDestroyShaderModule(device_, fragModule, nullptr);
        vkDestroyShaderModule(device_, vertModule, nullptr);
        throw std::runtime_error("Failed to create VkPipelineLayout");
    }

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 2;
    pipelineInfo.pStages = stages;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = pipelineLayout_;
    pipelineInfo.renderPass = renderPass_;
    pipelineInfo.subpass = 0;

    VkResult res = vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &graphicsPipeline_);

    vkDestroyShaderModule(device_, fragModule, nullptr);
    vkDestroyShaderModule(device_, vertModule, nullptr);

    if (res != VK_SUCCESS) {
        throw std::runtime_error("Failed to create GraphicsPipeline");
    }
}

void VulkanRenderer::createComputeDescriptorsAndPipeline() {
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[2].binding = 2;
    bindings[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutCreateInfo setLayoutInfo{};
    setLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setLayoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    setLayoutInfo.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &computeDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Compute descriptor set layout");
    }

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = 2;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();

    if (vkCreateDescriptorPool(device_, &poolInfo, nullptr, &computeDescPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Compute descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = computeDescPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &computeDescLayout_;

    if (vkAllocateDescriptorSets(device_, &allocInfo, &computeDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate Compute descriptor set");
    }

    auto compCode = readBinaryFile(shaderDir_ + "/cull.comp.spv");
    VkShaderModule compModule = createShaderModule(compCode);

    VkPipelineShaderStageCreateInfo compStage{};
    compStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    compStage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    compStage.module = compModule;
    compStage.pName = "main";

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.offset = 0;
    pushRange.size = sizeof(CullPushConstants);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &computeDescLayout_;
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pushRange;

    if (vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &computePipelineLayout_) != VK_SUCCESS) {
        vkDestroyShaderModule(device_, compModule, nullptr);
        throw std::runtime_error("Failed to create Compute pipeline layout");
    }

    VkComputePipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipelineInfo.stage = compStage;
    pipelineInfo.layout = computePipelineLayout_;

    VkResult res = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &computePipeline_);

    vkDestroyShaderModule(device_, compModule, nullptr);

    if (res != VK_SUCCESS) {
        throw std::runtime_error("Failed to create ComputePipeline");
    }
}

void VulkanRenderer::createHiZResources() {
    hizWidth_  = std::max(1u, swapchainExtent_.width  / 4);
    hizHeight_ = std::max(1u, swapchainExtent_.height / 4);

    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R32_SFLOAT;
    imgInfo.extent = {hizWidth_, hizHeight_, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(device_, &imgInfo, nullptr, &hizImage_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z image");
    }

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(device_, hizImage_, &req);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = req.size;
    allocInfo.memoryTypeIndex = findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(device_, &allocInfo, nullptr, &hizImageMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate Hi-Z memory");
    }
    vkBindImageMemory(device_, hizImage_, hizImageMemory_, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = hizImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = VK_FORMAT_R32_SFLOAT;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    if (vkCreateImageView(device_, &viewInfo, nullptr, &hizView_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z view");
    }

    VkSamplerCreateInfo sampInfo{};
    sampInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampInfo.magFilter = VK_FILTER_NEAREST;
    sampInfo.minFilter = VK_FILTER_NEAREST;
    sampInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sampInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    sampInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    if (vkCreateSampler(device_, &sampInfo, nullptr, &hizSampler_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z sampler");
    }

    if (computeDescSet_ != VK_NULL_HANDLE) {
        VkDescriptorImageInfo hizInfo{};
        hizInfo.sampler     = hizSampler_;
        hizInfo.imageView   = hizView_;
        hizInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkWriteDescriptorSet writeHiz{};
        writeHiz.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writeHiz.dstSet = computeDescSet_;
        writeHiz.dstBinding = 2;
        writeHiz.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writeHiz.descriptorCount = 1;
        writeHiz.pImageInfo = &hizInfo;
        vkUpdateDescriptorSets(device_, 1, &writeHiz, 0, nullptr);
    }
}

void VulkanRenderer::destroyHiZResources() {
    if (hizView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, hizView_, nullptr);
        hizView_ = VK_NULL_HANDLE;
    }
    if (hizImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, hizImage_, nullptr);
        hizImage_ = VK_NULL_HANDLE;
    }
    if (hizImageMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, hizImageMemory_, nullptr);
        hizImageMemory_ = VK_NULL_HANDLE;
    }
    if (hizSampler_ != VK_NULL_HANDLE) {
        vkDestroySampler(device_, hizSampler_, nullptr);
        hizSampler_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::createHiZBuildPipeline() {
    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0].binding = 0;
    bindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    bindings[1].binding = 1;
    bindings[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutCreateInfo layoutCI{};
    layoutCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutCI.bindingCount = 2;
    layoutCI.pBindings = bindings;
    if (vkCreateDescriptorSetLayout(device_, &layoutCI, nullptr, &hizBuildDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z build descriptor layout");
    }

    VkDescriptorPoolSize poolSizes[2]{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[0].descriptorCount = 1;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    poolSizes[1].descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolCI{};
    poolCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolCI.maxSets = 1;
    poolCI.poolSizeCount = 2;
    poolCI.pPoolSizes = poolSizes;
    if (vkCreateDescriptorPool(device_, &poolCI, nullptr, &hizBuildDescPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z build descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocCI{};
    allocCI.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocCI.descriptorPool = hizBuildDescPool_;
    allocCI.descriptorSetCount = 1;
    allocCI.pSetLayouts = &hizBuildDescLayout_;
    if (vkAllocateDescriptorSets(device_, &allocCI, &hizBuildDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate Hi-Z build descriptor set");
    }

    auto code = readBinaryFile(shaderDir_ + "/hiz_build.comp.spv");
    VkShaderModule mod = createShaderModule(code);

    VkPipelineShaderStageCreateInfo stage{};
    stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    stage.module = mod;
    stage.pName = "main";

    VkPipelineLayoutCreateInfo plCI{};
    plCI.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plCI.setLayoutCount = 1;
    plCI.pSetLayouts = &hizBuildDescLayout_;
    if (vkCreatePipelineLayout(device_, &plCI, nullptr, &hizBuildPipelineLayout_) != VK_SUCCESS) {
        vkDestroyShaderModule(device_, mod, nullptr);
        throw std::runtime_error("Failed to create Hi-Z build pipeline layout");
    }

    VkComputePipelineCreateInfo pipeCI{};
    pipeCI.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    pipeCI.stage = stage;
    pipeCI.layout = hizBuildPipelineLayout_;
    VkResult res = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeCI, nullptr, &hizBuildPipeline_);

    vkDestroyShaderModule(device_, mod, nullptr);

    if (res != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Hi-Z build pipeline");
    }
}

void VulkanRenderer::createFramebuffers() {
    framebuffers_.resize(swapchainImageViews_.size());
    for (size_t i = 0; i < swapchainImageViews_.size(); ++i) {
        std::array<VkImageView, 2> attachments = {
            swapchainImageViews_[i],
            depthImageView_
        };

        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass = renderPass_;
        fbInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
        fbInfo.pAttachments = attachments.data();
        fbInfo.width = swapchainExtent_.width;
        fbInfo.height = swapchainExtent_.height;
        fbInfo.layers = 1;

        if (vkCreateFramebuffer(device_, &fbInfo, nullptr, &framebuffers_[i]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create Framebuffer");
        }
    }
}

void VulkanRenderer::createCommandPoolAndBuffers() {
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;

    if (vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create CommandPool");
    }

    commandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = commandPool_;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = static_cast<uint32_t>(commandBuffers_.size());

    if (vkAllocateCommandBuffers(device_, &allocInfo, commandBuffers_.data()) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate CommandBuffers");
    }
}

uint32_t VulkanRenderer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);

    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable GPU memory type found");
}

void VulkanRenderer::createPersistentBuffer(
    VkDeviceSize size,
    VkBufferUsageFlags usage,
    VkBuffer& buffer,
    VkDeviceMemory& memory,
    void** mappedPtr
) const {
    VkBufferCreateInfo bufInfo{};
    bufInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufInfo.size = size;
    bufInfo.usage = usage;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device_, &bufInfo, nullptr, &buffer) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VkBuffer");
    }

    VkMemoryRequirements memReq{};
    vkGetBufferMemoryRequirements(device_, buffer, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(
        memReq.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
    );

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &memory) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate VkBuffer memory");
    }

    vkBindBufferMemory(device_, buffer, memory, 0);
    if (vkMapMemory(device_, memory, 0, memReq.size, 0, mappedPtr) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map VkBuffer memory");
    }
}

void VulkanRenderer::collectRetiredBuffers(bool forceAll) {
    for (auto it = retiredBuffers_.begin(); it != retiredBuffers_.end();) {
        const bool safeToFree = forceAll || (frameCounter_ >= it->retireFrame + MAX_FRAMES_IN_FLIGHT + 1);
        if (safeToFree) {
            if (it->mapped != nullptr && it->memory != VK_NULL_HANDLE) {
                vkUnmapMemory(device_, it->memory);
            }
            if (it->buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(device_, it->buffer, nullptr);
            }
            if (it->memory != VK_NULL_HANDLE) {
                vkFreeMemory(device_, it->memory, nullptr);
            }
            it = retiredBuffers_.erase(it);
        } else {
            ++it;
        }
    }
}

void VulkanRenderer::destroyAllWorldBuffers() {
    collectRetiredBuffers(true);

    if (materialUboMapped_ != nullptr && materialUboMemory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, materialUboMemory_);
        materialUboMapped_ = nullptr;
    }
    if (materialUbo_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, materialUbo_, nullptr);
        materialUbo_ = VK_NULL_HANDLE;
    }
    if (materialUboMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, materialUboMemory_, nullptr);
        materialUboMemory_ = VK_NULL_HANDLE;
    }

    if (chunkInfoSsboMapped_ != nullptr && chunkInfoSsboMemory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, chunkInfoSsboMemory_);
        chunkInfoSsboMapped_ = nullptr;
    }
    if (chunkInfoSsbo_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, chunkInfoSsbo_, nullptr);
        chunkInfoSsbo_ = VK_NULL_HANDLE;
    }
    if (chunkInfoSsboMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, chunkInfoSsboMemory_, nullptr);
        chunkInfoSsboMemory_ = VK_NULL_HANDLE;
    }

    if (indirectBufferMapped_ != nullptr && indirectBufferMemory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, indirectBufferMemory_);
        indirectBufferMapped_ = nullptr;
    }
    if (indirectBuffer_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, indirectBuffer_, nullptr);
        indirectBuffer_ = VK_NULL_HANDLE;
    }
    if (indirectBufferMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, indirectBufferMemory_, nullptr);
        indirectBufferMemory_ = VK_NULL_HANDLE;
    }

    if (quadSsboMapped_ != nullptr && quadSsboMemory_ != VK_NULL_HANDLE) {
        vkUnmapMemory(device_, quadSsboMemory_);
        quadSsboMapped_ = nullptr;
    }
    if (quadSsbo_ != VK_NULL_HANDLE) {
        vkDestroyBuffer(device_, quadSsbo_, nullptr);
        quadSsbo_ = VK_NULL_HANDLE;
    }
    if (quadSsboMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, quadSsboMemory_, nullptr);
        quadSsboMemory_ = VK_NULL_HANDLE;
    }
    quadSsboCapacityBytes_ = 0;
    totalUploadedQuads_ = 0;
    totalChunks_ = 0;
}

void VulkanRenderer::ensureQuadSsbo(VkDeviceSize requiredBytes) {
    const VkDeviceSize safeBytes = std::max<VkDeviceSize>(requiredBytes, sizeof(uint64_t));
    if (quadSsbo_ != VK_NULL_HANDLE && quadSsboCapacityBytes_ >= safeBytes) {
        return;
    }

    if (quadSsbo_ != VK_NULL_HANDLE) {
        retiredBuffers_.push_back(RetiredBuffer{quadSsbo_, quadSsboMemory_, quadSsboMapped_, frameCounter_});
        quadSsbo_ = VK_NULL_HANDLE;
        quadSsboMemory_ = VK_NULL_HANDLE;
        quadSsboMapped_ = nullptr;
        quadSsboCapacityBytes_ = 0;
    }

    const VkDeviceSize allocSize = std::max<VkDeviceSize>(safeBytes * 2, 1024ULL * 1024ULL);
    createPersistentBuffer(allocSize, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, quadSsbo_, quadSsboMemory_, &quadSsboMapped_);
    quadSsboCapacityBytes_ = allocSize;

    VkDescriptorBufferInfo ssboInfo{};
    ssboInfo.buffer = quadSsbo_;
    ssboInfo.offset = 0;
    ssboInfo.range = VK_WHOLE_SIZE;

    VkWriteDescriptorSet writeSsbo{};
    writeSsbo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writeSsbo.dstSet = worldDescSet_;
    writeSsbo.dstBinding = 0;
    writeSsbo.dstArrayElement = 0;
    writeSsbo.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writeSsbo.descriptorCount = 1;
    writeSsbo.pBufferInfo = &ssboInfo;

    vkUpdateDescriptorSets(device_, 1, &writeSsbo, 0, nullptr);
}

void VulkanRenderer::ensureChunkBuffers(uint32_t chunkCount) {
    const VkDeviceSize infoSize = static_cast<VkDeviceSize>(chunkCount) * sizeof(world::ChunkGPUInfo);
    const VkDeviceSize indirectSize = static_cast<VkDeviceSize>(chunkCount) * sizeof(VkDrawIndirectCommand);

    if (chunkInfoSsbo_ == VK_NULL_HANDLE) {
        createPersistentBuffer(
            std::max<VkDeviceSize>(infoSize * 2, 1024),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
            chunkInfoSsbo_, chunkInfoSsboMemory_, &chunkInfoSsboMapped_);
        createPersistentBuffer(
            std::max<VkDeviceSize>(indirectSize * 2, 1024),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT,
            indirectBuffer_, indirectBufferMemory_, &indirectBufferMapped_);
    }

    VkDescriptorBufferInfo chunkInfoDesc{};
    chunkInfoDesc.buffer = chunkInfoSsbo_;
    chunkInfoDesc.offset = 0;
    chunkInfoDesc.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo indirectDesc{};
    indirectDesc.buffer = indirectBuffer_;
    indirectDesc.offset = 0;
    indirectDesc.range = VK_WHOLE_SIZE;

    std::array<VkWriteDescriptorSet, 3> writes{};

    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = computeDescSet_;
    writes[0].dstBinding = 0;
    writes[0].dstArrayElement = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].descriptorCount = 1;
    writes[0].pBufferInfo = &chunkInfoDesc;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = computeDescSet_;
    writes[1].dstBinding = 1;
    writes[1].dstArrayElement = 0;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[1].descriptorCount = 1;
    writes[1].pBufferInfo = &indirectDesc;

    writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet = worldDescSet_;
    writes[2].dstBinding = 2;
    writes[2].dstArrayElement = 0;
    writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[2].descriptorCount = 1;
    writes[2].pBufferInfo = &chunkInfoDesc;

    vkUpdateDescriptorSets(device_, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);

    VkDescriptorImageInfo hizInfo{};
    hizInfo.sampler     = hizSampler_;
    hizInfo.imageView   = hizView_;
    hizInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkWriteDescriptorSet writeHiz{};
    writeHiz.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writeHiz.dstSet = computeDescSet_;
    writeHiz.dstBinding = 2;
    writeHiz.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writeHiz.descriptorCount = 1;
    writeHiz.pImageInfo = &hizInfo;
    vkUpdateDescriptorSets(device_, 1, &writeHiz, 0, nullptr);
}

void VulkanRenderer::updateMaterialTable() {
    if (materialUbo_ == VK_NULL_HANDLE) {
        createPersistentBuffer(
            sizeof(MaterialTableUbo),
            VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
            materialUbo_,
            materialUboMemory_,
            &materialUboMapped_
        );

        VkDescriptorBufferInfo uboInfo{};
        uboInfo.buffer = materialUbo_;
        uboInfo.offset = 0;
        uboInfo.range = sizeof(MaterialTableUbo);

        VkWriteDescriptorSet writeUbo{};
        writeUbo.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writeUbo.dstSet = worldDescSet_;
        writeUbo.dstBinding = 1;
        writeUbo.dstArrayElement = 0;
        writeUbo.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        writeUbo.descriptorCount = 1;
        writeUbo.pBufferInfo = &uboInfo;

        vkUpdateDescriptorSets(device_, 1, &writeUbo, 0, nullptr);
    }

    MaterialTableUbo table{};
    for (auto& c : table.colors) {
        c = glm::vec4(0.80f, 0.80f, 0.80f, 1.0f);
    }
    table.colors[static_cast<size_t>(world::BlockType::Grass)]     = glm::vec4(0.28f, 0.78f, 0.32f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Dirt)]      = glm::vec4(0.55f, 0.36f, 0.20f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Stone)]     = glm::vec4(0.52f, 0.54f, 0.58f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Glowstone)] = glm::vec4(1.00f, 0.86f, 0.42f, 1.0f);

    std::memcpy(materialUboMapped_, &table, sizeof(MaterialTableUbo));
}

void VulkanRenderer::uploadWorldQuads(const world::World& world) {
    const size_t totalQuads = world.totalQuadCount();
    const auto gpuInfos = world.getChunkGPUInfos();
    totalChunks_ = static_cast<uint32_t>(gpuInfos.size());

    if (totalQuads == 0 || totalChunks_ == 0) {
        totalUploadedQuads_ = 0;
        return;
    }

    const VkDeviceSize bytesNeeded = static_cast<VkDeviceSize>(totalQuads) * sizeof(uint64_t);
    ensureQuadSsbo(bytesNeeded);
    ensureChunkBuffers(totalChunks_);

    auto* dst = static_cast<uint64_t*>(quadSsboMapped_);
    const auto& meshes = world.chunkMeshes();
    for (size_t i = 0; i < meshes.size(); ++i) {
        const auto& mesh = meshes[i];
        if (!mesh.quads.empty()) {
            const uint32_t offset = world.quadOffsetAtIndex(i);
            std::memcpy(dst + offset, mesh.quads.data(), mesh.quads.size() * sizeof(uint64_t));
        }
    }

    std::memcpy(chunkInfoSsboMapped_, gpuInfos.data(), gpuInfos.size() * sizeof(world::ChunkGPUInfo));

    totalUploadedQuads_ = static_cast<uint32_t>(totalQuads);
}

void VulkanRenderer::createSyncObjects() {
    imageAvailableSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    renderFinishedSemaphores_.resize(MAX_FRAMES_IN_FLIGHT);
    inFlightFences_.resize(MAX_FRAMES_IN_FLIGHT);

    VkSemaphoreCreateInfo semInfo{};
    semInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (vkCreateSemaphore(device_, &semInfo, nullptr, &imageAvailableSemaphores_[i]) != VK_SUCCESS ||
            vkCreateSemaphore(device_, &semInfo, nullptr, &renderFinishedSemaphores_[i]) != VK_SUCCESS ||
            vkCreateFence(device_, &fenceInfo, nullptr, &inFlightFences_[i]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create synchronization objects");
        }
    }
}

void VulkanRenderer::cleanupSwapchain() {
    for (auto fb : framebuffers_) {
        if (fb != VK_NULL_HANDLE) {
            vkDestroyFramebuffer(device_, fb, nullptr);
        }
    }
    framebuffers_.clear();

    if (depthImageView_ != VK_NULL_HANDLE) {
        vkDestroyImageView(device_, depthImageView_, nullptr);
        depthImageView_ = VK_NULL_HANDLE;
    }
    if (depthImage_ != VK_NULL_HANDLE) {
        vkDestroyImage(device_, depthImage_, nullptr);
        depthImage_ = VK_NULL_HANDLE;
    }
    if (depthImageMemory_ != VK_NULL_HANDLE) {
        vkFreeMemory(device_, depthImageMemory_, nullptr);
        depthImageMemory_ = VK_NULL_HANDLE;
    }

    for (auto view : swapchainImageViews_) {
        if (view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_, view, nullptr);
        }
    }
    swapchainImageViews_.clear();
    swapchainImages_.clear();

    if (swapchain_ != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(device_, swapchain_, nullptr);
        swapchain_ = VK_NULL_HANDLE;
    }
}

void VulkanRenderer::recreateSwapchain() {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    while (w == 0 || h == 0) {
        glfwGetFramebufferSize(window_, &w, &h);
        glfwWaitEvents();
    }

    vkDeviceWaitIdle(device_);
    cleanupSwapchain();

    width_ = static_cast<uint32_t>(w);
    height_ = static_cast<uint32_t>(h);

    createSwapchain();
    createImageViews();
    createDepthResources();
    destroyHiZResources();
    createHiZResources();
    createFramebuffers();
}

void VulkanRenderer::recordHiZBuild(VkCommandBuffer cmd) {
    VkDescriptorImageInfo srcInfo{};
    srcInfo.sampler     = hizSampler_;
    srcInfo.imageView   = depthImageView_;
    srcInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkDescriptorImageInfo dstInfo{};
    dstInfo.imageView   = hizView_;
    dstInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet = hizBuildDescSet_;
    writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo = &srcInfo;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet = hizBuildDescSet_;
    writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    writes[1].descriptorCount = 1;
    writes[1].pImageInfo = &dstInfo;

    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
        hizBuildPipelineLayout_, 0, 1, &hizBuildDescSet_, 0, nullptr);

    const uint32_t gx = (hizWidth_  + 7u) / 8u;
    const uint32_t gy = (hizHeight_ + 7u) / 8u;
    vkCmdDispatch(cmd, gx, gy, 1);
}

void VulkanRenderer::recordCommandBuffer(
    VkCommandBuffer cmd,
    uint32_t imageIndex,
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    gui::DebugMetrics& metrics
) {
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    if (vkBeginCommandBuffer(cmd, &beginInfo) != VK_SUCCESS) {
        throw std::runtime_error("Failed to begin recording CommandBuffer");
    }

    if (hud_) {
        hud_->updateTexture(cmd, metrics);
    }

    if (totalChunks_ > 0 && computePipeline_ != VK_NULL_HANDLE) {
        CullPushConstants pc{};
        pc.viewProj = viewProj;
        pc.camPosAndEnableView = glm::vec4(camPos, frameCounter_ > 2 ? 1.0f : 0.0f);
        pc.screenParams = glm::vec4(
            static_cast<float>(swapchainExtent_.width),
            static_cast<float>(swapchainExtent_.height),
            static_cast<float>(hizWidth_),
            static_cast<float>(hizHeight_));

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
            computePipelineLayout_, 0, 1, &computeDescSet_, 0, nullptr);
        vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT,
            0, sizeof(CullPushConstants), &pc);

        const uint32_t groups = (totalChunks_ + 63u) / 64u;
        vkCmdDispatch(cmd, groups, 1, 1);

        VkMemoryBarrier barrier{};
        barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
        barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        barrier.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &barrier, 0, nullptr, 0, nullptr);
    }

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.45f, 0.68f, 0.92f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[imageIndex];
    rpBegin.renderArea.offset = {0, 0};
    rpBegin.renderArea.extent = swapchainExtent_;
    rpBegin.clearValueCount = static_cast<uint32_t>(clearValues.size());
    rpBegin.pClearValues = clearValues.data();

    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(swapchainExtent_.width);
    viewport.height = static_cast<float>(swapchainExtent_.height);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewport);

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = swapchainExtent_;
    vkCmdSetScissor(cmd, 0, 1, &scissor);

    if (totalChunks_ > 0 && totalUploadedQuads_ > 0 && quadSsbo_ != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout_, 0, 1, &worldDescSet_, 0, nullptr);

        const float sunShade = computeSunShadeFactor();
        ChunkPushConstants pc{};
        pc.viewProj = viewProj;
        pc.chunkOriginAndSun = glm::vec4(0.0f, 0.0f, 0.0f, sunShade);
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT,
            0, sizeof(ChunkPushConstants), &pc);

        vkCmdDrawIndirect(cmd, indirectBuffer_, 0, totalChunks_,
            sizeof(VkDrawIndirectCommand));
    }

    if (hud_) {
        hud_->renderInRenderPass(cmd, metrics);
    }

    vkCmdEndRenderPass(cmd);

    VkImageMemoryBarrier hizToGeneral{};
    hizToGeneral.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    hizToGeneral.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToGeneral.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToGeneral.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGeneral.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGeneral.image = hizImage_;
    hizToGeneral.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hizToGeneral.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    hizToGeneral.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &hizToGeneral);

    recordHiZBuild(cmd);

    VkImageMemoryBarrier hizToRead{};
    hizToRead.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    hizToRead.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.image = hizImage_;
    hizToRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hizToRead.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    hizToRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &hizToRead);

    if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
        throw std::runtime_error("Failed to record CommandBuffer");
    }
}

void VulkanRenderer::drawFrame(
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    const world::World& world,
    gui::DebugMetrics& metrics
) {
    ++frameCounter_;
    collectRetiredBuffers(false);

    int fbW = 0;
    int fbH = 0;
    glfwGetFramebufferSize(window_, &fbW, &fbH);
    if (fbW > 0 && fbH > 0) {
        if (framebufferResized_ ||
            static_cast<uint32_t>(fbW) != swapchainExtent_.width ||
            static_cast<uint32_t>(fbH) != swapchainExtent_.height) {
            framebufferResized_ = false;
            recreateSwapchain();
        }
    }

    vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX);

    uint32_t imageIndex = 0;
    VkResult acquireRes = vkAcquireNextImageKHR(
        device_,
        swapchain_,
        UINT64_MAX,
        imageAvailableSemaphores_[currentFrame_],
        VK_NULL_HANDLE,
        &imageIndex
    );

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return;
    }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR) {
        throw std::runtime_error("Failed to acquire next Swapchain image");
    }

    metrics.visibleChunks = totalChunks_;
    metrics.totalChunks = static_cast<uint32_t>(world.totalChunkCount());
    metrics.renderedQuads = totalUploadedQuads_;
    metrics.totalWorldQuads = static_cast<uint32_t>(world.totalQuadCount());
    metrics.renderedTriangles = totalUploadedQuads_ * 2u;
    metrics.renderedVertices = totalUploadedQuads_ * 6u;
    metrics.drawCalls = totalChunks_ > 0 ? 1u : 0u;

    vkResetFences(device_, 1, &inFlightFences_[currentFrame_]);
    vkResetCommandBuffer(commandBuffers_[currentFrame_], 0);
    recordCommandBuffer(commandBuffers_[currentFrame_], imageIndex, viewProj, camPos, metrics);

    VkSemaphore waitSemaphores[] = {imageAvailableSemaphores_[currentFrame_]};
    VkPipelineStageFlags waitStages[] = {VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT};
    VkSemaphore signalSemaphores[] = {renderFinishedSemaphores_[currentFrame_]};

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffers_[currentFrame_];
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;

    if (vkQueueSubmit(graphicsQueue_, 1, &submitInfo, inFlightFences_[currentFrame_]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to submit CommandBuffer");
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;

    VkResult presentRes = vkQueuePresentKHR(graphicsQueue_, &presentInfo);

    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR || framebufferResized_) {
        framebufferResized_ = false;
        recreateSwapchain();
    } else if (presentRes != VK_SUCCESS) {
        throw std::runtime_error("Failed to present Swapchain image");
    }

    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;
}

}
