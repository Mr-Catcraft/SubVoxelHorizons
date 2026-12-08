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

struct CullPushConstants {
    glm::mat4 viewProj;
    glm::vec4 camPosAndEnableView;
    glm::vec4 screenParams;
};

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

} // namespace

VulkanRenderer::VulkanRenderer(GLFWwindow* window, uint32_t width, uint32_t height, std::string shaderDir)
    : window_(window), width_(width), height_(height), shaderDir_(std::move(shaderDir)) {
    initVulkan();
}

VulkanRenderer::~VulkanRenderer() {
    waitIdle();

    hud_.reset();
    destroyAllWorldBuffers();

    for (size_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (imageAvailableSemaphores_[i] != VK_NULL_HANDLE) vkDestroySemaphore(device_, imageAvailableSemaphores_[i], nullptr);
        if (renderFinishedSemaphores_[i] != VK_NULL_HANDLE) vkDestroySemaphore(device_, renderFinishedSemaphores_[i], nullptr);
        if (inFlightFences_[i] != VK_NULL_HANDLE) vkDestroyFence(device_, inFlightFences_[i], nullptr);
    }

    cleanupSwapchain();

    destroyHiZResources();
    if (hizBuildPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, hizBuildPipeline_, nullptr);
    if (hizBuildPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, hizBuildPipelineLayout_, nullptr);
    if (hizBuildDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, hizBuildDescPool_, nullptr);
    if (hizBuildDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, hizBuildDescLayout_, nullptr);

    if (highlightPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, highlightPipeline_, nullptr);
    if (highlightPipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, highlightPipelineLayout_, nullptr);
    if (highlightDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, highlightDescLayout_, nullptr);

    if (commandPool_ != VK_NULL_HANDLE) vkDestroyCommandPool(device_, commandPool_, nullptr);
    if (computePipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, computePipeline_, nullptr);
    if (computePipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, computePipelineLayout_, nullptr);
    if (computeDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, computeDescPool_, nullptr);
    if (computeDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, computeDescLayout_, nullptr);
    if (graphicsPipeline_ != VK_NULL_HANDLE) vkDestroyPipeline(device_, graphicsPipeline_, nullptr);
    if (pipelineLayout_ != VK_NULL_HANDLE) vkDestroyPipelineLayout(device_, pipelineLayout_, nullptr);
    if (worldDescPool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(device_, worldDescPool_, nullptr);
    if (worldDescLayout_ != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(device_, worldDescLayout_, nullptr);
    if (renderPass_ != VK_NULL_HANDLE) vkDestroyRenderPass(device_, renderPass_, nullptr);
    if (device_ != VK_NULL_HANDLE) vkDestroyDevice(device_, nullptr);
    if (surface_ != VK_NULL_HANDLE) vkDestroySurfaceKHR(instance_, surface_, nullptr);
    if (instance_ != VK_NULL_HANDLE) vkDestroyInstance(instance_, nullptr);
}

void VulkanRenderer::waitIdle() {
    if (device_ != VK_NULL_HANDLE) vkDeviceWaitIdle(device_);
}

void VulkanRenderer::onResize(uint32_t width, uint32_t height) {
    width_ = width;
    height_ = height;
    framebufferResized_ = true;
}

std::string VulkanRenderer::gpuName() const { return gpuName_; }
VkExtent2D VulkanRenderer::swapchainExtent() const { return swapchainExtent_; }

void VulkanRenderer::initVulkan() {
    createInstance();
    createSurface();
    pickPhysicalDevice();
    createLogicalDevice();
    createSwapchain();
    createImageViews();
    createDepthResources();
    createRenderPass();
    hud_ = std::make_unique<gui::DebugHud>(physicalDevice_, device_, graphicsQueue_, graphicsQueueFamily_, renderPass_, shaderDir_);
    hud_->onSwapchainRecreated(swapchainFormat_, swapchainExtent_);
    createWorldDescriptorsAndPipeline();
    createComputeDescriptorsAndPipeline();
    createCommandPoolAndBuffers();
    createHiZResources();
    createHiZBuildPipeline();
    createHighlightPipeline();
    ensureQuadSsbo(1024ULL * 1024ULL);
    updateMaterialTable();
    createFramebuffers();
    createSyncObjects();
}

void VulkanRenderer::createInstance() {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "Voxel Game";
    appInfo.apiVersion = VK_API_VERSION_1_2;

    uint32_t glfwExtCount = 0;
    const char** glfwExts = glfwGetRequiredInstanceExtensions(&glfwExtCount);

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = glfwExtCount;
    createInfo.ppEnabledExtensionNames = glfwExts;

    if (vkCreateInstance(&createInfo, nullptr, &instance_) != VK_SUCCESS)
        throw std::runtime_error("Failed to create VkInstance");
}

void VulkanRenderer::createSurface() {
    if (glfwCreateWindowSurface(instance_, window_, nullptr, &surface_) != VK_SUCCESS)
        throw std::runtime_error("Failed to create VkSurfaceKHR");
}

void VulkanRenderer::pickPhysicalDevice() {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance_, &deviceCount, nullptr);
    if (deviceCount == 0) throw std::runtime_error("No Vulkan-capable GPU found");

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
            if ((queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) && presentSupport) {
                physicalDevice_ = dev;
                graphicsQueueFamily_ = i;
                VkPhysicalDeviceProperties props{};
                vkGetPhysicalDeviceProperties(dev, &props);
                gpuName_ = props.deviceName;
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

    const char* deviceExtensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.queueCreateInfoCount = 1;
    createInfo.pQueueCreateInfos = &queueCreateInfo;
    createInfo.enabledExtensionCount = 1;
    createInfo.ppEnabledExtensionNames = deviceExtensions;

    if (vkCreateDevice(physicalDevice_, &createInfo, nullptr, &device_) != VK_SUCCESS)
        throw std::runtime_error("Failed to create VkDevice");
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
            chosenFormat = fmt; break;
        }
    }

    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, nullptr);
    std::vector<VkPresentModeKHR> presentModes(presentModeCount);
    vkGetPhysicalDeviceSurfacePresentModesKHR(physicalDevice_, surface_, &presentModeCount, presentModes.data());

    VkPresentModeKHR chosenPresentMode = VK_PRESENT_MODE_FIFO_KHR;
    for (VkPresentModeKHR mode : presentModes) {
        if (mode == VK_PRESENT_MODE_MAILBOX_KHR) { chosenPresentMode = mode; break; }
    }

    VkExtent2D extent{};
    if (caps.currentExtent.width != UINT32_MAX) extent = caps.currentExtent;
    else {
        extent.width = std::clamp(width_, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(height_, caps.minImageExtent.height, caps.maxImageExtent.height);
    }

    uint32_t imageCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imageCount > caps.maxImageCount) imageCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface_;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = chosenFormat.format;
    createInfo.imageColorSpace = chosenFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = caps.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = chosenPresentMode;
    createInfo.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_) != VK_SUCCESS)
        throw std::runtime_error("Failed to create Swapchain");

    swapchainFormat_ = chosenFormat.format;
    swapchainExtent_ = extent;

    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, nullptr);
    swapchainImages_.resize(imageCount);
    vkGetSwapchainImagesKHR(device_, swapchain_, &imageCount, swapchainImages_.data());

    if (hud_) hud_->onSwapchainRecreated(swapchainFormat_, swapchainExtent_);
}

