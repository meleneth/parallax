#include "backend.hpp"
#include "vulkan_util.hpp"

#include <cstring>
#include <limits>
#include <stdexcept>

namespace parallax::detail {
Resources::~Resources() {
  if(!gpu.device) return;
  for(auto& mesh:meshes) destroy(mesh);
  for(auto& texture:textures) destroy(texture);
  if(sampler) vkDestroySampler(gpu.device,sampler,nullptr);
  if(descriptors) vkDestroyDescriptorPool(gpu.device,descriptors,nullptr);
  if(texture_layout) vkDestroyDescriptorSetLayout(gpu.device,texture_layout,nullptr);
}

void Resources::init() {
  VkDescriptorSetLayoutBinding binding{};
  binding.binding=0;binding.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
  binding.descriptorCount=1;binding.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
  auto layout=structure<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
  layout.bindingCount=1;layout.pBindings=&binding;
  check(vkCreateDescriptorSetLayout(gpu.device,&layout,nullptr,&texture_layout),"create texture layout");
  VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,256U};
  auto pool=structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
  pool.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;pool.maxSets=256;pool.poolSizeCount=1;pool.pPoolSizes=&size;
  check(vkCreateDescriptorPool(gpu.device,&pool,nullptr,&descriptors),"create texture descriptor pool");
  auto sampling=structure<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
  sampling.magFilter=VK_FILTER_LINEAR;sampling.minFilter=VK_FILTER_LINEAR;
  sampling.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
  sampling.addressModeU=sampling.addressModeV=sampling.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;
  sampling.maxLod=0.0F;
  check(vkCreateSampler(gpu.device,&sampling,nullptr,&sampler),"create sampler");
}

void Resources::destroy(Mesh& mesh) noexcept {
  gpu.destroy(mesh.vertices);gpu.destroy(mesh.indices);mesh.count=0;
}

void Resources::destroy(Texture& texture) noexcept {
  if(texture.descriptor) (void)vkFreeDescriptorSets(gpu.device,descriptors,1,&texture.descriptor);
  texture.descriptor=VK_NULL_HANDLE;gpu.destroy(texture.image);
}

