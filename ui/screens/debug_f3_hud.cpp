#include "ui/screens/debug_f3_hud.hpp"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <psapi.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#endif

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <thread>

namespace ui {

namespace {

std::vector<char> readBinaryFile(const std::string& path) {
    std::ifstream file(path, std::ios::ate | std::ios::binary);
    if (!file.is_open()) {
        throw std::runtime_error("Failed to open HUD shader file: " + path);
    }
    const size_t fileSize = static_cast<size_t>(file.tellg());
    std::vector<char> buffer(fileSize);
    file.seekg(0);
    file.read(buffer.data(), static_cast<std::streamsize>(fileSize));
    return buffer;
}

uint64_t now100ns() {
#ifdef _WIN32
    FILETIME ft{};
    GetSystemTimeAsFileTime(&ft);
    ULARGE_INTEGER u{};
    u.LowPart = ft.dwLowDateTime;
    u.HighPart = ft.dwHighDateTime;
    return u.QuadPart;
#else
    return 0;
#endif
}

uint64_t processTime100ns() {
#ifdef _WIN32
    FILETIME createTime{}, exitTime{}, kernelTime{}, userTime{};
    if (!GetProcessTimes(GetCurrentProcess(), &createTime, &exitTime, &kernelTime, &userTime)) {
        return 0;
    }
    ULARGE_INTEGER k{};
    k.LowPart = kernelTime.dwLowDateTime;
    k.HighPart = kernelTime.dwHighDateTime;
    ULARGE_INTEGER u{};
    u.LowPart = userTime.dwLowDateTime;
    u.HighPart = userTime.dwHighDateTime;
    return k.QuadPart + u.QuadPart;
#else
    return 0;
#endif
}

uint64_t queryProcessRamMb() {
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc), sizeof(pmc))) {
        return static_cast<uint64_t>(pmc.WorkingSetSize / (1024ULL * 1024ULL));
    }
#endif
    return 0;
}

uint64_t queryProcessVramMb() {
#ifdef _WIN32
    Microsoft::WRL::ComPtr<IDXGIFactory4> factory;
    if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
        return 0;
    }
    Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter1) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        if (FAILED(adapter1->GetDesc1(&desc))) {
            continue;
        }
        if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
            continue;
        }
        Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
        if (SUCCEEDED(adapter1.As(&adapter3))) {
            DXGI_QUERY_VIDEO_MEMORY_INFO memInfo{};
            if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &memInfo))) {
                return static_cast<uint64_t>(memInfo.CurrentUsage / (1024ULL * 1024ULL));
            }
        }
    }
#endif
    return 0;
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

std::string buildMetricsSignature(const DebugMetrics& m) {
    std::ostringstream oss;
    oss << m.visible << "|"
        << static_cast<int>(std::llround(m.fps)) << "|"
        << std::fixed << std::setprecision(1) << m.frameMs;
    if (m.visible) {
        oss << "|" << m.width << "x" << m.height
            << "|" << m.gpuName << "|" << m.cpuName
            << "|" << std::setprecision(1) << m.processCpuPercent
            << "|" << m.processRamMb << "|" << m.processVramMb
            << "|" << std::setprecision(1) << m.camX << "," << m.camY << "," << m.camZ
            << "|" << m.visibleChunks << "/" << m.totalChunks
            << "|" << m.renderedQuads << "/" << m.totalWorldQuads
            << "|" << m.renderedTriangles << "|" << m.drawCalls
            << "|" << m.currentBiome;
    }
    return oss.str();
}

