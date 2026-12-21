#include "backend.hpp"
#include "vulkan_util.hpp"

#include <algorithm>
#include <array>

namespace parallax::detail {
FrameSubmission::~FrameSubmission() {
  if(!gpu.device) return;
  if(frame_fence) vkDestroyFence(gpu.device,frame_fence,nullptr);
  if(acquired) vkDestroySemaphore(gpu.device,acquired,nullptr);
  if(command) vkFreeCommandBuffers(gpu.device,gpu.command_pool,1,&command);
}
void FrameSubmission::init() {
  auto allocation=structure<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
  allocation.commandPool=gpu.command_pool;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
  check(vkAllocateCommandBuffers(gpu.device,&allocation,&command),"allocate frame command buffer");
  auto fence=structure<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
  fence.flags=VK_FENCE_CREATE_SIGNALED_BIT;
  check(vkCreateFence(gpu.device,&fence,nullptr,&frame_fence),"create frame fence");
  auto sync=structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
  check(vkCreateSemaphore(gpu.device,&sync,nullptr,&acquired),"create acquire semaphore");
}

FrameResult FrameSubmission::render(const Frame& frame,std::uint32_t width,std::uint32_t height,const FrameLayers& layers) {
  if(width==0U || height==0U) return FrameResult::Deferred;
  // Reject stale handles before acquiring an image or modifying synchronization.
  for(const auto& draw:frame.draws) { (void)resources.mesh_for(draw.mesh);(void)resources.texture_for(draw.texture); }
  for(const auto& update_data:frame.updates) resources.validate_update(update_data);
  if(presenter.recreate || width!=presenter.requested.width || height!=presenter.requested.height)
    if(!presenter.rebuild(width,height)) return FrameResult::Deferred;
  check(vkWaitForFences(gpu.device,1,&frame_fence,VK_TRUE,timeout),"wait for frame");
  for(const auto& update_data:frame.updates) resources.update(update_data);
  lighting.update(frame.lighting);
  if(layers.prepare) layers.prepare({gpu.physical,gpu.device,presenter.scene_pass(),presenter.render_pass,presenter.extent,presenter.generation});
  std::uint32_t index{};
  const auto acquisition=vkAcquireNextImageKHR(gpu.device,presenter.swapchain,timeout,acquired,VK_NULL_HANDLE,&index);
  if(acquisition==VK_ERROR_OUT_OF_DATE_KHR) {presenter.recreate=true;return FrameResult::Deferred;}
  if(acquisition!=VK_SUBOPTIMAL_KHR) check(acquisition,"acquire swapchain image");
  check(vkResetCommandBuffer(command,0),"reset frame command");
  auto begin=structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
  begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
  check(vkBeginCommandBuffer(command,&begin),"begin frame");
  std::array<VkClearValue,2> clear{};
  std::copy(frame.clear.begin(),frame.clear.end(),clear[0].color.float32);
  clear[1].depthStencil={1.0F,0U};
  auto pass=structure<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
  pass.renderPass=presenter.scene_pass();pass.framebuffer=presenter.scene_framebuffer(index);pass.renderArea={{0,0},presenter.extent};
  pass.clearValueCount=2;pass.pClearValues=clear.data();
  vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
  const VkViewport viewport{0.0F,0.0F,static_cast<float>(presenter.extent.width),static_cast<float>(presenter.extent.height),0.0F,1.0F};
  const VkRect2D scissor{{0,0},presenter.extent};
  vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
  if(layers.background) layers.background(command);
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,presenter.pipeline);
  vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_builder.layout(),1,1,&lighting.descriptor,0,nullptr);
  const Mat4 vp=frame.camera.view_projection();
  const VkDeviceSize offset=0;
  for(const auto& draw:frame.draws) {
    const auto& mesh=resources.mesh_for(draw.mesh);
    const auto& texture=resources.texture_for(draw.texture);
    const Push push{vp*draw.transform,draw.transform};
    vkCmdPushConstants(command,pipeline_builder.layout(),VK_SHADER_STAGE_VERTEX_BIT,0,static_cast<std::uint32_t>(sizeof(push)),&push);
    vkCmdBindVertexBuffers(command,0,1,&mesh.vertices.handle,&offset);
    vkCmdBindIndexBuffer(command,mesh.indices.handle,0,VK_INDEX_TYPE_UINT32);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_builder.layout(),0,1,&texture.descriptor,0,nullptr);
    vkCmdDrawIndexed(command,mesh.count,1,0,0,0);
  }
  if(layers.foreground) layers.foreground(command);
  if(presenter.hdr.enabled()) {
    vkCmdEndRenderPass(command);
    presenter.hdr.bloom(command);
    pass.renderPass=presenter.render_pass;pass.framebuffer=presenter.framebuffers[index];
    pass.clearValueCount=1;
    vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
    presenter.hdr.composite(command);
  }
  if(layers.overlay) layers.overlay(command);
  vkCmdEndRenderPass(command);
  check(vkEndCommandBuffer(command),"end frame");
  check(vkResetFences(gpu.device,1,&frame_fence),"reset frame fence");
  const VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
  auto submit=structure<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
  submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&acquired;submit.pWaitDstStageMask=&wait_stage;
  submit.commandBufferCount=1;submit.pCommandBuffers=&command;
  submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&presenter.rendered[index];
  check(vkQueueSubmit(gpu.graphics_queue,1,&submit,frame_fence),"submit frame");
  auto present=structure<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
  present.waitSemaphoreCount=1;present.pWaitSemaphores=&presenter.rendered[index];
  present.swapchainCount=1;present.pSwapchains=&presenter.swapchain;present.pImageIndices=&index;
  const auto status=vkQueuePresentKHR(gpu.present_queue,&present);
  if(status==VK_ERROR_OUT_OF_DATE_KHR) {presenter.recreate=true;return FrameResult::Deferred;}
  if(status==VK_SUBOPTIMAL_KHR || acquisition==VK_SUBOPTIMAL_KHR) presenter.recreate=true;
  if(status!=VK_SUBOPTIMAL_KHR) check(status,"present frame");
  return FrameResult::Presented;
}
} // namespace parallax::detail
