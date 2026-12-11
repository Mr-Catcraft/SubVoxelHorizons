#include "core/vulkan.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace core {

namespace {
float computeSunShadeFactor() {
    const glm::vec3 sunDir = glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f));
    const float dirLight = std::clamp(sunDir.y, 0.25f, 1.0f);
    return 0.85f + (1.15f - 0.85f) * dirLight;
}
}

void VulkanRenderer::recordBloom(VkCommandBuffer cmd) {
    if (bloomMipCount_ == 0) return;
    const int f = static_cast<int>(currentFrame_);

    VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomDownPipeline_);
    for (uint32_t mip = 0; mip < bloomMipCount_; ++mip) {
        if (mip > 0) {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
        }
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomDownPipelineLayout_, 0, 1, &bloomDownDescSets_[f][mip], 0, nullptr);
        BloomPushConstants pc{};
        pc.params = glm::vec4(1.0f, mip == 0 ? 1.0f : 0.0f, 0.0f, 0.0f);
        vkCmdPushConstants(cmd, bloomDownPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        const uint32_t w = std::max(1u, bloomExtent_.width >> mip);
        const uint32_t h = std::max(1u, bloomExtent_.height >> mip);
        vkCmdDispatch(cmd, (w + 7) / 8, (h + 7) / 8, 1);
    }

    if (bloomMipCount_ > 1) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomUpPipeline_);
        for (uint32_t i = bloomMipCount_ - 1; i >= 1; --i) {
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomUpPipelineLayout_, 0, 1, &bloomUpDescSets_[f][i - 1], 0, nullptr);
            BloomPushConstants pc{};
            vkCmdPushConstants(cmd, bloomUpPipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
            const uint32_t w = std::max(1u, bloomExtent_.width >> (i - 1));
            const uint32_t h = std::max(1u, bloomExtent_.height >> (i - 1));
            vkCmdDispatch(cmd, (w + 7) / 8, (h + 7) / 8, 1);
        }
    }

    VkMemoryBarrier toPost{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    toPost.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    toPost.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &toPost, 0, nullptr, 0, nullptr);
}

void VulkanRenderer::recordPost(VkCommandBuffer cmd, uint32_t imageIndex) {
    VkRenderPassBeginInfo rp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rp.renderPass = postRenderPass_;
    rp.framebuffer = postFramebuffers_[imageIndex];
    rp.renderArea = {{0, 0}, swapchainExtent_};
    rp.clearValueCount = 0;
    rp.pClearValues = nullptr;
    vkCmdBeginRenderPass(cmd, &rp, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0, 0, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0, 1};
    VkRect2D sc{{0, 0}, swapchainExtent_};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);

    PostPushConstants pc{};
    pc.params = glm::vec4(1.0f, 0.12f, 0.20f, 1.05f);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, postPipelineLayout_, 0, 1, &postDescSets_[currentFrame_], 0, nullptr);
    vkCmdPushConstants(cmd, postPipelineLayout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    vkCmdEndRenderPass(cmd);
}

void VulkanRenderer::recordHiZBuild(VkCommandBuffer cmd) {
    VkImageMemoryBarrier depthBar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    depthBar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    depthBar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    depthBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depthBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    depthBar.image = depthImage_;
    depthBar.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1};
    depthBar.srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    depthBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &depthBar);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipeline_);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizBuildPipelineLayout_, 0, 1, &hizBuildDescSet_, 0, nullptr);
    vkCmdDispatch(cmd, (hizWidth_ + 7) / 8, (hizHeight_ + 7) / 8, 1);

    if (hizMipCount_ <= 1) return;

    VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizDownsamplePipeline_);
    for (uint32_t mip = 1; mip < hizMipCount_; ++mip) {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &bar, 0, nullptr, 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, hizDownsamplePipelineLayout_, 0, 1, &hizDownsampleDescSets_[mip - 1], 0, nullptr);
        const uint32_t mipW = std::max(1u, hizWidth_ >> mip);
        const uint32_t mipH = std::max(1u, hizHeight_ >> mip);
        vkCmdDispatch(cmd, (mipW + 7) / 8, (mipH + 7) / 8, 1);
    }
}