std::vector<std::string> buildHudLines(const DebugMetrics& metrics) {
    std::vector<std::string> lines;
    {
        std::ostringstream oss;
        oss << "FPS: " << static_cast<int>(std::llround(metrics.fps))
            << " (" << std::fixed << std::setprecision(1) << metrics.frameMs << " MS)";
        lines.push_back(oss.str());
    }

    if (metrics.visible) {
        lines.push_back("RES: " + std::to_string(metrics.width) + "X" + std::to_string(metrics.height));
        lines.push_back("BIOME: " + metrics.currentBiome);
        lines.push_back("CHUNKS: " + std::to_string(metrics.visibleChunks) + "/" + std::to_string(metrics.totalChunks));
        lines.push_back("QUADS: " + std::to_string(metrics.renderedQuads) + "/" + std::to_string(metrics.totalWorldQuads));
        lines.push_back("TRIS: " + std::to_string(metrics.renderedTriangles) + " | DRAWS: " + std::to_string(metrics.drawCalls));
        lines.push_back("GPU: " + metrics.gpuName + " (" + std::to_string(metrics.processVramMb) + " MB)");
        {
            std::ostringstream oss;
            oss << "CPU: " << metrics.cpuName << " ("
                << std::fixed << std::setprecision(1) << metrics.processCpuPercent << "%)";
            lines.push_back(oss.str());
        }
        lines.push_back("RAM: " + std::to_string(metrics.processRamMb) + " MB");
        {
            std::ostringstream oss;
            oss << "XYZ: " << std::fixed << std::setprecision(1)
                << metrics.camX << " / " << metrics.camY << " / " << metrics.camZ;
            lines.push_back(oss.str());
        }
    }

    return lines;
}

}

ProcessMonitor::ProcessMonitor() {
    const unsigned int cores = std::thread::hardware_concurrency();
    cpuCores_ = cores > 0 ? static_cast<uint32_t>(cores) : 1u;
    prevProcTime100ns_ = processTime100ns();
    prevWallTime100ns_ = now100ns();
    ramMb_ = queryProcessRamMb();
    vramMb_ = queryProcessVramMb();
    initialized_ = true;
}

ProcessMonitor::~ProcessMonitor() = default;

void ProcessMonitor::update(double dtSeconds) {
    if (!initialized_) {
        prevProcTime100ns_ = processTime100ns();
        prevWallTime100ns_ = now100ns();
        initialized_ = true;
    }

    const uint64_t curProc = processTime100ns();
    const uint64_t curWall = now100ns();

    if (curWall > prevWallTime100ns_ && curProc >= prevProcTime100ns_) {
        const double procDelta = static_cast<double>(curProc - prevProcTime100ns_);
        const double wallDelta = static_cast<double>(curWall - prevWallTime100ns_);
        const double pct = (procDelta / (wallDelta * static_cast<double>(cpuCores_))) * 100.0;
        cpuPercent_ = std::clamp(pct, 0.0, 100.0);
    } else if (dtSeconds > 0.0) {
        cpuPercent_ = std::clamp(cpuPercent_, 0.0, 100.0);
    }

    prevProcTime100ns_ = curProc;
    prevWallTime100ns_ = curWall;
    ramMb_ = queryProcessRamMb();
    vramMb_ = queryProcessVramMb();
}

double ProcessMonitor::cpuPercent() const {
    return cpuPercent_;
}

uint64_t ProcessMonitor::ramMb() const {
    return ramMb_;
}

uint64_t ProcessMonitor::vramMb() const {
    return vramMb_;
}

DebugHud::DebugHud(
    VkPhysicalDevice physicalDevice,
    VkDevice device,
    VkQueue graphicsQueue,
    uint32_t graphicsQueueFamily,
    VkRenderPass renderPass,
    const std::string& shaderDir
)
    : physicalDevice_(physicalDevice),
      device_(device),
      graphicsQueue_(graphicsQueue),
      graphicsQueueFamily_(graphicsQueueFamily),
      renderPass_(renderPass),
      shaderDir_(shaderDir) {
    initPipelines();
}

DebugHud::~DebugHud() {
    if (device_ != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(device_);
    }
    destroyTextImage();
    destroyStagingBuffer();
    destroyPipelines();
}

void DebugHud::onSwapchainRecreated(VkFormat format, VkExtent2D extent) {
    swapchainFormat_ = format;
    extent_ = extent;
    uiScale_ = std::max(0.75f, static_cast<float>(extent.height) / 1080.0f);
    cachedSignature_.clear();
}

