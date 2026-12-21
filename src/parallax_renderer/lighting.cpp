#include "backend.hpp"
#include "vulkan_util.hpp"

#include <cmath>
#include <cstring>
#include <stdexcept>

namespace parallax {
namespace {
bool finite(Vec3 v) {return std::isfinite(v.x)&&std::isfinite(v.y)&&std::isfinite(v.z);}
bool color(Vec3 v) {return finite(v)&&v.x>=0&&v.y>=0&&v.z>=0;}
bool direction(Vec3 v) {return finite(v)&&v.x*v.x+v.y*v.y+v.z*v.z>1.0e-8F;}
bool positive(float v) {return std::isfinite(v)&&v>=0.0F;}
}
void validate_lighting(const SceneLighting& light) {
  if(!direction(light.key_direction)||!color(light.key_color)||!positive(light.key_intensity)||
     !color(light.ambient_color)||!positive(light.ambient_intensity)||!finite(light.eye)||
     !direction(light.view_direction)||light.points.size()>max_point_lights)
    throw std::invalid_argument("invalid scene lighting");
  for(const auto& point:light.points)
    if(!finite(point.position)||!color(point.color)||!positive(point.intensity)||
       !std::isfinite(point.radius)||point.radius<=0.0F)
      throw std::invalid_argument("invalid point light");
}
namespace detail {
namespace {
using Quad=std::array<float,4>;
struct alignas(16) GpuLighting {
  Quad key_direction,key_color,ambient,eye,view;
  std::array<Quad,max_point_lights> positions{},colors{};
};
static_assert(sizeof(GpuLighting)==(5U+2U*max_point_lights)*16U);
Quad pack(Vec3 v,float w) {return {v.x,v.y,v.z,w};}
GpuLighting encode(const SceneLighting& light) {
  GpuLighting result{pack(light.key_direction,0),pack(light.key_color,light.key_intensity),
    pack(light.ambient_color,light.ambient_intensity),pack(light.eye,light.orthographic?1.0F:0.0F),
    pack(light.view_direction,static_cast<float>(light.points.size())),{},{}};
  for(std::size_t i=0;i<light.points.size();++i) {
    const auto& point=light.points[i];
    result.positions[i]=pack(point.position,point.radius);result.colors[i]=pack(point.color,point.intensity);
  }
  return result;
}
}
LightingBuffer::~LightingBuffer() {
  if(!gpu.device) return;
  if(pool) vkDestroyDescriptorPool(gpu.device,pool,nullptr);
  if(layout) vkDestroyDescriptorSetLayout(gpu.device,layout,nullptr);
  gpu.destroy(buffer);
}
void LightingBuffer::init() {
  const VkDescriptorSetLayoutBinding binding{0,VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1,VK_SHADER_STAGE_FRAGMENT_BIT,nullptr};
  auto layout_info=structure<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
  layout_info.bindingCount=1;layout_info.pBindings=&binding;
  check(vkCreateDescriptorSetLayout(gpu.device,&layout_info,nullptr,&layout),"create lighting layout");
  const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,1};
  auto pool_info=structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
  pool_info.maxSets=1;pool_info.poolSizeCount=1;pool_info.pPoolSizes=&size;
  check(vkCreateDescriptorPool(gpu.device,&pool_info,nullptr,&pool),"create lighting pool");
  auto allocation=structure<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
  allocation.descriptorPool=pool;allocation.descriptorSetCount=1;allocation.pSetLayouts=&layout;
  check(vkAllocateDescriptorSets(gpu.device,&allocation,&descriptor),"allocate lighting descriptor");
  buffer=gpu.make_buffer(sizeof(GpuLighting),VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  const VkDescriptorBufferInfo info{buffer.handle,0,sizeof(GpuLighting)};
  auto write=structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
  write.dstSet=descriptor;write.dstBinding=0;write.descriptorCount=1;
  write.descriptorType=VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;write.pBufferInfo=&info;
  vkUpdateDescriptorSets(gpu.device,1,&write,0,nullptr);
}
void LightingBuffer::update(const SceneLighting& light) {
  validate_lighting(light);
  const auto encoded=encode(light);
  void* data{};
  check(vkMapMemory(gpu.device,buffer.memory,0,sizeof(encoded),0,&data),"map lighting buffer");
  std::memcpy(data,&encoded,sizeof(encoded));vkUnmapMemory(gpu.device,buffer.memory);
}
} // namespace detail
} // namespace parallax