Buffer Resources::stage(std::span<const std::byte> bytes) {
  auto buffer=gpu.make_buffer(bytes.size_bytes(),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
    VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
  try {
    void* mapped{};
    check(vkMapMemory(gpu.device,buffer.memory,0,bytes.size_bytes(),0,&mapped),"map staging memory");
    std::memcpy(mapped,bytes.data(),bytes.size_bytes());
    vkUnmapMemory(gpu.device,buffer.memory);
    return buffer;
  } catch(...) {gpu.destroy(buffer);throw;}
}

Buffer Resources::upload_buffer(std::span<const std::byte> bytes,VkBufferUsageFlags usage,VkAccessFlags access) {
  auto staging=stage(bytes);
  Buffer result{};
  try {
    result=gpu.make_buffer(bytes.size_bytes(),usage|VK_BUFFER_USAGE_TRANSFER_DST_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    gpu.immediate([&](VkCommandBuffer upload){
      VkBufferCopy region{0,0,bytes.size_bytes()};
      vkCmdCopyBuffer(upload,staging.handle,result.handle,1,&region);
      auto barrier=structure<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
      barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=access;
      barrier.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
      barrier.buffer=result.handle;barrier.size=VK_WHOLE_SIZE;
      vkCmdPipelineBarrier(upload,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
        0,0,nullptr,1,&barrier,0,nullptr);
    });
  } catch(...) {gpu.destroy(staging);gpu.destroy(result);throw;}
  gpu.destroy(staging);
  return result;
}

MeshHandle Resources::upload(MeshData data) {
  validate_mesh(data);
  if(meshes.size()>=std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("mesh handle space exhausted");
  Mesh mesh{};
  try {
    mesh.vertices=upload_buffer(std::as_bytes(data.vertices),VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,VK_ACCESS_VERTEX_ATTRIBUTE_READ_BIT);
    mesh.indices=upload_buffer(std::as_bytes(data.indices),VK_BUFFER_USAGE_INDEX_BUFFER_BIT,VK_ACCESS_INDEX_READ_BIT);
    mesh.count=static_cast<std::uint32_t>(data.indices.size());
    meshes.push_back(mesh);
  } catch(...) {destroy(mesh);throw;}
  return {static_cast<std::uint32_t>(meshes.size())};
}

TextureHandle Resources::upload(TextureData data) {
  validate_texture(data);
  if(data.width>gpu.properties.limits.maxImageDimension2D || data.height>gpu.properties.limits.maxImageDimension2D)
    throw std::invalid_argument("texture exceeds device dimensions");
  if(textures.size()>=std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("texture handle space exhausted");
  auto staging=stage(std::as_bytes(data.rgba));
  Texture texture{};
  try {
    texture.image=gpu.make_image({data.width,data.height},VK_FORMAT_R8G8B8A8_SRGB,
      VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
    gpu.immediate([&](VkCommandBuffer upload){
      auto barrier=structure<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
      barrier.oldLayout=VK_IMAGE_LAYOUT_UNDEFINED;barrier.newLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
      barrier.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
      barrier.image=texture.image.handle;barrier.subresourceRange={VK_IMAGE_ASPECT_COLOR_BIT,0,1,0,1};
      barrier.dstAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;
      vkCmdPipelineBarrier(upload,VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,VK_PIPELINE_STAGE_TRANSFER_BIT,
        0,0,nullptr,0,nullptr,1,&barrier);
      VkBufferImageCopy copy{};
      copy.imageSubresource={VK_IMAGE_ASPECT_COLOR_BIT,0,0,1};
      copy.imageExtent={data.width,data.height,1};
      vkCmdCopyBufferToImage(upload,staging.handle,texture.image.handle,VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,1,&copy);
      barrier.oldLayout=VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;barrier.newLayout=VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
      barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=VK_ACCESS_SHADER_READ_BIT;
      vkCmdPipelineBarrier(upload,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0,0,nullptr,0,nullptr,1,&barrier);
    });
    auto alloc=structure<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO);
    alloc.descriptorPool=descriptors;alloc.descriptorSetCount=1;alloc.pSetLayouts=&texture_layout;
    check(vkAllocateDescriptorSets(gpu.device,&alloc,&texture.descriptor),"allocate texture descriptor");
    VkDescriptorImageInfo image_info{sampler,texture.image.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    auto write=structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
    write.dstSet=texture.descriptor;write.dstBinding=0;write.descriptorCount=1;
    write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image_info;
    vkUpdateDescriptorSets(gpu.device,1,&write,0,nullptr);
    textures.push_back(texture);
  } catch(...) {gpu.destroy(staging);destroy(texture);throw;}
  gpu.destroy(staging);
  return {static_cast<std::uint32_t>(textures.size())};
}

Mesh& Resources::mesh_for(MeshHandle handle) {
  if(handle.value==0U || handle.value>meshes.size() || !meshes[handle.value-1U].vertices.handle)
    throw std::invalid_argument("invalid mesh handle");
  return meshes[handle.value-1U];
}

Texture& Resources::texture_for(TextureHandle handle) {
  if(handle.value==0U || handle.value>textures.size() || !textures[handle.value-1U].descriptor)
    throw std::invalid_argument("invalid texture handle");
  return textures[handle.value-1U];
}

void Resources::release(MeshHandle handle) {
  auto& mesh=mesh_for(handle);
  gpu.wait_idle("wait before mesh release");
  destroy(mesh);
}
void Resources::release(TextureHandle handle) {
  auto& texture=texture_for(handle);
  gpu.wait_idle("wait before texture release");
  destroy(texture);
}
} // namespace parallax::detail
