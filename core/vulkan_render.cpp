#include "core/vulkan.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <stdexcept>

namespace core {

namespace {
float computeSunShadeFactor() {
    return 0.85f + (1.15f - 0.85f) * std::clamp(glm::normalize(glm::vec3(0.45f, 0.80f, 0.38f)).y, 0.25f, 1.0f);
}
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
    const glm::vec3& camPos, const glm::vec2& camAngularVel, const glm::vec4& highlightBlock,
    const std::vector<world::ChunkMeshUpdate>& updates, gui::DebugMetrics& metrics)
{
    VkCommandBufferBeginInfo beginInfo{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    vkBeginCommandBuffer(cmd, &beginInfo);

    if (hud_) hud_->updateTexture(cmd, metrics);

    if (!updates.empty()) {
        auto* quadDst = static_cast<uint64_t*>(quadSsboMapped_);
        auto* infoDst = static_cast<world::ChunkGPUInfo*>(chunkInfoSsboMapped_);

        for (const auto& upd : updates) {
            const uint32_t slot = upd.slotIndex;
            if (slot == world::ChunkSlotAllocator::INVALID_SLOT) continue;

            world::ChunkGPUInfo info{};
            info.offsetCount.x = slot * world::World::QUAD_SLOT_CAPACITY;
            info.offsetCount.y = upd.mesh ? upd.mesh->waterOffset : 0u;
            info.offsetCount.z = upd.mesh ? upd.mesh->waterCount : 0u;
            info.offsetCount.w = 0;

            if (upd.mesh && !upd.mesh->quads.empty()) {
                info.aabbMin = glm::vec4(
                    static_cast<float>(upd.coord.x * world::CHUNK_SIZE_X),
                    static_cast<float>(upd.coord.y * world::CHUNK_SIZE_Y),
                    static_cast<float>(upd.coord.z * world::CHUNK_SIZE_Z), 0.0f);
                info.aabbMax = info.aabbMin + glm::vec4(
                    static_cast<float>(world::CHUNK_SIZE_X),
                    static_cast<float>(world::CHUNK_SIZE_Y),
                    static_cast<float>(world::CHUNK_SIZE_Z), 0.0f);

                std::memcpy(quadDst + info.offsetCount.x, upd.mesh->quads.data(), upd.mesh->quads.size() * sizeof(uint64_t));
            }
            infoDst[slot] = info;
        }

        VkMemoryBarrier bar{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
        bar.srcAccessMask = VK_ACCESS_HOST_WRITE_BIT;
        bar.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT;
        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_HOST_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT | VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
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
        pc.camAngVel = glm::vec4(camAngularVel.x, camAngularVel.y, 0.0f, 0.0f);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout_, 0, 1, &computeDescSet_, 0, nullptr);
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
    rpBegin.framebuffer = framebuffers_[imageIndex];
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

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSet_, 0, nullptr);
        vkCmdDrawIndirect(cmd, indirectBuffer_, 0, totalChunks_, sizeof(VkDrawIndirectCommand));

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, waterPipeline_);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout_, 0, 1, &worldDescSet_, 0, nullptr);
        vkCmdDrawIndirect(cmd, indirectBuffer_, totalChunks_ * sizeof(VkDrawIndirectCommand), totalChunks_, sizeof(VkDrawIndirectCommand));
    }

    if (highlightBlock.w > 0.5f) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, highlightPipeline_);
        HighlightPushConstants hpc{viewProj, highlightBlock};
        vkCmdPushConstants(cmd, highlightPipelineLayout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(hpc), &hpc);
        vkCmdDraw(cmd, 24, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);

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

    VkImageMemoryBarrier hizToGen{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    hizToGen.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hizToGen.newLayout = VK_IMAGE_LAYOUT_GENERAL;
    hizToGen.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    hizToGen.image = hizImage_;
    hizToGen.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    hizToGen.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    hizToGen.dstAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToGen);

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
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hizToRead);

    vkEndCommandBuffer(cmd);
}

void VulkanRenderer::drawFrame(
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
    uint32_t imageIndex;
    VkResult acquireRes = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX,
        imageAvailableSemaphores_[currentFrame_], VK_NULL_HANDLE, &imageIndex);

    if (acquireRes == VK_ERROR_OUT_OF_DATE_KHR) { recreateSwapchain(); return; }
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

}
