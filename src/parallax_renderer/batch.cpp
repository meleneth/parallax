#include "parallax/batch_layer.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>

namespace parallax {
namespace {
void check(VkResult result, const char* what) {
  if(result != VK_SUCCESS) throw std::runtime_error(std::string(what) + " returned " + std::to_string(result));
}
std::uint32_t memory_type(VkPhysicalDevice device, std::uint32_t mask, VkMemoryPropertyFlags flags) {
  VkPhysicalDeviceMemoryProperties properties{};
  vkGetPhysicalDeviceMemoryProperties(device, &properties);
  for(std::uint32_t i=0; i<properties.memoryTypeCount; ++i)
    if((mask & (1U << i)) && (properties.memoryTypes[i].propertyFlags & flags) == flags) return i;
  throw std::runtime_error("No compatible host-visible Vulkan memory");
}
} // namespace



struct BatchLayer::Impl {
  Impl(BatchShaders shaders,std::vector<std::byte> material,std::size_t capacity)
    :shaders_(std::move(shaders)),material_data_(std::move(material)),vertex_capacity_(capacity) {
    if(capacity==0U || capacity>std::numeric_limits<std::uint32_t>::max() ||
       capacity>std::numeric_limits<std::size_t>::max()/sizeof(BatchVertex))
      throw std::invalid_argument("invalid batch vertex capacity");
  }
  ~Impl();
  void create_buffer();
  void create_material_storage();
  void create_pipeline();
  void destroy_pipeline() noexcept;
  void draw_quads(VkCommandBuffer command,bool hud) const;
  void bind_scene(VkCommandBuffer command,VkPipeline pipeline) const;
  [[nodiscard]] VkShaderModule shader_module(std::span<const std::uint32_t> code) const;
  BatchShaders shaders_;
  std::vector<std::byte> material_data_;
  VkPhysicalDevice physical_device_{};
  VkDevice device_{};
  VkRenderPass render_pass_{},present_pass_{};
  std::uint64_t generation_{};
  VkBuffer material_buffer_{},buffer_{};
  VkDeviceMemory material_memory_{},memory_{};
  VkDescriptorSetLayout material_layout_{};
  VkDescriptorPool material_pool_{};
  VkDescriptorSet material_set_{};
  VkPipelineLayout pipeline_layout_{},quad_layout_{};
  VkPipeline pipeline_{},overlay_pipeline_{},volatile_pipeline_{},trail_pipeline_{},glow_pipeline_{},world_quad_pipeline_{},overlay_quad_pipeline_{};
  std::size_t vertex_capacity_{};
  BatchRange background_,foreground_,trail_,effect_,glow_,overlay_;
  std::vector<BatchPush> pushes_;
};
VkShaderModule BatchLayer::Impl::shader_module(std::span<const std::uint32_t> code) const {
  if(code.size()<5U || code.front()!=0x07230203U) throw std::invalid_argument("Invalid batch SPIR-V");
  VkShaderModuleCreateInfo info{};
  info.sType=VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
  info.codeSize=code.size_bytes();info.pCode=code.data();
  VkShaderModule result{};
  check(vkCreateShaderModule(device_,&info,nullptr,&result),"create batch shader");
  return result;
}
void BatchLayer::Impl::create_buffer() {
  if(vertex_capacity_>static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max()))
    throw std::runtime_error("Mesh vertex count exceeds Vulkan draw count");
  const auto size=static_cast<VkDeviceSize>(vertex_capacity_*sizeof(BatchVertex));
  VkBufferCreateInfo bc{};
  bc.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  bc.size=size; bc.usage=VK_BUFFER_USAGE_VERTEX_BUFFER_BIT; bc.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  check(vkCreateBuffer(device_, &bc, nullptr, &buffer_), "create vertex buffer");
  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements(device_, buffer_, &requirements);
  VkMemoryAllocateInfo ma{};
  ma.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  ma.allocationSize=requirements.size;
  ma.memoryTypeIndex=memory_type(physical_device_, requirements.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  check(vkAllocateMemory(device_, &ma, nullptr, &memory_), "allocate vertex memory");
  check(vkBindBufferMemory(device_, buffer_, memory_, 0), "bind vertex memory");

}

void BatchLayer::Impl::create_material_storage() {
  const auto size = static_cast<VkDeviceSize>(std::max<std::size_t>(4U,material_data_.size()));
  VkPhysicalDeviceProperties properties{};
  vkGetPhysicalDeviceProperties(physical_device_, &properties);
  if (size > properties.limits.maxStorageBufferRange) {
    throw std::runtime_error("Cooked batch materials exceed the Vulkan storage buffer limit");
  }
  VkBufferCreateInfo buffer{};
  buffer.sType=VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
  buffer.size=size; buffer.usage=VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
  buffer.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
  check(vkCreateBuffer(device_,&buffer,nullptr,&material_buffer_),"create batch material storage");
  VkMemoryRequirements requirements{};
  vkGetBufferMemoryRequirements(device_,material_buffer_,&requirements);
  VkMemoryAllocateInfo allocation{};
  allocation.sType=VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
  allocation.allocationSize=requirements.size;
  allocation.memoryTypeIndex=memory_type(physical_device_,requirements.memoryTypeBits,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  check(vkAllocateMemory(device_,&allocation,nullptr,&material_memory_),"allocate batch materials");
  check(vkBindBufferMemory(device_,material_buffer_,material_memory_,0),"bind batch materials");
  void* mapped=nullptr;
  check(vkMapMemory(device_,material_memory_,0,size,0,&mapped),"map batch materials");
  std::memset(mapped,0,static_cast<std::size_t>(size));
  if(!material_data_.empty()) std::memcpy(mapped,material_data_.data(),material_data_.size());
  std::vector<std::byte>{}.swap(material_data_);
  vkUnmapMemory(device_, material_memory_);
  VkDescriptorSetLayoutBinding binding{};
  binding.binding=0; binding.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
  binding.descriptorCount=1; binding.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
  VkDescriptorSetLayoutCreateInfo layout{};
  layout.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
  layout.bindingCount=1; layout.pBindings=&binding;
  check(vkCreateDescriptorSetLayout(device_,&layout,nullptr,&material_layout_),"create material descriptor layout");
  VkDescriptorPoolSize pool_size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,1};
  VkDescriptorPoolCreateInfo pool{};
  pool.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
  pool.maxSets=1; pool.poolSizeCount=1; pool.pPoolSizes=&pool_size;
  check(vkCreateDescriptorPool(device_,&pool,nullptr,&material_pool_),"create material descriptor pool");
  VkDescriptorSetAllocateInfo allocate{};
  allocate.sType=VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
  allocate.descriptorPool=material_pool_; allocate.descriptorSetCount=1;
  allocate.pSetLayouts=&material_layout_;
  check(vkAllocateDescriptorSets(device_,&allocate,&material_set_),"allocate material descriptor");
  VkDescriptorBufferInfo info{material_buffer_,0,size};
  VkWriteDescriptorSet write{};
  write.sType=VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
  write.dstSet=material_set_; write.dstBinding=0; write.descriptorCount=1;
  write.descriptorType=VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; write.pBufferInfo=&info;
  vkUpdateDescriptorSets(device_,1,&write,0,nullptr);
}



void BatchLayer::Impl::create_pipeline() {
  struct Modules {
    VkDevice device;
    std::vector<VkShaderModule> handles;
    ~Modules() {for(const auto handle:handles) vkDestroyShaderModule(device,handle,nullptr);}
  } modules{device_,{}};
  modules.handles.reserve(10U);
  const auto load=[&](std::span<const std::uint32_t> words) {
    const auto result=shader_module(words);modules.handles.push_back(result);return result;
  };
  const auto vert=load(shaders_.color.vertex);
  const auto frag=load(shaders_.color.fragment);
  VkPipelineShaderStageCreateInfo stages[2]{};
  stages[0].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;
  stages[0].module=vert; stages[0].pName="main";
  stages[1].sType=VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
  stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;
  stages[1].module=frag; stages[1].pName="main";
  VkVertexInputBindingDescription binding{0, sizeof(BatchVertex), VK_VERTEX_INPUT_RATE_VERTEX};
  VkVertexInputAttributeDescription attributes[2]{
    {0, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(BatchVertex, x)},
    {1, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(BatchVertex, r)}};
  VkPipelineVertexInputStateCreateInfo vertex{};
  vertex.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  vertex.vertexBindingDescriptionCount=1; vertex.pVertexBindingDescriptions=&binding;
  vertex.vertexAttributeDescriptionCount=2; vertex.pVertexAttributeDescriptions=attributes;
  VkPipelineInputAssemblyStateCreateInfo assembly{};
  assembly.sType=VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
  assembly.topology=VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
  VkPipelineViewportStateCreateInfo viewport{};
  viewport.sType=VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
  viewport.viewportCount=1; viewport.scissorCount=1;
  VkPipelineRasterizationStateCreateInfo raster{};
  raster.sType=VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
  raster.polygonMode=VK_POLYGON_MODE_FILL; raster.lineWidth=1.0F;
  raster.cullMode=VK_CULL_MODE_NONE;
  raster.frontFace=VK_FRONT_FACE_COUNTER_CLOCKWISE;
  VkPipelineMultisampleStateCreateInfo multisample{};
  multisample.sType=VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
  multisample.rasterizationSamples=VK_SAMPLE_COUNT_1_BIT;
  VkPipelineColorBlendAttachmentState attachment{};
  attachment.blendEnable=VK_TRUE;
  attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
  attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  attachment.colorBlendOp=VK_BLEND_OP_ADD;
  attachment.srcAlphaBlendFactor=VK_BLEND_FACTOR_ONE;
  attachment.dstAlphaBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  attachment.alphaBlendOp=VK_BLEND_OP_ADD;
  attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
  VkPipelineColorBlendStateCreateInfo blend{};
  blend.sType=VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
  blend.attachmentCount=1; blend.pAttachments=&attachment;
  const VkDynamicState dynamic_states[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
  VkPipelineDynamicStateCreateInfo dynamic{};
  dynamic.sType=VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
  dynamic.dynamicStateCount=2; dynamic.pDynamicStates=dynamic_states;
  VkPipelineLayoutCreateInfo layout{};
  layout.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  layout.setLayoutCount=1; layout.pSetLayouts=&material_layout_;
  check(vkCreatePipelineLayout(device_, &layout, nullptr, &pipeline_layout_), "create pipeline layout");
  VkGraphicsPipelineCreateInfo pipeline{};
  pipeline.sType=VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
  pipeline.stageCount=2; pipeline.pStages=stages;
  pipeline.pVertexInputState=&vertex; pipeline.pInputAssemblyState=&assembly;
  pipeline.pViewportState=&viewport; pipeline.pRasterizationState=&raster;
  pipeline.pMultisampleState=&multisample;
  VkPipelineDepthStencilStateCreateInfo depth{};
  depth.sType=VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
  pipeline.pDepthStencilState=&depth; pipeline.pColorBlendState=&blend;
  pipeline.pDynamicState=&dynamic;
  pipeline.layout=pipeline_layout_; pipeline.renderPass=render_pass_;
  const auto status=vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipeline, nullptr, &pipeline_);
  pipeline.renderPass=present_pass_;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&overlay_pipeline_),"create overlay pipeline");
  pipeline.renderPass=render_pass_;


  check(status, "create graphics pipeline");
  // A second pipeline uses the same transient vertex buffer. RGB encodes UV
  // and lifetime; alpha encodes the procedural effect kind in this pass.
  if(!shaders_.effect.vertex.empty()) {
  const auto effect_vert=load(shaders_.effect.vertex);
  const auto effect_frag=load(shaders_.effect.fragment);
  stages[0].module=effect_vert;
  stages[1].module=effect_frag;
  attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
  attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,
                                  &volatile_pipeline_),"create volatile pipeline");
  }


  // Packed trail attributes share the existing host-visible BatchVertex format.
  if(!shaders_.trail.vertex.empty()) {
  attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
  attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
  const auto trail_vert=load(shaders_.trail.vertex);
  const auto trail_frag=load(shaders_.trail.fragment);
  stages[0].module=trail_vert;
  stages[1].module=trail_frag;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,
                                  &trail_pipeline_),"create trail pipeline");
  }


  if(!shaders_.glow.vertex.empty()) {
  const auto glow_vert=load(shaders_.glow.vertex);
  const auto glow_frag=load(shaders_.glow.fragment);
  stages[0].module=glow_vert;
  stages[1].module=glow_frag;
  attachment.srcColorBlendFactor=VK_BLEND_FACTOR_ONE;
  attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE;
  attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,
                                  &glow_pipeline_),"create emissive glow pipeline");
  }


  // Custom quad material uses a small push-constant block and emits six
  // procedural vertices. No SDL renderer, extra textures, or VBO required.
  if(!shaders_.quad.vertex.empty()) {
  const auto quad_vert=load(shaders_.quad.vertex);
  const auto quad_frag=load(shaders_.quad.fragment);
  stages[0].module=quad_vert;
  stages[1].module=quad_frag;
  VkPipelineVertexInputStateCreateInfo quad_vertex{};
  quad_vertex.sType=VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
  pipeline.pVertexInputState=&quad_vertex;
  VkPushConstantRange quad_range{VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,0,
                                  static_cast<std::uint32_t>(sizeof(std::array<float,16>))};
  VkPipelineLayoutCreateInfo quad_layout{};
  quad_layout.sType=VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
  quad_layout.pushConstantRangeCount=1;
  quad_layout.pPushConstantRanges=&quad_range;
  check(vkCreatePipelineLayout(device_,&quad_layout,nullptr,&quad_layout_),"create custom quad layout");
  pipeline.layout=quad_layout_;
  attachment.srcColorBlendFactor=VK_BLEND_FACTOR_SRC_ALPHA;
  attachment.dstColorBlendFactor=VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
  attachment.colorWriteMask=VK_COLOR_COMPONENT_R_BIT|VK_COLOR_COMPONENT_G_BIT|VK_COLOR_COMPONENT_B_BIT|VK_COLOR_COMPONENT_A_BIT;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&world_quad_pipeline_),"create custom world quad");
  pipeline.renderPass=present_pass_;
  check(vkCreateGraphicsPipelines(device_,VK_NULL_HANDLE,1,&pipeline,nullptr,&overlay_quad_pipeline_),"create custom overlay quad");
  }


}