void VulkanRenderer::createImageViews() {
    swapchainImageViews_.resize(swapchainImages_.size());
    for (size_t i = 0; i < swapchainImages_.size(); ++i) {
        VkImageViewCreateInfo viewInfo{};
        viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        viewInfo.image = swapchainImages_[i];
        viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        viewInfo.format = swapchainFormat_;
        viewInfo.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCreateImageView(device_, &viewInfo, nullptr, &swapchainImageViews_[i]);
    }
}

void VulkanRenderer::createDepthResources() {
    VkImageCreateInfo imgInfo{};
    imgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.extent = {swapchainExtent_.width, swapchainExtent_.height, 1};
    imgInfo.mipLevels = 1;
    imgInfo.arrayLayers = 1;
    imgInfo.format = depthFormat_;
    imgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imgInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateImage(device_, &imgInfo, nullptr, &depthImage_);

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, depthImage_, &memReq);
    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    vkAllocateMemory(device_, &allocInfo, nullptr, &depthImageMemory_);
    vkBindImageMemory(device_, depthImage_, depthImageMemory_, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = depthImage_;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = depthFormat_;
    viewInfo.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    vkCreateImageView(device_, &viewInfo, nullptr, &depthImageView_);
}

void VulkanRenderer::createRenderPass() {
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapchainFormat_;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

    VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};

    VkAttachmentDescription depthAttachment{};
    depthAttachment.format = depthFormat_;
    depthAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    depthAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    depthAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
    dependency.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_MEMORY_READ_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;

    std::array<VkAttachmentDescription, 2> attachments = {colorAttachment, depthAttachment};
    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = 2;
    rpInfo.pAttachments = attachments.data();
    rpInfo.subpassCount = 1;
    rpInfo.pSubpasses = &subpass;
    rpInfo.dependencyCount = 1;
    rpInfo.pDependencies = &dependency;
    vkCreateRenderPass(device_, &rpInfo, nullptr, &renderPass_);
}

