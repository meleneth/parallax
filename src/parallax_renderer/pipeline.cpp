#include "backend.hpp"
#include "vulkan_util.hpp"

#include <array>
#include <cstddef>

namespace parallax::detail {
MeshPipeline::~MeshPipeline() {
  if(!gpu.device) return;
  if(pipeline_layout) vkDestroyPipelineLayout(gpu.device,pipeline_layout,nullptr);
  if(vertex_shader) vkDestroyShaderModule(gpu.device,vertex_shader,nullptr);
  if(fragment_shader) vkDestroyShaderModule(gpu.device,fragment_shader,nullptr);
}
void MeshPipeline::init(VkDescriptorSetLayout texture_layout,VkDescriptorSetLayout light_layout,const RendererConfig& config) {
  VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0U,static_cast<std::uint32_t>(sizeof(Push))};
  auto pipe=structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
  const std::array layouts{texture_layout,light_layout};
  pipe.setLayoutCount=2;pipe.pSetLayouts=layouts.data();pipe.pushConstantRangeCount=1;pipe.pPushConstantRanges=&range;
  check(vkCreatePipelineLayout(gpu.device,&pipe,nullptr,&pipeline_layout),"create pipeline layout");
  vertex_shader=create_shader(config.vertex_shader);
  fragment_shader=create_shader(config.fragment_shader);
}
VkShaderModule MeshPipeline::create_shader(std::span<const std::uint32_t> words) {
  if(words.size()<5U || words.front()!=0x07230203U) throw std::invalid_argument("invalid SPIR-V module");
  auto info=structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
  info.codeSize=words.size_bytes();info.pCode=words.data();
  VkShaderModule result{};
  check(vkCreateShaderModule(gpu.device,&info,nullptr,&result),"create shader");
  return result;
}

VkPipeline MeshPipeline::build(VkRenderPass render_pass) {
  std::array<VkPipelineShaderStageCreateInfo,2> stages{};
  stages[0]=structure<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex_shader;stages[0].pName="main";
  stages[1]=stages[0];stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment_shader;
  const VkVertexInputBindingDescription binding{0,static_cast<std::uint32_t>(sizeof(Vertex)),VK_VERTEX_INPUT_RATE_VERTEX};
  const std::array<VkVertexInputAttributeDescription,4> attributes{{
    {0,0,VK_FORMAT_R32G32B32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,position))},
    {1,0,VK_FORMAT_R32G32B32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,normal))},
    {2,0,VK_FORMAT_R32G32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,uv))},
    {3,0,VK_FORMAT_R32G32B32A32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,tint))}
  }};
  auto vertex=structure<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
  vertex.vertexBindingDescriptionCount=1;vertex.pVertexBindingDescriptions=&binding;
  vertex.vertexAttributeDescriptionCount=4;vertex.pVertexAttributeDescriptions=attributes.data();
  auto assembly=structure<VkPipelineInputAssemblyStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO);
  assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  auto viewport=structure<VkPipelineViewportStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO);
  viewport.viewportCount=1;viewport.scissorCount=1;
  auto raster=structure<VkPipelineRasterizationStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO);
  raster.polygonMode=VK_POLYGON_MODE_FILL;raster.cullMode=VK_CULL_MODE_NONE;raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;raster.lineWidth=1.0F;
  auto multisampling=structure<VkPipelineMultisampleStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO);
  multisampling.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  auto depth_state=structure<VkPipelineDepthStencilStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO);
  depth_state.depthTestEnable=VK_TRUE;depth_state.depthWriteEnable=VK_TRUE;depth_state.depthCompareOp=VK_COMPARE_OP_LESS;
  VkPipelineColorBlendAttachmentState blend{};
  blend.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
  auto color=structure<VkPipelineColorBlendStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO);
  color.attachmentCount=1;color.pAttachments=&blend;
  const std::array states{VK_DYNAMIC_STATE_VIEWPORT,VK_DYNAMIC_STATE_SCISSOR};
  auto dynamics=structure<VkPipelineDynamicStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO);
  dynamics.dynamicStateCount=2;dynamics.pDynamicStates=states.data();
  auto info=structure<VkGraphicsPipelineCreateInfo>(VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO);
  info.stageCount=2;info.pStages=stages.data();info.pVertexInputState=&vertex;info.pInputAssemblyState=&assembly;
  info.pViewportState=&viewport;info.pRasterizationState=&raster;info.pMultisampleState=&multisampling;
  info.pDepthStencilState=&depth_state;info.pColorBlendState=&color;info.pDynamicState=&dynamics;
  info.layout=pipeline_layout;info.renderPass=render_pass;info.subpass=0;
  VkPipeline result{};
  const auto status=vkCreateGraphicsPipelines(gpu.device,VK_NULL_HANDLE,1,&info,nullptr,&result);
  if(status!=VK_SUCCESS && result) vkDestroyPipeline(gpu.device,result,nullptr);
  check(status,"create depth pipeline");
  return result;
}
} // namespace parallax::detail