void BatchLayer::Impl::destroy_pipeline() noexcept {
  for(auto* pipeline:{&pipeline_,&overlay_pipeline_,&volatile_pipeline_,&trail_pipeline_,&glow_pipeline_,&world_quad_pipeline_,&overlay_quad_pipeline_}) {
    if(*pipeline) vkDestroyPipeline(device_,*pipeline,nullptr);
    *pipeline=VK_NULL_HANDLE;
  }
  if(quad_layout_) vkDestroyPipelineLayout(device_,quad_layout_,nullptr);
  if(pipeline_layout_) vkDestroyPipelineLayout(device_,pipeline_layout_,nullptr);
  quad_layout_=pipeline_layout_=VK_NULL_HANDLE;
}
BatchLayer::Impl::~Impl() {
  if(!device_) return;
  destroy_pipeline();
  if(material_pool_) vkDestroyDescriptorPool(device_,material_pool_,nullptr);
  if(material_layout_) vkDestroyDescriptorSetLayout(device_,material_layout_,nullptr);
  if(material_buffer_) vkDestroyBuffer(device_,material_buffer_,nullptr);
  if(material_memory_) vkFreeMemory(device_,material_memory_,nullptr);
  if(buffer_) vkDestroyBuffer(device_,buffer_,nullptr);
  if(memory_) vkFreeMemory(device_,memory_,nullptr);
}