VkShaderModule VulkanRenderer::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    createInfo.codeSize = code.size();
    createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule module;
    vkCreateShaderModule(device_, &createInfo, nullptr, &module);
    return module;
}

void VulkanRenderer::createWorldDescriptorsAndPipeline() {
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo setLayoutInfo{};
    setLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    setLayoutInfo.bindingCount = 3;
    setLayoutInfo.pBindings = bindings.data();
    vkCreateDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &worldDescLayout_);

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    poolSizes[1] = {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1};

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.maxSets = 1;
    poolInfo.poolSizeCount = 2;
    poolInfo.pPoolSizes = poolSizes.data();
    vkCreateDescriptorPool(device_, &poolInfo, nullptr, &worldDescPool_);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = worldDescPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &worldDescLayout_;
    vkAllocateDescriptorSets(device_, &allocInfo, &worldDescSet_);

    auto vertModule = createShaderModule(readBinaryFile(shaderDir_ + "/cube.vert.spv"));
    auto fragModule = createShaderModule(readBinaryFile(shaderDir_ + "/cube.frag.spv"));

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertModule, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragModule, "main", nullptr};

    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rast.polygonMode = VK_POLYGON_MODE_FILL;
    rast.lineWidth = 1.0f;
    rast.cullMode = VK_CULL_MODE_BACK_BIT;
    rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo dss{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    dss.depthTestEnable = VK_TRUE; dss.depthWriteEnable = VK_TRUE; dss.depthCompareOp = VK_COMPARE_OP_LESS;
    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xF;
    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, nullptr, 0, VK_FALSE, VK_LOGIC_OP_COPY, 1, &cba};
    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;

    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(ChunkPushConstants)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1; plci.pSetLayouts = &worldDescLayout_;
    plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &push;
    vkCreatePipelineLayout(device_, &plci, nullptr, &pipelineLayout_);

    VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pci.stageCount = 2; pci.pStages = stages;
    pci.pVertexInputState = &vin; pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp; pci.pRasterizationState = &rast;
    pci.pMultisampleState = &ms; pci.pDepthStencilState = &dss;
    pci.pColorBlendState = &cb; pci.pDynamicState = &ds;
    pci.layout = pipelineLayout_; pci.renderPass = renderPass_;
    vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pci, nullptr, &graphicsPipeline_);

    vkDestroyShaderModule(device_, vertModule, nullptr);
    vkDestroyShaderModule(device_, fragModule, nullptr);
}

