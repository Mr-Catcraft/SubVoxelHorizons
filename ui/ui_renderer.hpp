#pragma once

#include "ui/widgets/widget.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <string>

namespace ui {

struct RectPushConstants {
    float rectMinNdc[2];
    float rectMaxNdc[2];
    float bgColor[4];
};

struct TextPushConstants {
    float rectMinNdc[2];
    float rectMaxNdc[2];
};

class UiRenderer {
public:
    UiRenderer(
        VkPhysicalDevice physicalDevice,
        VkDevice device,
        VkRenderPass renderPass,
        const std::string& shaderDir
    );
    ~UiRenderer();

    UiRenderer(const UiRenderer&) = delete;
    UiRenderer& operator=(const UiRenderer&) = delete;

    VkPhysicalDevice physicalDevice() const { return physicalDevice_; }
    VkDevice device() const { return device_; }

    VkDescriptorSet allocateTextDescriptorSet();
    void updateTextDescriptorSet(VkDescriptorSet set, VkImageView view);

    void drawRect(
        VkCommandBuffer cmd,
        VkExtent2D extent,
        const widgets::Rect& r,
        const widgets::Color& c
    ) const;

    void drawTextQuad(
        VkCommandBuffer cmd,
        VkDescriptorSet descSet,
        float x0, float y0, float x1, float y1
    ) const;

private:
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkDevice device_ = VK_NULL_HANDLE;
    VkRenderPass renderPass_ = VK_NULL_HANDLE;
    std::string shaderDir_;

    VkDescriptorSetLayout rectDescLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout rectPipeLayout_ = VK_NULL_HANDLE;
    VkPipeline rectPipe_ = VK_NULL_HANDLE;

    VkDescriptorSetLayout textDescLayout_ = VK_NULL_HANDLE;
    VkPipelineLayout textPipeLayout_ = VK_NULL_HANDLE;
    VkPipeline textPipe_ = VK_NULL_HANDLE;
    VkSampler textSampler_ = VK_NULL_HANDLE;

    VkDescriptorPool descPool_ = VK_NULL_HANDLE;

    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) const;
    VkShaderModule loadShaderModule(const std::string& path) const;
    void createPipelines();
    void destroyPipelines();
};

}