uint32_t DebugHud::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physicalDevice_, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeFilter & (1u << i)) && (memProps.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    throw std::runtime_error("No suitable memory type for HUD");
}

VkShaderModule DebugHud::createShaderModule(const std::vector<char>& code) const {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size();
    info.pCode = reinterpret_cast<const uint32_t*>(code.data());

    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &info, nullptr, &mod) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD shader module");
    }
    return mod;
}

void DebugHud::initPipelines() {
    VkDescriptorSetLayoutCreateInfo emptyLayoutInfo{};
    emptyLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    if (vkCreateDescriptorSetLayout(device_, &emptyLayoutInfo, nullptr, &bgDescLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD bg descriptor set layout");
    }

    VkPushConstantRange bgPush{};
    bgPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    bgPush.offset = 0;
    bgPush.size = sizeof(HudPushConstants);

    VkPipelineLayoutCreateInfo bgLayoutInfo{};
    bgLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    bgLayoutInfo.setLayoutCount = 1;
    bgLayoutInfo.pSetLayouts = &bgDescLayout_;
    bgLayoutInfo.pushConstantRangeCount = 1;
    bgLayoutInfo.pPushConstantRanges = &bgPush;

    if (vkCreatePipelineLayout(device_, &bgLayoutInfo, nullptr, &bgPipelineLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD bg pipeline layout");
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
        throw std::runtime_error("Failed to create HUD text descriptor set layout");
    }

    VkPushConstantRange textPush{};
    textPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    textPush.offset = 0;
    textPush.size = sizeof(float) * 4;

    VkPipelineLayoutCreateInfo textPipeLayoutInfo{};
    textPipeLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    textPipeLayoutInfo.setLayoutCount = 1;
    textPipeLayoutInfo.pSetLayouts = &textDescLayout_;
    textPipeLayoutInfo.pushConstantRangeCount = 1;
    textPipeLayoutInfo.pPushConstantRanges = &textPush;

    if (vkCreatePipelineLayout(device_, &textPipeLayoutInfo, nullptr, &textPipelineLayout_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HUD text pipeline layout");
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
        throw std::runtime_error("Failed to create HUD descriptor pool");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descPool_;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &textDescLayout_;

    if (vkAllocateDescriptorSets(device_, &allocInfo, &textDescSet_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate HUD descriptor set");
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
        throw std::runtime_error("Failed to create HUD sampler");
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
        throw std::runtime_error("Failed to create HUD graphics pipelines");
    }
}

void DebugHud::destroyPipelines() {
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

void DebugHud::ensureStagingBuffer(VkDeviceSize requiredSize, uint32_t frameIndex) {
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
        throw std::runtime_error("Failed to create HUD staging buffer");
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
        throw std::runtime_error("Failed to allocate HUD staging memory");
    }

    vkBindBufferMemory(device_, stagingBuffer_[frameIndex], stagingMemory_[frameIndex], 0);
    if (vkMapMemory(device_, stagingMemory_[frameIndex], 0, memReq.size, 0, &stagingMapped_[frameIndex]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to map HUD staging memory");
    }
    stagingSize_[frameIndex] = memReq.size;
}

void DebugHud::ensureTextImage(uint32_t w, uint32_t h) {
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
        throw std::runtime_error("Failed to create HUD text image");
    }

    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(device_, textImage_, &memReq);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReq.size;
    allocInfo.memoryTypeIndex = findMemoryType(memReq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device_, &allocInfo, nullptr, &textMemory_) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate HUD text memory");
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
        throw std::runtime_error("Failed to create HUD text ImageView");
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

void DebugHud::destroyTextImage() {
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

void DebugHud::destroyStagingBuffer() {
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

DebugHud::GlyphBitmap DebugHud::glyphForChar(char c) {
    switch (std::toupper(static_cast<unsigned char>(c))) {
        case '0': return {{0x3C, 0x66, 0x6E, 0x76, 0x66, 0x66, 0x3C, 0x00}};
        case '1': return {{0x18, 0x38, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00}};
        case '2': return {{0x3C, 0x66, 0x06, 0x1C, 0x30, 0x60, 0x7E, 0x00}};
        case '3': return {{0x3C, 0x66, 0x06, 0x1C, 0x06, 0x66, 0x3C, 0x00}};
        case '4': return {{0x0C, 0x1C, 0x3C, 0x6C, 0x7E, 0x0C, 0x0C, 0x00}};
        case '5': return {{0x7E, 0x60, 0x7C, 0x06, 0x06, 0x66, 0x3C, 0x00}};
        case '6': return {{0x1C, 0x30, 0x60, 0x7C, 0x66, 0x66, 0x3C, 0x00}};
        case '7': return {{0x7E, 0x66, 0x0C, 0x18, 0x18, 0x18, 0x18, 0x00}};
        case '8': return {{0x3C, 0x66, 0x66, 0x3C, 0x66, 0x66, 0x3C, 0x00}};
        case '9': return {{0x3C, 0x66, 0x66, 0x3E, 0x06, 0x0C, 0x38, 0x00}};
        case 'A': return {{0x18, 0x3C, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x00}};
        case 'B': return {{0x7C, 0x66, 0x66, 0x7C, 0x66, 0x66, 0x7C, 0x00}};
        case 'C': return {{0x3C, 0x66, 0x60, 0x60, 0x60, 0x66, 0x3C, 0x00}};
        case 'D': return {{0x78, 0x6C, 0x66, 0x66, 0x66, 0x6C, 0x78, 0x00}};
        case 'E': return {{0x7E, 0x60, 0x60, 0x78, 0x60, 0x60, 0x7E, 0x00}};
        case 'F': return {{0x7E, 0x60, 0x60, 0x78, 0x60, 0x60, 0x60, 0x00}};
        case 'G': return {{0x3C, 0x66, 0x60, 0x6E, 0x66, 0x66, 0x3E, 0x00}};
        case 'H': return {{0x66, 0x66, 0x66, 0x7E, 0x66, 0x66, 0x66, 0x00}};
        case 'I': return {{0x3C, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}};
        case 'J': return {{0x1E, 0x0C, 0x0C, 0x0C, 0x6C, 0x6C, 0x38, 0x00}};
        case 'K': return {{0x66, 0x6C, 0x78, 0x70, 0x78, 0x6C, 0x66, 0x00}};
        case 'L': return {{0x60, 0x60, 0x60, 0x60, 0x60, 0x60, 0x7E, 0x00}};
        case 'M': return {{0x63, 0x77, 0x7F, 0x6B, 0x63, 0x63, 0x63, 0x00}};
        case 'N': return {{0x66, 0x76, 0x7E, 0x7E, 0x6E, 0x66, 0x66, 0x00}};
        case 'O': return {{0x3C, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00}};
        case 'P': return {{0x7C, 0x66, 0x66, 0x7C, 0x60, 0x60, 0x60, 0x00}};
        case 'Q': return {{0x3C, 0x66, 0x66, 0x66, 0x6A, 0x6C, 0x36, 0x00}};
        case 'R': return {{0x7C, 0x66, 0x66, 0x7C, 0x6C, 0x66, 0x66, 0x00}};
        case 'S': return {{0x3E, 0x60, 0x60, 0x3C, 0x06, 0x06, 0x7C, 0x00}};
        case 'T': return {{0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}};
        case 'U': return {{0x66, 0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x00}};
        case 'V': return {{0x66, 0x66, 0x66, 0x66, 0x66, 0x3C, 0x18, 0x00}};
        case 'W': return {{0x63, 0x63, 0x63, 0x6B, 0x7F, 0x77, 0x63, 0x00}};
        case 'X': return {{0x66, 0x66, 0x3C, 0x18, 0x3C, 0x66, 0x66, 0x00}};
        case 'Y': return {{0x66, 0x66, 0x66, 0x3C, 0x18, 0x18, 0x18, 0x00}};
        case 'Z': return {{0x7E, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x7E, 0x00}};
        case ':': return {{0x00, 0x18, 0x18, 0x00, 0x18, 0x18, 0x00, 0x00}};
        case '.': return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x00}};
        case ',': return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x18, 0x18, 0x30}};
        case '-': return {{0x00, 0x00, 0x00, 0x7E, 0x00, 0x00, 0x00, 0x00}};
        case '+': return {{0x00, 0x18, 0x18, 0x7E, 0x18, 0x18, 0x00, 0x00}};
        case '/': return {{0x02, 0x06, 0x0C, 0x18, 0x30, 0x60, 0x40, 0x00}};
        case '%': return {{0x62, 0x64, 0x08, 0x10, 0x26, 0x46, 0x00, 0x00}};
        case '(': return {{0x0C, 0x18, 0x30, 0x30, 0x30, 0x18, 0x0C, 0x00}};
        case ')': return {{0x30, 0x18, 0x0C, 0x0C, 0x0C, 0x18, 0x30, 0x00}};
        case '[': return {{0x3C, 0x30, 0x30, 0x30, 0x30, 0x30, 0x3C, 0x00}};
        case ']': return {{0x3C, 0x0C, 0x0C, 0x0C, 0x0C, 0x0C, 0x3C, 0x00}};
        case '|': return {{0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}};
        case '>': return {{0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00}};
        case ' ':
        default: return {{0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}};
    }
}

void DebugHud::drawChar(
    std::vector<uint32_t>& pixels,
    uint32_t imgW,
    uint32_t imgH,
    int x,
    int y,
    int scale,
    char c,
    uint32_t fgColor
) {
    const GlyphBitmap glyph = glyphForChar(c);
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

void DebugHud::drawString(
    std::vector<uint32_t>& pixels,
    uint32_t imgW,
    uint32_t imgH,
    int x,
    int y,
    int scale,
    const std::string& text,
    uint32_t fgColor
) {
    int cursorX = x;
    for (char c : text) {
        drawChar(pixels, imgW, imgH, cursorX, y, scale, c, fgColor);
        cursorX += 8 * scale;
    }
}

void DebugHud::updateTexture(VkCommandBuffer cmd, const DebugMetrics& metrics, uint32_t frameIndex) {
    if (extent_.width == 0 || extent_.height == 0) {
        return;
    }

    const int scale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int lineHeight = 8 * scale + std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int pad = std::max(3, static_cast<int>(std::round(6.0f * uiScale_)));

    const std::vector<std::string> lines = buildHudLines(metrics);
    cachedLines_ = lines;

    size_t maxChars = 0;
    for (const auto& s : lines) {
        maxChars = std::max(maxChars, s.size());
    }

    const int boxX = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxY = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxW = static_cast<int>(maxChars) * 8 * scale + pad * 2;
    const int boxH = static_cast<int>(lines.size()) * lineHeight + pad * 2 - 2;

    if (boxW <= 0 || boxH <= 0 || boxX >= static_cast<int>(extent_.width) || boxY >= static_cast<int>(extent_.height)) {
        return;
    }

    const uint32_t uw = static_cast<uint32_t>(boxW);
    const uint32_t uh = static_cast<uint32_t>(boxH);
    ensureTextImage(uw, uh);

    const std::string sig = buildMetricsSignature(metrics);
    if (sig == cachedSignature_ && cachedBoxW_ == boxW && cachedBoxH_ == boxH) {
        return;
    }

    const VkDeviceSize regionPixels = static_cast<VkDeviceSize>(uw) * static_cast<VkDeviceSize>(uh);
    const VkDeviceSize regionBytes = regionPixels * sizeof(uint32_t);
    ensureStagingBuffer(regionBytes, frameIndex);

    const uint32_t transparentCol = packColor(swapchainFormat_, 0, 0, 0, 0);
    std::vector<uint32_t> pixels(static_cast<size_t>(regionPixels), transparentCol);

    const uint32_t fgCol = packColor(swapchainFormat_, 245, 248, 252, 255);
    const uint32_t accentCol = packColor(swapchainFormat_, 120, 235, 140, 255);

    for (size_t i = 0; i < lines.size(); ++i) {
        const int ty = pad + static_cast<int>(i) * lineHeight;
        const uint32_t col = (i == 0) ? accentCol : fgCol;
        drawString(pixels, uw, uh, pad, ty, scale, lines[i], col);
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
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toDst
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
        0,
        0,
        nullptr,
        0,
        nullptr,
        1,
        &toShader
    );

    textLayoutReady_ = true;
    cachedSignature_ = sig;
    cachedBoxW_ = boxW;
    cachedBoxH_ = boxH;
}

void DebugHud::renderInRenderPass(VkCommandBuffer cmd, const DebugMetrics& metrics) {
    if (extent_.width == 0 || extent_.height == 0) {
        return;
    }

    const int scale = std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int lineHeight = 8 * scale + std::max(1, static_cast<int>(std::round(2.0f * uiScale_)));
    const int pad = std::max(3, static_cast<int>(std::round(6.0f * uiScale_)));
    const std::vector<std::string> lines = cachedLines_.empty() ? buildHudLines(metrics) : cachedLines_;

    size_t maxChars = 0;
    for (const auto& s : lines) {
        maxChars = std::max(maxChars, s.size());
    }

    const int boxX = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxY = std::max(4, static_cast<int>(std::round(10.0f * uiScale_)));
    const int boxW = static_cast<int>(maxChars) * 8 * scale + pad * 2;
    const int boxH = static_cast<int>(lines.size()) * lineHeight + pad * 2 - 2;

    if (boxW <= 0 || boxH <= 0 || boxX >= static_cast<int>(extent_.width) || boxY >= static_cast<int>(extent_.height)) {
        return;
    }

    const float fw = static_cast<float>(extent_.width);
    const float fh = static_cast<float>(extent_.height);
    const float x0Ndc = (static_cast<float>(boxX) / fw) * 2.0f - 1.0f;
    const float y0Ndc = (static_cast<float>(boxY) / fh) * 2.0f - 1.0f;
    const float x1Ndc = (static_cast<float>(boxX + boxW) / fw) * 2.0f - 1.0f;
    const float y1Ndc = (static_cast<float>(boxY + boxH) / fh) * 2.0f - 1.0f;

    HudPushConstants bgPc{};
    bgPc.rectMinNdc[0] = x0Ndc;
    bgPc.rectMinNdc[1] = y0Ndc;
    bgPc.rectMaxNdc[0] = x1Ndc;
    bgPc.rectMaxNdc[1] = y1Ndc;
    bgPc.bgColor[0] = 0.055f;
    bgPc.bgColor[1] = 0.067f;
    bgPc.bgColor[2] = 0.086f;
    bgPc.bgColor[3] = 0.52f;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, bgPipeline_);
    vkCmdPushConstants(
        cmd,
        bgPipelineLayout_,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(HudPushConstants),
        &bgPc
    );
    vkCmdDraw(cmd, 6, 1, 0, 0);

    if (textLayoutReady_) {
        const std::array<float, 4> textPc = {x0Ndc, y0Ndc, x1Ndc, y1Ndc};
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, textPipeline_);
        vkCmdBindDescriptorSets(
            cmd,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            textPipelineLayout_,
            0,
            1,
            &textDescSet_,
            0,
            nullptr
        );
        vkCmdPushConstants(
            cmd,
            textPipelineLayout_,
            VK_SHADER_STAGE_VERTEX_BIT,
            0,
            sizeof(textPc),
            textPc.data()
        );
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    (void)graphicsQueue_;
    (void)graphicsQueueFamily_;
}

}