void VulkanRenderer::createComputeDescriptorsAndPipeline() {
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[2] = {2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo setLayoutInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    setLayoutInfo.bindingCount = 3; setLayoutInfo.pBindings = bindings.data();
    vkCreateDescriptorSetLayout(device_, &setLayoutInfo, nullptr, &computeDescLayout_);

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0] = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2};
    poolSizes[1] = {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
    VkDescriptorPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    poolInfo.maxSets = 1; poolInfo.poolSizeCount = 2; poolInfo.pPoolSizes = poolSizes.data();
    vkCreateDescriptorPool(device_, &poolInfo, nullptr, &computeDescPool_);

    VkDescriptorSetAllocateInfo allocInfo{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    allocInfo.descriptorPool = computeDescPool_; allocInfo.descriptorSetCount = 1; allocInfo.pSetLayouts = &computeDescLayout_;
    vkAllocateDescriptorSets(device_, &allocInfo, &computeDescSet_);

    auto compModule = createShaderModule(readBinaryFile(shaderDir_ + "/cull.comp.spv"));
    VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, compModule, "main", nullptr};

    VkPushConstantRange push{VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(CullPushConstants)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1; plci.pSetLayouts = &computeDescLayout_;
    plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &push;
    vkCreatePipelineLayout(device_, &plci, nullptr, &computePipelineLayout_);

    VkComputePipelineCreateInfo pci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    pci.stage = stage; pci.layout = computePipelineLayout_;
    vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pci, nullptr, &computePipeline_);
    vkDestroyShaderModule(device_, compModule, nullptr);
}