void VulkanRenderer::recordCommandBuffer(
    VkCommandBuffer cmd, uint32_t imageIndex, const glm::mat4& viewProj,
    const glm::vec3& camPos, const glm::vec2& camAngularVel, const glm::vec4& highlightBlock,
    const std::vector<world::ChunkMeshUpdate>& updates, gui::DebugMetrics& metrics)
{
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmd, &beginInfo);

    const double now = glfwGetTime();
    if (hud_ && now - lastHudUpdateTime_ >= 0.1) {
        hud_->updateTexture(cmd, metrics, currentFrame_);
        lastHudUpdateTime_ = now;
    }

    applyChunkUpdates(cmd, updates);

    if (drawCountBufferMapped_) {
        std::memset(static_cast<uint8_t*>(drawCountBufferMapped_) + currentFrame_ * drawCountFrameBytes_,
            0, static_cast<size_t>(drawCountDataBytes_));
    }

    VkMemoryBarrier hostBar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
    hostBar.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
    hostBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_HOST_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
        0, 1, &hostBar, 0, nullptr, 0, nullptr);

    if (totalChunks_ > 0 && computePipeline_ != VK_NULL_HANDLE) {
        CullPushConstants pc{};
        pc.viewProj = viewProj;
        pc.prevViewProj = hasPrevViewProj_ ? prevViewProj_ : viewProj;
        pc.camPosAndEnableView = glm::vec4(camPos, 1.0f);
        pc.screenParams = glm::vec4(
            static_cast<float>(swapchainExtent_.width),
            static_cast<float>(swapchainExtent_.height),
            static_cast<float>(hizWidth_),
            static_cast<float>(hizHeight_));
        pc.camAngVel = glm::vec4(camAngularVel.x, camAngularVel.y, 0.0f, 0.0f);
        pc.hizParams = glm::vec4(
            static_cast<float>(hizMipCount_),
            0.0f,
            0.0f,
            drawIndirectCountSupported_ ? 1.0f : 0.0f);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &computeDescSets_[currentFrame_], 0, nullptr);
        vkCmdPushConstants(cmd, computePipelineLayout_, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(pc), &pc);
        vkCmdDispatch(cmd, (totalChunks_ + 63) / 64, 1, 1);

        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT | VK_ACCESS_SHADER_READ_BIT;
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
            0, 1, &bar, 0, nullptr, 0, nullptr);
    }

    std::array<VkClearValue, 2> clearValues{};
    clearValues[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    clearValues[1].depthStencil = {1.0f, 0};

    VkRenderPassBeginInfo rpBegin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rpBegin.renderPass = renderPass_;
    rpBegin.framebuffer = framebuffers_[currentFrame_];
    rpBegin.renderArea = {{0, 0}, swapchainExtent_};
    rpBegin.clearValueCount = 2;
    rpBegin.pClearValues = clearValues.data();
    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0, 0, static_cast<float>(swapchainExtent_.width), static_cast<float>(swapchainExtent_.height), 0, 1};
    vkCmdSetViewport(cmd, 0, 1, &vp);
    VkRect2D sc{{0, 0}, swapchainExtent_};
    vkCmdSetScissor(cmd, 0, 1, &sc);

    SkyPushConstants skyPc{};
    skyPc.invViewProj = glm::inverse(viewProj);
    skyPc.camPos = glm::vec4(camPos, 1.0f);
    skyPc.sunDir = glm::vec4(glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f)), 0.0f);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, skyPipeline_);
    vkCmdPushConstants(cmd, skyPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(skyPc), &skyPc);
    vkCmdDraw(cmd, 3, 1, 0, 0);

    if (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) {
        ChunkPushConstants pc{};
        pc.viewProj = viewProj;
        pc.chunkOriginAndSun = glm::vec4(0.0f, 0.0f, 0.0f, computeSunShadeFactor());
        pc.camPos = glm::vec4(camPos, 1.0f);
        pc.time = static_cast<float>(glfwGetTime());

        vkCmdPushConstants(cmd, pipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(pc), &pc);

        const VkDeviceSize frameOffset = static_cast<VkDeviceSize>(currentFrame_) * indirectFrameBytes_;
        const VkDeviceSize waterOffset = frameOffset + static_cast<VkDeviceSize>(totalChunks_) * sizeof(VkDrawIndirectCommand);
        const VkDeviceSize countOffset = static_cast<VkDeviceSize>(currentFrame_) * drawCountFrameBytes_;

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSets_[currentFrame_], 0, nullptr);
        if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
            vkCmdDrawIndirectCount_(cmd, indirectBuffer_, frameOffset, drawCountBuffer_, countOffset,
                totalChunks_, sizeof(VkDrawIndirectCommand));
        } else {
            vkCmdDrawIndirect(cmd, indirectBuffer_, frameOffset, totalChunks_, sizeof(VkDrawIndirectCommand));
        }

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSets_[currentFrame_], 0, nullptr);
        if (drawIndirectCountSupported_ && vkCmdDrawIndirectCount_ != nullptr) {
            vkCmdDrawIndirectCount_(cmd, indirectBuffer_, waterOffset, drawCountBuffer_, countOffset + sizeof(uint32_t),
                totalChunks_, sizeof(VkDrawIndirectCommand));
        } else {
            vkCmdDrawIndirect(cmd, indirectBuffer_, waterOffset, totalChunks_, sizeof(VkDrawIndirectCommand));
        }
    }

    if (highlightBlock.w > 0.5f) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, highlightPipeline_);
        HighlightPushConstants hpc{viewProj, highlightBlock};
        vkCmdPushConstants(cmd, highlightPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(hpc), &hpc);
        vkCmdDraw(cmd, 24, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);

    VkImageMemoryBarrier hdrBar{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hdrBar.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdrBar.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdrBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hdrBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hdrBar.image = hdrResolveImages_[currentFrame_];
    hdrBar.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hdrBar.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    hdrBar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &hdrBar);

    VkImageMemoryBarrier hizToGen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToGen.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToGen.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToGen.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.image = hizImage_;
    hizToGen.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    hizToGen.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    hizToGen.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToGen);

    recordHiZBuild(cmd);

    VkImageMemoryBarrier hizToRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToRead.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToRead.image = hizImage_;
    hizToRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, hizMipCount_, 0, 1};
    hizToRead.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    hizToRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToRead);

    recordBloom(cmd);
    recordPost(cmd, imageIndex);

    VkRenderPassBeginInfo hudRp{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    hudRp.renderPass = hudRenderPass_;
    hudRp.framebuffer = hudFramebuffers_[imageIndex];
    hudRp.renderArea = {{0, 0}, swapchainExtent_};
    hudRp.clearValueCount = 0;
    hudRp.pClearValues = nullptr;
    vkCmdBeginRenderPass(cmd, &hudRp, VK_SUBPASS_CONTENTS_INLINE);

    vkCmdSetViewport(cmd, 0, 1, &vp);
    vkCmdSetScissor(cmd, 0, 1, &sc);

    if (hud_) hud_->renderInRenderPass(cmd, metrics);
    vkCmdEndRenderPass(cmd);

    prevViewProj_ = viewProj;
    hasPrevViewProj_ = true;

    vkEndCommandBuffer(cmd);
}