void BatchLayer::Impl::bind_scene(VkCommandBuffer command,VkPipeline pipeline) const {
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
  vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout_,0,1,&material_set_,0,nullptr);
  const VkDeviceSize offset=0;
  vkCmdBindVertexBuffers(command,0,1,&buffer_,&offset);
}

void BatchLayer::Impl::draw_quads(VkCommandBuffer command,bool hud) const {
  if(pushes_.empty()) return;
  vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,hud?overlay_quad_pipeline_:world_quad_pipeline_);
  for(const auto& push:pushes_) {
    if(push.overlay!=hud) continue;
    vkCmdPushConstants(command,quad_layout_,VK_SHADER_STAGE_VERTEX_BIT|VK_SHADER_STAGE_FRAGMENT_BIT,
                       0,sizeof(push.words),push.words.data());
    vkCmdDraw(command,6,1,0,0);
  }
}
BatchLayer::BatchLayer(BatchShaders shaders,std::vector<std::byte> material_data,std::size_t capacity)
  :impl_(std::make_unique<Impl>(std::move(shaders),std::move(material_data),capacity)) {}
BatchLayer::~BatchLayer()=default;
void BatchLayer::prepare(const LayerContext& context,const BatchFrame& frame) {
  auto& state=*impl_;
  if(!context.device || !context.physical || !context.scene_pass || !context.overlay_pass)
    throw std::invalid_argument("missing batch target");
  if(state.device_ && state.device_!=context.device) throw std::invalid_argument("batch layer cannot change devices");
  if(frame.vertices.size()>state.vertex_capacity_) throw std::invalid_argument("batch vertex capacity exceeded");
  for(const auto range:{frame.background,frame.foreground,frame.trail,frame.effect,frame.glow,frame.overlay})
    if(range.first>frame.vertices.size() || range.count>frame.vertices.size()-range.first ||
       range.count%3U!=0U) throw std::invalid_argument("invalid batch vertex range");
  const auto provided=[](const ShaderPair& pair){
    if(pair.vertex.empty()!=pair.fragment.empty()) throw std::invalid_argument("incomplete batch shader pair");
    return !pair.vertex.empty();
  };
  if(!provided(state.shaders_.color) || (!provided(state.shaders_.trail)&&frame.trail.count) ||
     (!provided(state.shaders_.effect)&&frame.effect.count) || (!provided(state.shaders_.glow)&&frame.glow.count) ||
     (!provided(state.shaders_.quad)&&!frame.pushes.empty())) throw std::invalid_argument("missing shader for batch submission");
  if(!state.device_) {
    state.device_=context.device;state.physical_device_=context.physical;
    state.create_buffer();state.create_material_storage();
  }
  if(state.generation_!=context.generation || !state.pipeline_) {
    state.destroy_pipeline();state.render_pass_=context.scene_pass;state.present_pass_=context.overlay_pass;
    state.create_pipeline();state.generation_=context.generation;
  }
  if(!frame.vertices.empty()) {
    void* mapped{};
    check(vkMapMemory(state.device_,state.memory_,0,VK_WHOLE_SIZE,0,&mapped),"map batch vertices");
    std::memcpy(mapped,frame.vertices.data(),frame.vertices.size_bytes());
    vkUnmapMemory(state.device_,state.memory_);
  }
  state.background_=frame.background;state.foreground_=frame.foreground;state.trail_=frame.trail;
  state.effect_=frame.effect;state.glow_=frame.glow;state.overlay_=frame.overlay;
  state.pushes_.assign(frame.pushes.begin(),frame.pushes.end());
}
void BatchLayer::background(VkCommandBuffer command) const {
  const auto& s=*impl_;s.bind_scene(command,s.pipeline_);
  vkCmdDraw(command,s.background_.count,1,s.background_.first,0);
}
void BatchLayer::foreground(VkCommandBuffer command) const {
  const auto& s=*impl_;s.bind_scene(command,s.pipeline_);
  vkCmdDraw(command,s.foreground_.count,1,s.foreground_.first,0);
  const auto draw=[&](VkPipeline pipeline,BatchRange range) {
    if(range.count) {vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);vkCmdDraw(command,range.count,1,range.first,0);}
  };
  draw(s.trail_pipeline_,s.trail_);draw(s.volatile_pipeline_,s.effect_);draw(s.glow_pipeline_,s.glow_);
  s.draw_quads(command,false);
}
void BatchLayer::overlay(VkCommandBuffer command) const {
  const auto& s=*impl_;s.bind_scene(command,s.overlay_pipeline_);
  vkCmdDraw(command,s.overlay_.count,1,s.overlay_.first,0);s.draw_quads(command,true);
}
} // namespace parallax