void VulkanRenderer::createHiZResources() {
    hizWidth_  = std::max(1u, swapchainExtent_.width  / 4);
    hizHeight_ = std::max(1u, swapchainExtent_.height / 4);

    VkImageCreateInfo imgInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    imgInfo.imageType = VK_IMAGE_TYPE_2D;
    imgInfo.format = VK_FORMAT_R32_SFLOAT;
    imgInfo.extent = {hizWidth_, hizHeight_, 1};
    imgInfo.mipLevels = 1; imgInfo.arrayLayers = 1;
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

    VkImageViewCreateInfo vi{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
    vi.image = hizImage_; vi.viewType = VK_IMAGE_VIEW_TYPE_2D; vi.format = VK_FORMAT_R32_SFLOAT;
    vi.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCreateImageView(device_, &vi, nullptr, &hizView_);

    VkSamplerCreateInfo si{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    si.magFilter = VK_FILTER_NEAREST; si.minFilter = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    si.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    vkCreateSampler(device_, &si, nullptr, &hizSampler_);

    if (computeDescSet_ != VK_NULL_HANDLE) {
        VkDescriptorImageInfo hizInfo{hizSampler_, hizView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet writeHiz{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
        writeHiz.dstSet = computeDescSet_; writeHiz.dstBinding = 2;
        writeHiz.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writeHiz.descriptorCount = 1; writeHiz.pImageInfo = &hizInfo;
        vkUpdateDescriptorSets(device_, 1, &writeHiz, 0, nullptr);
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
    toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    toDst.srcAccessMask = 0;
    toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toDst);

    VkClearColorValue clearColor{};
    clearColor.float32[0] = 1.0f;
    VkImageSubresourceRange range{VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    vkCmdClearColorImage(cmd, hizImage_, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &clearColor, 1, &range);

    VkImageMemoryBarrier toRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    toRead.image = hizImage_;
    toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &toRead);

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

void VulkanRenderer::destroyHiZResources() {
    if (hizView_) { vkDestroyImageView(device_, hizView_, nullptr); hizView_ = VK_NULL_HANDLE; }
    if (hizImage_) { vkDestroyImage(device_, hizImage_, nullptr); hizImage_ = VK_NULL_HANDLE; }
    if (hizImageMemory_) { vkFreeMemory(device_, hizImageMemory_, nullptr); hizImageMemory_ = VK_NULL_HANDLE; }
    if (hizSampler_) { vkDestroySampler(device_, hizSampler_, nullptr); hizSampler_ = VK_NULL_HANDLE; }
}

void VulkanRenderer::createHiZBuildPipeline() {
    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0] = {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};
    bindings[1] = {1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr};

    VkDescriptorSetLayoutCreateInfo lci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    lci.bindingCount = 2; lci.pBindings = bindings;
    vkCreateDescriptorSetLayout(device_, &lci, nullptr, &hizBuildDescLayout_);

    VkDescriptorPoolSize ps[2] = {{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1}};
    VkDescriptorPoolCreateInfo pci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pci.maxSets = 1; pci.poolSizeCount = 2; pci.pPoolSizes = ps;
    vkCreateDescriptorPool(device_, &pci, nullptr, &hizBuildDescPool_);

    VkDescriptorSetAllocateInfo ai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    ai.descriptorPool = hizBuildDescPool_; ai.descriptorSetCount = 1; ai.pSetLayouts = &hizBuildDescLayout_;
    vkAllocateDescriptorSets(device_, &ai, &hizBuildDescSet_);

    auto mod = createShaderModule(readBinaryFile(shaderDir_ + "/hiz_build.comp.spv"));
    VkPipelineShaderStageCreateInfo stage{VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_COMPUTE_BIT, mod, "main", nullptr};

    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1; plci.pSetLayouts = &hizBuildDescLayout_;
    vkCreatePipelineLayout(device_, &plci, nullptr, &hizBuildPipelineLayout_);

    VkComputePipelineCreateInfo cpci{VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO};
    cpci.stage = stage; cpci.layout = hizBuildPipelineLayout_;
    vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &cpci, nullptr, &hizBuildPipeline_);
    vkDestroyShaderModule(device_, mod, nullptr);
}

void VulkanRenderer::createHighlightPipeline() {
    VkDescriptorSetLayoutCreateInfo emptyCI{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    vkCreateDescriptorSetLayout(device_, &emptyCI, nullptr, &highlightDescLayout_);

    VkPushConstantRange push{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(HighlightPushConstants)};
    VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    plci.setLayoutCount = 1; plci.pSetLayouts = &highlightDescLayout_;
    plci.pushConstantRangeCount = 1; plci.pPushConstantRanges = &push;
    vkCreatePipelineLayout(device_, &plci, nullptr, &highlightPipelineLayout_);

    auto vert = createShaderModule(readBinaryFile(shaderDir_ + "/highlight.vert.spv"));
    auto frag = createShaderModule(readBinaryFile(shaderDir_ + "/highlight.frag.spv"));

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vert, "main", nullptr};
    stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, frag, "main", nullptr};

    VkPipelineVertexInputStateCreateInfo vin{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    ia.topology = VK_PRIMITIVE_TOPOLOGY_LINE_LIST;

    VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, nullptr, 0, 1, nullptr, 1, nullptr};
    VkPipelineRasterizationStateCreateInfo rast{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    rast.polygonMode = VK_POLYGON_MODE_FILL; rast.lineWidth = 2.0f;
    rast.cullMode = VK_CULL_MODE_NONE; rast.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo dss{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    dss.depthTestEnable = VK_TRUE; dss.depthWriteEnable = VK_FALSE; dss.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendAttachmentState cba{};
    cba.colorWriteMask = 0xF;
    cba.blendEnable = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    cb.attachmentCount = 1; cb.pAttachments = &cba;

    VkDynamicState dyn[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    ds.dynamicStateCount = 2; ds.pDynamicStates = dyn;

    VkGraphicsPipelineCreateInfo pci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    pci.stageCount = 2; pci.pStages = stages;
    pci.pVertexInputState = &vin; pci.pInputAssemblyState = &ia;
    pci.pViewportState = &vp; pci.pRasterizationState = &rast;
    pci.pMultisampleState = &ms; pci.pDepthStencilState = &dss;
    pci.pColorBlendState = &cb; pci.pDynamicState = &ds;
    pci.layout = highlightPipelineLayout_; pci.renderPass = renderPass_;
    vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pci, nullptr, &highlightPipeline_);

    vkDestroyShaderModule(device_, vert, nullptr);
    vkDestroyShaderModule(device_, frag, nullptr);
}

void VulkanRenderer::createFramebuffers() {
    framebuffers_.resize(swapchainImageViews_.size());
    for (size_t i = 0; i < swapchainImageViews_.size(); ++i) {
        std::array<VkImageView, 2> attachments = {swapchainImageViews_[i], depthImageView_};
        VkFramebufferCreateInfo fb{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        fb.renderPass = renderPass_; fb.attachmentCount = 2; fb.pAttachments = attachments.data();
        fb.width = swapchainExtent_.width; fb.height = swapchainExtent_.height; fb.layers = 1;
        vkCreateFramebuffer(device_, &fb, nullptr, &framebuffers_[i]);
    }
}

void VulkanRenderer::createCommandPoolAndBuffers() {
    VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = graphicsQueueFamily_;
    vkCreateCommandPool(device_, &poolInfo, nullptr, &commandPool_);

    commandBuffers_.resize(MAX_FRAMES_IN_FLIGHT);
    VkCommandBufferAllocateInfo ai{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    ai.commandPool = commandPool_; ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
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

uint32_t VulkanRenderer::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1 << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) return i;
    }
    throw std::runtime_error("No suitable memory type");
}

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
    table.colors[static_cast<size_t>(world::BlockType::Grass)] = glm::vec4(0.28f, 0.78f, 0.32f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Dirt)] = glm::vec4(0.55f, 0.36f, 0.20f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Stone)] = glm::vec4(0.52f, 0.54f, 0.58f, 1.0f);
    table.colors[static_cast<size_t>(world::BlockType::Glowstone)] = glm::vec4(1.00f, 0.86f, 0.42f, 1.0f);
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

void VulkanRenderer::cleanupSwapchain() {
    for (auto fb : framebuffers_) if (fb) vkDestroyFramebuffer(device_, fb, nullptr);
    framebuffers_.clear();
    if (depthImageView_) { vkDestroyImageView(device_, depthImageView_, nullptr); depthImageView_ = VK_NULL_HANDLE; }
    if (depthImage_) { vkDestroyImage(device_, depthImage_, nullptr); depthImage_ = VK_NULL_HANDLE; }
    if (depthImageMemory_) { vkFreeMemory(device_, depthImageMemory_, nullptr); depthImageMemory_ = VK_NULL_HANDLE; }
    for (auto v : swapchainImageViews_) if (v) vkDestroyImageView(device_, v, nullptr);
    swapchainImageViews_.clear(); swapchainImages_.clear();
    if (swapchain_) { vkDestroySwapchainKHR(device_, swapchain_, nullptr); swapchain_ = VK_NULL_HANDLE; }
}

void VulkanRenderer::recreateSwapchain() {
    int w = 0, h = 0;
    glfwGetFramebufferSize(window_, &w, &h);
    while (w == 0 || h == 0) { glfwGetFramebufferSize(window_, &w, &h); glfwWaitEvents(); }
    vkDeviceWaitIdle(device_);
    cleanupSwapchain();
    width_ = w; height_ = h;
    createSwapchain();
    createImageViews();
    createDepthResources();
    destroyHiZResources();
    createHiZResources();
    createFramebuffers();
}

void VulkanRenderer::recordHiZBuild(VkCommandBuffer cmd) {
    VkDescriptorImageInfo srcInfo{hizSampler_, depthImageView_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    VkDescriptorImageInfo dstInfo{VK_NULL_HANDLE, hizView_, VK_IMAGE_LAYOUT_GENERAL};

    VkWriteDescriptorSet writes[2]{};
    writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[0].dstSet = hizBuildDescSet_; writes[0].dstBinding = 0;
    writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER; writes[0].descriptorCount = 1; writes[0].pImageInfo = &srcInfo;

    writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET; writes[1].dstSet = hizBuildDescSet_; writes[1].dstBinding = 1;
    writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE; writes[1].descriptorCount = 1; writes[1].pImageInfo = &dstInfo;

    vkUpdateDescriptorSets(device_, 2, writes, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipelineLayout_, 0, 1, &hizBuildDescSet_, 0, nullptr);
    vkCmdDispatch(cmd, (hizWidth_ + 7) / 8, (hizHeight_ + 7) / 8, 1);
}

void VulkanRenderer::recordCommandBuffer(
    VkCommandBuffer cmd, uint32_t imageIndex, const glm::mat4& viewProj,
    const glm::vec3& camPos, const glm::vec4& highlightBlock,
    const std::vector<world::ChunkMeshUpdate>& updates, gui::DebugMetrics& metrics)
{
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmd, &beginInfo);

    if (hud_) hud_->updateTexture(cmd, metrics);

    if (!updates.empty()) {
        for (const auto& upd : updates) {
            const uint32_t slot = upd.slotIndex;
            if (slot == world::ChunkSlotAllocator::INVALID_SLOT) continue;

            world::ChunkGPUInfo info{};
            info.aabbMin = glm::vec4(0.0f);
            info.aabbMax = glm::vec4(0.0f);
            info.offsetCount = glm::uvec4(
                slot * world::World::QUAD_SLOT_CAPACITY, 0u, 0u, 0u);

            if (!upd.mesh.quads.empty()) {
                info.aabbMin = glm::vec4(
                    static_cast<float>(upd.coord.x * world::CHUNK_SIZE_X),
                    static_cast<float>(upd.coord.y * world::CHUNK_SIZE_Y),
                    static_cast<float>(upd.coord.z * world::CHUNK_SIZE_Z),
                    0.0f);
                info.aabbMax = info.aabbMin + glm::vec4(
                    static_cast<float>(world::CHUNK_SIZE_X),
                    static_cast<float>(world::CHUNK_SIZE_Y),
                    static_cast<float>(world::CHUNK_SIZE_Z), 0.0f);
                info.offsetCount.y = static_cast<uint32_t>(upd.mesh.quads.size());

                const VkDeviceSize byteSize =
                    static_cast<VkDeviceSize>(upd.mesh.quads.size()) * sizeof(uint64_t);
                const VkDeviceSize byteOffset =
                    static_cast<VkDeviceSize>(info.offsetCount.x) * sizeof(uint64_t);
                vkCmdUpdateBuffer(cmd, quadSsbo_, byteOffset, byteSize, upd.mesh.quads.data());
            }

            vkCmdUpdateBuffer(cmd, chunkInfoSsbo_,
                static_cast<VkDeviceSize>(slot) * sizeof(world::ChunkGPUInfo),
                sizeof(world::ChunkGPUInfo), &info);
        }
        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT |
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT |
            VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &bar, 0, nullptr, 0, nullptr);
    }

    if (totalChunks_ > 0 && computePipeline_ != VK_NULL_HANDLE) {
        CullPushConstants pc{};
        pc.viewProj = viewProj;
        pc.camPosAndEnableView = glm::vec4(camPos, 1.0f);
        pc.screenParams = glm::vec4(
            static_cast<float>(swapchainExtent_.width),
            static_cast<float>(swapchainExtent_.height),
            static_cast<float>(hizWidth_),
            static_cast<float>(hizHeight_));
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE,
            computePipelineLayout_, 0, 1, &computeDescSet_, 0, nullptr);
        vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT,
            0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (totalChunks_ + 63) / 64, 1, 1);

        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &bar, 0, nullptr, 0, nullptr);
    }

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.45f, 0.68f, 0.92f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rpBegin.renderPass = renderPass_; rpBegin.framebuffer = framebuffers_[imageIndex];
    rpBegin.renderArea = {{0, 0}, swapchainExtent_};
    rpBegin.clearValueCount = 2; rpBegin.pClearValues = clearValues.data();
    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0, 0, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, swapchainExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);

    if (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelineLayout_, 0, 1, &worldDescSet_, 0, nullptr);
        ChunkPushConstants pc{};
        pc.viewProj = viewProj;
        pc.chunkOriginAndSun = glm::vec4(0.0f, 0.0f, 0.0f, computeSunShadeFactor());
        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT,
            0, sizeof(pc), &pc);
        vkCmdDrawIndirect(cmd, indirectBuffer_, 0, totalChunks_, sizeof(VkDrawIndirectCommand));
    }

    if (highlightBlock.w > 0.5f) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, highlightPipeline_);
        HighlightPushConstants hpc{viewProj, highlightBlock};
        vkCmdPushConstants(cmd, highlightPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT,
            0, sizeof(hpc), &hpc);
        vkCmdDraw(cmd, 24, 1, 0, 0);
    }

    if (hud_) hud_->renderInRenderPass(cmd, metrics);
    vkCmdEndRenderPass(cmd);

    VkImageMemoryBarrier hizToGen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToGen.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToGen.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToGen.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.image = hizImage_;
    hizToGen.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hizToGen.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    hizToGen.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &hizToGen);

    recordHiZBuild(cmd);

    VkImageMemoryBarrier hizToRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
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

    vkEndCommandBuffer(cmd);
}