bool VulkanRenderer::drawFrame(
    const glm::mat4& viewProj, const glm::vec3& camPos,
    const glm::vec2& camAngularVel,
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
    processRetiredQuadRanges();
    uint32_t imageIndex;
    VkResult acquireRes = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, imageAvailableSemaphores_[currentFrame_], VK_NULL_HANDLE, &imageIndex);

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return false; }
    if (acquireRes != VK_SUCCESS && acquireRes != VK_SUBOPTIMAL_KHR)
        throw std::runtime_error("Failed to acquire Swapchain image");

    const uint32_t worldQuads = static_cast<uint32_t>(world.totalQuadCount());
    metrics.visibleChunks = static_cast<uint32_t>(world.totalChunkCount());
    metrics.totalChunks = totalChunks_;
    metrics.renderedQuads = worldQuads;
    metrics.totalWorldQuads = worldQuads;
    metrics.renderedTriangles = worldQuads * 2u;
    metrics.renderedVertices = worldQuads * 6u;
    metrics.drawCalls = (totalChunks_ > 0 && quadSsbo_ != VK_NULL_HANDLE) ? 2u : 0u;

    vkResetFences(device_, 1, &inFlightFences_[currentFrame_]);
    vkResetCommandBuffer(commandBuffers_[currentFrame_], 0);
    recordCommandBuffer(commandBuffers_[currentFrame_], imageIndex, viewProj, camPos, camAngularVel, highlightBlock, world.pendingUpdates(), metrics);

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
    ++submitCounter_;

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
    return true;
}

}
