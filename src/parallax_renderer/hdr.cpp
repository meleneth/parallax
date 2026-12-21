#include "backend.hpp"
#include "vulkan_util.hpp"

#include <algorithm>
#include <array>

namespace parallax::detail {
namespace {
constexpr VkFormat hdr_format=VK_FORMAT_R16G16B16A16_SFLOAT;
VkShaderModule load_shader(VkDevice device,std::span<const std::uint32_t> words) {
  if(words.size()<5U || words.front()!=0x07230203U) throw std::invalid_argument("invalid postprocess SPIR-V");
  auto info=structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
  info.codeSize=words.size_bytes();info.pCode=words.data();
  VkShaderModule shader{};
  check(vkCreateShaderModule(device,&info,nullptr,&shader),"create postprocess shader");
  return shader;
}
VkFramebuffer framebuffer(VkDevice device,VkRenderPass pass,VkExtent2D extent,std::span<const VkImageView> views) {
  auto info=structure<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
  info.renderPass=pass;info.attachmentCount=static_cast<std::uint32_t>(views.size());info.pAttachments=views.data();
  info.width=extent.width;info.height=extent.height;info.layers=1;
  VkFramebuffer result{};
  check(vkCreateFramebuffer(device,&info,nullptr,&result),"create HDR framebuffer");
  return result;
}
}
HdrTarget::~HdrTarget() {
  if(!gpu.device) return;
  reset();
  for(auto shader:{vertex_shader,composite_shader,bloom_shader}) if(shader) vkDestroyShaderModule(gpu.device,shader,nullptr);
}
void HdrTarget::init(PostprocessShaders shaders) {
  if(shaders.vertex.empty() && shaders.composite.empty() && shaders.bloom.empty()) return;
  vertex_shader=load_shader(gpu.device,shaders.vertex);
  composite_shader=load_shader(gpu.device,shaders.composite);
  bloom_shader=load_shader(gpu.device,shaders.bloom);
  VkFormatProperties properties{};
  vkGetPhysicalDeviceFormatProperties(gpu.physical,hdr_format,&properties);
  constexpr VkFormatFeatureFlags features=VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT|VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT|
    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT|VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
  if((properties.optimalTilingFeatures&features)!=features) throw std::runtime_error("RGBA16F HDR rendering unavailable");
}
void HdrTarget::reset() noexcept {
  if(composite_pipeline) vkDestroyPipeline(gpu.device,composite_pipeline,nullptr);
  if(bloom_pipeline) vkDestroyPipeline(gpu.device,bloom_pipeline,nullptr);
  if(pipeline_layout) vkDestroyPipelineLayout(gpu.device,pipeline_layout,nullptr);
  if(pool) vkDestroyDescriptorPool(gpu.device,pool,nullptr);
  if(layout) vkDestroyDescriptorSetLayout(gpu.device,layout,nullptr);
  if(sampler) vkDestroySampler(gpu.device,sampler,nullptr);
  for(auto& target:targets) {
    if(target.framebuffer) vkDestroyFramebuffer(gpu.device,target.framebuffer,nullptr);
    gpu.destroy(target.image);target={};
  }
  if(scene_framebuffer) vkDestroyFramebuffer(gpu.device,scene_framebuffer,nullptr);
  gpu.destroy(scene);gpu.destroy(depth);
  if(scene_pass) vkDestroyRenderPass(gpu.device,scene_pass,nullptr);
  if(bloom_pass) vkDestroyRenderPass(gpu.device,bloom_pass,nullptr);
  composite_pipeline=bloom_pipeline=VK_NULL_HANDLE;pipeline_layout=VK_NULL_HANDLE;
  pool=VK_NULL_HANDLE;layout=VK_NULL_HANDLE;sampler=VK_NULL_HANDLE;scene_set=VK_NULL_HANDLE;
  scene_framebuffer=VK_NULL_HANDLE;scene_pass=bloom_pass=VK_NULL_HANDLE;
}
VkRenderPass HdrTarget::make_pass(VkFormat depth_format) {
  const bool with_depth=depth_format!=VK_FORMAT_UNDEFINED;
  std::array<VkAttachmentDescription,2> attachments{};
  auto& color=attachments[0];color.format=hdr_format;color.samples=VK_SAMPLE_COUNT_1_BIT;
  color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
  color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  color.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;color.finalLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
  auto& z=attachments[1];z.format=depth_format;z.samples=VK_SAMPLE_COUNT_1_BIT;
  z.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;z.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  z.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;z.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
  z.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;z.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
  const VkAttachmentReference color_ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
  const VkAttachmentReference depth_ref{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
  VkSubpassDescription subpass{};subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;
  subpass.colorAttachmentCount=1;subpass.pColorAttachments=&color_ref;
  subpass.pDepthStencilAttachment=with_depth?&depth_ref:nullptr;
  std::array<VkSubpassDependency,2> deps{};
  deps[0].srcSubpass=VK_SUBPASS_EXTERNAL;deps[0].dstSubpass=0;
  deps[0].srcStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  deps[0].srcAccessMask=VK_ACCESS_SHADER_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  deps[0].dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  deps[0].dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  deps[1].srcSubpass=0;deps[1].dstSubpass=VK_SUBPASS_EXTERNAL;
  deps[1].srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;deps[1].srcAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
  deps[1].dstStageMask=VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;deps[1].dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
  auto info=structure<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
  info.attachmentCount=with_depth?2U:1U;info.pAttachments=attachments.data();
  info.subpassCount=1;info.pSubpasses=&subpass;info.dependencyCount=2;info.pDependencies=deps.data();
  VkRenderPass pass{};check(vkCreateRenderPass(gpu.device,&info,nullptr,&pass),"create HDR render pass");return pass;
}
void HdrTarget::rebuild(VkExtent2D size,VkFormat depth_format,VkRenderPass present_pass) {
  reset();
  const auto usage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT|VK_IMAGE_USAGE_SAMPLED_BIT;
  scene=gpu.make_image(size,hdr_format,usage,VK_IMAGE_ASPECT_COLOR_BIT);
  depth=gpu.make_image(size,depth_format,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
  scene_pass=make_pass(depth_format);bloom_pass=make_pass(VK_FORMAT_UNDEFINED);
  const std::array views{scene.view,depth.view};
  scene_framebuffer=framebuffer(gpu.device,scene_pass,size,views);
  auto sample=structure<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
  sample.magFilter=sample.minFilter=VK_FILTER_LINEAR;
  sample.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sample.addressModeU=sample.addressModeV=sample.addressModeW=VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
  check(vkCreateSampler(gpu.device,&sample,nullptr,&sampler),"create HDR sampler");
  const std::array<VkDescriptorSetLayoutBinding,2> bindings{{
    {0,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr},
    {1,VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr}}};
  auto descriptors=structure<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
  descriptors.bindingCount=2;descriptors.pBindings=bindings.data();
  check(vkCreateDescriptorSetLayout(gpu.device,&descriptors,nullptr,&layout),"create HDR layout");
  const VkDescriptorPoolSize count{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,8};
  auto pool_info=structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
  pool_info.maxSets=4;pool_info.poolSizeCount=1;pool_info.pPoolSizes=&count;
  check(vkCreateDescriptorPool(gpu.device,&pool_info,nullptr,&pool),"create HDR descriptor pool");
  const auto allocate=[&](VkDescriptorSet& set) {
    auto info=structure<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    info.descriptorPool=pool;info.descriptorSetCount=1;info.pSetLayouts=&layout;
    check(vkAllocateDescriptorSets(gpu.device,&info,&set),"allocate HDR descriptor");
  };
  const auto bind=[&](VkDescriptorSet set,std::uint32_t binding,VkImageView view) {
    const VkDescriptorImageInfo image{sampler,view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto write=structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    write.dstSet=set;write.dstBinding=binding;write.descriptorCount=1;write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image;
    vkUpdateDescriptorSets(gpu.device,1,&write,0,nullptr);
  };
  bloom_extent={std::max(1U,(size.width+3U)/4U),std::max(1U,(size.height+3U)/4U)};
  auto source=scene.view;
  for(auto& target:targets) {
    target.image=gpu.make_image(bloom_extent,hdr_format,usage,VK_IMAGE_ASPECT_COLOR_BIT);
    target.framebuffer=framebuffer(gpu.device,bloom_pass,bloom_extent,std::span{&target.image.view,1U});
    allocate(target.source);bind(target.source,0,source);bind(target.source,1,source);source=target.image.view;
  }
  allocate(scene_set);bind(scene_set,0,scene.view);bind(scene_set,1,source);
  const VkPushConstantRange push{VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(std::int32_t)};
  auto pipe=structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
  pipe.setLayoutCount=1;pipe.pSetLayouts=&layout;pipe.pushConstantRangeCount=1;pipe.pPushConstantRanges=&push;
  check(vkCreatePipelineLayout(gpu.device,&pipe,nullptr,&pipeline_layout),"create compositor layout");
  composite_pipeline=make_pipeline(composite_shader,present_pass);
  bloom_pipeline=make_pipeline(bloom_shader,bloom_pass);
}
VkPipeline HdrTarget::make_pipeline(VkShaderModule fragment,VkRenderPass pass) {
  std::array<VkPipelineShaderStageCreateInfo,2> stages{};
  stages[0]=structure<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex_shader;stages[0].pName="main";
  stages[1]=stages[0];stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment;
  auto vertex=structure<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
  auto assembly=structure<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  auto viewport=structure<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  viewport.viewportCount=1;viewport.scissorCount=1;
  auto raster=structure<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.lineWidth=1.0F;
  auto multisample=structure<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  multisample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState attachment{};
  attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
  auto blend=structure<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  blend.attachmentCount=1;blend.pAttachments=&attachment;
  const std::array states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  auto dynamic=structure<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
  dynamic.dynamicStateCount=2;dynamic.pDynamicStates=states.data();
  auto info=structure<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
  info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&vertex;info.pInputAssemblyState=&assembly;
  info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisample;
  info.pColorBlendState=&blend;info.pDynamicState=&dynamic;info.layout=pipeline_layout;info.renderPass=pass;
  VkPipeline result{};
  const auto status=vkCreateGraphicsPipelines(gpu.device,VK_NULL_HANDLE,1,&info,nullptr,&result);
  if(status!=VK_SUCCESS && result) vkDestroyPipeline(gpu.device,result,nullptr);
  check(status,"create postprocess pipeline");return result;
}
void HdrTarget::bloom(VkCommandBuffer command) const {
  VkClearValue clear{};
  auto pass=structure<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
  pass.renderPass=bloom_pass;pass.renderArea.extent=bloom_extent;pass.clearValueCount=1;pass.pClearValues=&clear;
  const VkViewport viewport{0,0,static_cast<float>(bloom_extent.width),static_cast<float>(bloom_extent.height),0,1};
  const VkRect2D scissor{{0,0},bloom_extent};
  for(std::size_t i=0;i<targets.size();++i) {
    pass.framebuffer=targets[i].framebuffer;
    vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,bloom_pipeline);
    vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout,0,1,&targets[i].source,0,nullptr);
    const auto mode=static_cast<std::int32_t>(i);
    vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_FRAGMENT_BIT,0,sizeof(mode),&mode);
    vkCmdDraw(command,3,1,0,0);vkCmdEndRenderPass(command);
  }
}
void HdrTarget::composite(VkCommandBuffer command) const {
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,composite_pipeline);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout,0,1,&scene_set,0,nullptr);
  vkCmdDraw(command,3,1,0,0);
}
} // namespace parallax::detail