void VulkanRenderer::drawFrame(
    const glm::mat4& viewProj, const glm::vec3& camPos,
    const world::World& world, gui::DebugMetrics& metrics, const glm::vec4& highlightBlock)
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
    }

    vkWaitForFences(device_, 1, &inFlightFences_[currentFrame_], VK_TRUE, UINT64_MAX);
    uint32_t imageIndex;
    VkResult acquireRes = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
        imageAvailableSemaphores_[currentFrame_], VK_NULL_HANDLE, &imageIndex);

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return; }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error("Failed to acquire Swapchain image");

    const uint32_t worldQuads = static_cast<uint32_t>(world.totalQuadCount());
    metrics.visibleChunks = totalChunks_;
    metrics.totalChunks = static_cast<uint32_t>(world.totalChunkCount());
    metrics.renderedQuads = worldQuads;
    metrics.totalWorldQuads = worldQuads;
    metrics.renderedTriangles = worldQuads * 2u;
    metrics.renderedVertices = worldQuads * 6u;
    metrics.drawCalls = (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) ? 1u : 0u;

    vkResetFences(device_, 1, &inFlightFences_[currentFrame_]);
    vkResetCommandBuffer(commandBuffers_[currentFrame_], 0);
    recordCommandBuffer(commandBuffers_[currentFrame_], imageIndex, viewProj, camPos,
        highlightBlock, world.pendingUpdates(), metrics);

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

    VkPresentInfoKHR presentInfo{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = &swapchain_;
    presentInfo.pImageIndices = &imageIndex;
    VkResult presentRes = vkQueuePresentKHR(graphicsQueue_, &presentInfo);

    if (presentRes == VK_ERROR_OUT_OF_DATE_KHR || presentRes == VK_SUBOPTIMAL_KHR || framebufferResized_) {
        framebufferResized_ = false;
        recreateSwapchain();
    }

    currentFrame_ = (currentFrame_ + 1) % MAX_FRAMES_IN_FLIGHT;
}

} // namespace core
