#include "parallax/renderer.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace parallax {
namespace {
template<class T>
T structure(VkStructureType type) {
  T value{};
  value.sType=type;
  return value;
}
void check(VkResult result,const char* operation) {
  if(result!=VK_SUCCESS) throw std::runtime_error(std::string(operation)+": VkResult "+std::to_string(result));
}
template<class T,class Query>
std::vector<T> enumerate(Query query) {
  for(;;) {
    std::uint32_t count{};
    check(query(&count,static_cast<T*>(nullptr)),"enumerate count");
    std::vector<T> result(count);
    if(count==0U) return result;
    const auto status=query(&count,result.data());
    if(status==VK_INCOMPLETE) continue;
    check(status,"enumerate values");
    result.resize(count);
    return result;
  }
}
constexpr auto timeout=std::numeric_limits<std::uint64_t>::max();
constexpr auto no_family=std::numeric_limits<std::uint32_t>::max();
struct Buffer {
  VkBuffer handle{};
  VkDeviceMemory memory{};
};
struct Image {
  VkImage handle{};
  VkDeviceMemory memory{};
  VkImageView view{};
};
struct Mesh {
  Buffer vertices,indices;
  std::uint32_t count{};
};
struct Texture {
  Image image;
  VkDescriptorSet descriptor{};
};
struct Push {
  Mat4 mvp,model;
};
static_assert(sizeof(Push)==128U);
}

struct Renderer::Impl {
  VkInstance instance{};
  VkSurfaceKHR surface{};
  VkPhysicalDevice physical{};
  VkPhysicalDeviceProperties properties{};
  VkDevice device{};
  std::uint32_t graphics_family{no_family},present_family{no_family};
  VkQueue graphics_queue{},present_queue{};
  VkCommandPool command_pool{};
  VkCommandBuffer command{};
  VkFence frame_fence{};
  VkSemaphore acquired{};
  VkDescriptorSetLayout texture_layout{};
  VkDescriptorPool descriptors{};
  VkSampler sampler{};
  VkPipelineLayout pipeline_layout{};
  VkShaderModule vertex_shader{},fragment_shader{};
  VkSwapchainKHR swapchain{};
  VkFormat color_format{VK_FORMAT_UNDEFINED},depth_format{VK_FORMAT_UNDEFINED};
  VkExtent2D extent{},requested{};
  VkRenderPass render_pass{};
  VkPipeline pipeline{};
  Image depth;
  std::vector<VkImageView> views;
  std::vector<VkFramebuffer> framebuffers;
  // A present wait semaphore is associated with its swapchain image, not
  // the frame fence. Re-acquisition proves the previous present wait is done.
  std::vector<VkSemaphore> rendered;
  std::vector<Mesh> meshes;
  std::vector<Texture> textures;
  bool recreate{true};

  ~Impl() {
    if(!device) return;
    (void)vkDeviceWaitIdle(device);
    destroy_swapchain();
    for(auto& mesh:meshes) destroy(mesh);
    for(auto& texture:textures) destroy(texture);
    if(pipeline_layout) vkDestroyPipelineLayout(device,pipeline_layout,nullptr);
    if(vertex_shader) vkDestroyShaderModule(device,vertex_shader,nullptr);
    if(fragment_shader) vkDestroyShaderModule(device,fragment_shader,nullptr);
    if(sampler) vkDestroySampler(device,sampler,nullptr);
    if(descriptors) vkDestroyDescriptorPool(device,descriptors,nullptr);
    if(texture_layout) vkDestroyDescriptorSetLayout(device,texture_layout,nullptr);
    if(frame_fence) vkDestroyFence(device,frame_fence,nullptr);
    if(acquired) vkDestroySemaphore(device,acquired,nullptr);
    if(command_pool) vkDestroyCommandPool(device,command_pool,nullptr);
    vkDestroyDevice(device,nullptr);
  }

  void init(const RendererConfig& config) {
    if(!config.instance || !config.surface) throw std::invalid_argument("Vulkan instance and surface required");
    instance=config.instance;surface=config.surface;
    choose_device();
    const float priority=1.0F;
    std::array<VkDeviceQueueCreateInfo,2> queues{};
    queues[0]=structure<VkDeviceQueueCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO);
    queues[0].queueFamilyIndex=graphics_family;queues[0].queueCount=1;queues[0].pQueuePriorities=&priority;
    queues[1]=queues[0];queues[1].queueFamilyIndex=present_family;
    const char* extension=VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    auto info=structure<VkDeviceCreateInfo>(VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO);
    info.queueCreateInfoCount=graphics_family==present_family?1U:2U;
    info.pQueueCreateInfos=queues.data();info.enabledExtensionCount=1;info.ppEnabledExtensionNames=&extension;
    check(vkCreateDevice(physical,&info,nullptr,&device),"create logical device");
    vkGetDeviceQueue(device,graphics_family,0,&graphics_queue);
    vkGetDeviceQueue(device,present_family,0,&present_queue);

    auto pool=structure<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO);
    pool.flags=VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;pool.queueFamilyIndex=graphics_family;
    check(vkCreateCommandPool(device,&pool,nullptr,&command_pool),"create command pool");
    auto allocation=structure<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    allocation.commandPool=command_pool;allocation.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;allocation.commandBufferCount=1;
    check(vkAllocateCommandBuffers(device,&allocation,&command),"allocate frame command buffer");
    auto fence=structure<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
    fence.flags=VK_FENCE_CREATE_SIGNALED_BIT;
    check(vkCreateFence(device,&fence,nullptr,&frame_fence),"create frame fence");
    auto sync=structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    check(vkCreateSemaphore(device,&sync,nullptr,&acquired),"create acquire semaphore");
    init_materials();
    vertex_shader=create_shader(config.vertex_shader);
    fragment_shader=create_shader(config.fragment_shader);
    depth_format=choose_depth();
  }

  void choose_device() {
    const auto devices=enumerate<VkPhysicalDevice>([&](auto* count, auto* data){
      return vkEnumeratePhysicalDevices(instance,count,data);
    });
    unsigned best=0;
    for(const auto candidate:devices) {
      VkPhysicalDeviceProperties props{};
      vkGetPhysicalDeviceProperties(candidate,&props);
      if(props.apiVersion<VK_API_VERSION_1_2) continue;
      const auto extensions=enumerate<VkExtensionProperties>([&](auto* count,auto* data){
        return vkEnumerateDeviceExtensionProperties(candidate,nullptr,count,data);
      });
      if(!std::ranges::any_of(extensions,[](const auto& item){
        return std::strcmp(item.extensionName,VK_KHR_SWAPCHAIN_EXTENSION_NAME)==0;
      })) continue;
      std::uint32_t count{};
      vkGetPhysicalDeviceQueueFamilyProperties(candidate,&count,nullptr);
      std::vector<VkQueueFamilyProperties> families(count);
      vkGetPhysicalDeviceQueueFamilyProperties(candidate,&count,families.data());
      std::uint32_t graphics=no_family,present=no_family;
      for(std::uint32_t i=0;i<count;++i) {
        if(families[i].queueCount==0U) continue;
        VkBool32 supported{};
        check(vkGetPhysicalDeviceSurfaceSupportKHR(candidate,i,surface,&supported),"query present support");
        const bool draws=(families[i].queueFlags&VK_QUEUE_GRAPHICS_BIT)!=0U;
        if(draws && graphics==no_family) graphics=i;
        if(supported && present==no_family) present=i;
        if(draws && supported) {graphics=present=i;break;}
      }
      if(graphics==no_family || present==no_family) continue;
      const auto formats=enumerate<VkSurfaceFormatKHR>([&](auto* n,auto* data){
        return vkGetPhysicalDeviceSurfaceFormatsKHR(candidate,surface,n,data);
      });
      if(!std::ranges::any_of(formats,[](const auto& f){
        return f.colorSpace==VK_COLOR_SPACE_SRGB_NONLINEAR_KHR &&
          (f.format==VK_FORMAT_B8G8R8A8_SRGB || f.format==VK_FORMAT_R8G8B8A8_SRGB || f.format==VK_FORMAT_UNDEFINED);
      })) continue;
      const unsigned score=props.deviceType==VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU?3U:
        props.deviceType==VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU?2U:1U;
      if(score>best) {
        best=score;physical=candidate;properties=props;graphics_family=graphics;present_family=present;
      }
    }
    if(!physical) throw std::runtime_error("no Vulkan 1.2 device with graphics, presentation and sRGB surface support");
  }

  VkShaderModule create_shader(std::span<const std::uint32_t> words) {
    if(words.size()<5U || words.front()!=0x07230203U) throw std::invalid_argument("invalid SPIR-V module");
    auto info=structure<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO);
    info.codeSize=words.size_bytes();info.pCode=words.data();
    VkShaderModule result{};
    check(vkCreateShaderModule(device,&info,nullptr,&result),"create shader");
    return result;
  }
  void init_materials() {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding=0;binding.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.descriptorCount=1;binding.stageFlags=VK_SHADER_STAGE_FRAGMENT_BIT;
    auto layout=structure<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO);
    layout.bindingCount=1;layout.pBindings=&binding;
    check(vkCreateDescriptorSetLayout(device,&layout,nullptr,&texture_layout),"create texture layout");
    VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,256U};
    auto pool=structure<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO);
    pool.flags=VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;pool.maxSets=256;pool.poolSizeCount=1;pool.pPoolSizes=&size;
    check(vkCreateDescriptorPool(device,&pool,nullptr,&descriptors),"create texture descriptor pool");
    auto sampling=structure<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO);
    sampling.magFilter=VK_FILTER_LINEAR;sampling.minFilter=VK_FILTER_LINEAR;
    sampling.mipmapMode=VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampling.addressModeU=sampling.addressModeV=sampling.addressModeW=VK_SAMPLER_ADDRESS_MODE_REPEAT;
    sampling.maxLod=0.0F;
    check(vkCreateSampler(device,&sampling,nullptr,&sampler),"create sampler");
    VkPushConstantRange range{VK_SHADER_STAGE_VERTEX_BIT,0U,static_cast<std::uint32_t>(sizeof(Push))};
    auto pipe=structure<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO);
    pipe.setLayoutCount=1;pipe.pSetLayouts=&texture_layout;pipe.pushConstantRangeCount=1;pipe.pPushConstantRanges=&range;
    check(vkCreatePipelineLayout(device,&pipe,nullptr,&pipeline_layout),"create pipeline layout");
  }

  std::uint32_t memory_type(std::uint32_t allowed,VkMemoryPropertyFlags flags) const {
    VkPhysicalDeviceMemoryProperties memory{};
    vkGetPhysicalDeviceMemoryProperties(physical,&memory);
    for(std::uint32_t i=0;i<memory.memoryTypeCount;++i)
      if((allowed&(1U<<i))!=0U && (memory.memoryTypes[i].propertyFlags&flags)==flags) return i;
    throw std::runtime_error("required Vulkan memory type unavailable");
  }
  void destroy(Buffer& buffer) noexcept {
    if(buffer.handle) vkDestroyBuffer(device,buffer.handle,nullptr);
    if(buffer.memory) vkFreeMemory(device,buffer.memory,nullptr);
    buffer={};
  }
  void destroy(Image& image) noexcept {
    if(image.view) vkDestroyImageView(device,image.view,nullptr);
    if(image.handle) vkDestroyImage(device,image.handle,nullptr);
    if(image.memory) vkFreeMemory(device,image.memory,nullptr);
    image={};
  }
  void destroy(Mesh& mesh) noexcept {
    destroy(mesh.vertices);destroy(mesh.indices);mesh.count=0;
  }
  void destroy(Texture& texture) noexcept {
    if(texture.descriptor) (void)vkFreeDescriptorSets(device,descriptors,1,&texture.descriptor);
    texture.descriptor=VK_NULL_HANDLE;destroy(texture.image);
  }
  Buffer make_buffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkMemoryPropertyFlags flags) {
    Buffer result{};
    try {
      auto info=structure<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO);
      info.size=bytes;info.usage=usage;info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
      check(vkCreateBuffer(device,&info,nullptr,&result.handle),"create buffer");
      VkMemoryRequirements requirements{};
      vkGetBufferMemoryRequirements(device,result.handle,&requirements);
      auto alloc=structure<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
      alloc.allocationSize=requirements.size;alloc.memoryTypeIndex=memory_type(requirements.memoryTypeBits,flags);
      check(vkAllocateMemory(device,&alloc,nullptr,&result.memory),"allocate buffer memory");
      check(vkBindBufferMemory(device,result.handle,result.memory,0),"bind buffer memory");
      return result;
    } catch(...) {destroy(result);throw;}
  }
  VkImageView make_view(VkImage image,VkFormat format,VkImageAspectFlags aspect) {
    auto info=structure<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
    info.image=image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=format;
    info.subresourceRange={aspect,0,1,0,1};
    VkImageView view{};
    check(vkCreateImageView(device,&info,nullptr,&view),"create image view");
    return view;
  }
  Image make_image(VkExtent2D dimensions,VkFormat format,VkImageUsageFlags usage,VkImageAspectFlags aspect) {
    Image result{};
    try {
      auto info=structure<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO);
      info.imageType=VK_IMAGE_TYPE_2D;info.extent={dimensions.width,dimensions.height,1};
      info.mipLevels=1;info.arrayLayers=1;info.format=format;info.tiling=VK_IMAGE_TILING_OPTIMAL;
      info.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;info.usage=usage;info.samples=VK_SAMPLE_COUNT_1_BIT;
      info.sharingMode=VK_SHARING_MODE_EXCLUSIVE;
      check(vkCreateImage(device,&info,nullptr,&result.handle),"create image");
      VkMemoryRequirements requirements{};
      vkGetImageMemoryRequirements(device,result.handle,&requirements);
      auto alloc=structure<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO);
      alloc.allocationSize=requirements.size;
      alloc.memoryTypeIndex=memory_type(requirements.memoryTypeBits,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      check(vkAllocateMemory(device,&alloc,nullptr,&result.memory),"allocate image memory");
      check(vkBindImageMemory(device,result.handle,result.memory,0),"bind image memory");
      result.view=make_view(result.handle,format,aspect);
      return result;
    } catch(...) {destroy(result);throw;}
  }
  template<class Record>
  void immediate(Record record) {
    // Uploads are deliberately synchronous; there is no resource upload on
    // the per-frame render path. Separate command buffer, same graphics queue.
    VkCommandBuffer temporary{};
    auto alloc=structure<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO);
    alloc.commandPool=command_pool;alloc.level=VK_COMMAND_BUFFER_LEVEL_PRIMARY;alloc.commandBufferCount=1;
    check(vkAllocateCommandBuffers(device,&alloc,&temporary),"allocate upload command");
    try {
      auto begin=structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
      begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
      check(vkBeginCommandBuffer(temporary,&begin),"begin upload");
      record(temporary);
      check(vkEndCommandBuffer(temporary),"end upload");
      auto submit=structure<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
      submit.commandBufferCount=1;submit.pCommandBuffers=&temporary;
      check(vkQueueSubmit(graphics_queue,1,&submit,VK_NULL_HANDLE),"submit upload");
      check(vkQueueWaitIdle(graphics_queue),"complete upload");
    } catch(...) {
      (void)vkQueueWaitIdle(graphics_queue);
      vkFreeCommandBuffers(device,command_pool,1,&temporary);throw;
    }
    vkFreeCommandBuffers(device,command_pool,1,&temporary);
  }
  Buffer stage(std::span<const std::byte> bytes) {
    auto buffer=make_buffer(bytes.size_bytes(),VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT|VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    try {
      void* mapped{};
      check(vkMapMemory(device,buffer.memory,0,bytes.size_bytes(),0,&mapped),"map staging memory");
      std::memcpy(mapped,bytes.data(),bytes.size_bytes());
      vkUnmapMemory(device,buffer.memory);
      return buffer;
    } catch(...) {destroy(buffer);throw;}
  }
  Buffer upload_buffer(std::span<const std::byte> bytes,VkBufferUsageFlags usage,VkAccessFlags access) {
    auto staging=stage(bytes);
    Buffer result{};
    try {
      result=make_buffer(bytes.size_bytes(),usage|VK_BUFFER_USAGE_TRANSFER_DST_BIT,VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
      immediate([&](VkCommandBuffer upload){
        VkBufferCopy region{0,0,bytes.size_bytes()};
        vkCmdCopyBuffer(upload,staging.handle,result.handle,1,&region);
        auto barrier=structure<VkBufferMemoryBarrier>(VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
        barrier.srcAccessMask=VK_ACCESS_TRANSFER_WRITE_BIT;barrier.dstAccessMask=access;
        barrier.srcQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;barrier.dstQueueFamilyIndex=VK_QUEUE_FAMILY_IGNORED;
        barrier.buffer=result.handle;barrier.size=VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(upload,VK_PIPELINE_STAGE_TRANSFER_BIT,VK_PIPELINE_STAGE_VERTEX_INPUT_BIT,
          0,0,nullptr,1,&barrier,0,nullptr);
      });
    } catch(...) {destroy(staging);destroy(result);throw;}
    destroy(staging);
    return result;
  }
  MeshHandle upload(MeshData data) {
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
  TextureHandle upload(TextureData data) {
    validate_texture(data);
    if(data.width>properties.limits.maxImageDimension2D || data.height>properties.limits.maxImageDimension2D)
      throw std::invalid_argument("texture exceeds device dimensions");
    if(textures.size()>=std::numeric_limits<std::uint32_t>::max()) throw std::runtime_error("texture handle space exhausted");
    auto staging=stage(std::as_bytes(data.rgba));
    Texture texture{};
    try {
      texture.image=make_image({data.width,data.height},VK_FORMAT_R8G8B8A8_SRGB,
        VK_IMAGE_USAGE_TRANSFER_DST_BIT|VK_IMAGE_USAGE_SAMPLED_BIT,VK_IMAGE_ASPECT_COLOR_BIT);
      immediate([&](VkCommandBuffer upload){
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
      check(vkAllocateDescriptorSets(device,&alloc,&texture.descriptor),"allocate texture descriptor");
      VkDescriptorImageInfo image_info{sampler,texture.image.view,VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
      auto write=structure<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET);
      write.dstSet=texture.descriptor;write.dstBinding=0;write.descriptorCount=1;
      write.descriptorType=VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;write.pImageInfo=&image_info;
      vkUpdateDescriptorSets(device,1,&write,0,nullptr);
      textures.push_back(texture);
    } catch(...) {destroy(staging);destroy(texture);throw;}
    destroy(staging);
    return {static_cast<std::uint32_t>(textures.size())};
  }

  Mesh& mesh_for(MeshHandle handle) {
    if(handle.value==0U || handle.value>meshes.size() || !meshes[handle.value-1U].vertices.handle)
      throw std::invalid_argument("invalid mesh handle");
    return meshes[handle.value-1U];
  }
  Texture& texture_for(TextureHandle handle) {
    if(handle.value==0U || handle.value>textures.size() || !textures[handle.value-1U].descriptor)
      throw std::invalid_argument("invalid texture handle");
    return textures[handle.value-1U];
  }
  VkFormat choose_depth() const {
    for(const auto format:{VK_FORMAT_D32_SFLOAT,VK_FORMAT_D24_UNORM_S8_UINT,VK_FORMAT_D16_UNORM}) {
      VkFormatProperties props{};
      vkGetPhysicalDeviceFormatProperties(physical,format,&props);
      if((props.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)!=0U) return format;
    }
    throw std::runtime_error("no supported depth attachment format");
  }

  void destroy_swapchain() noexcept {
    for(const auto framebuffer:framebuffers) if(framebuffer) vkDestroyFramebuffer(device,framebuffer,nullptr);
    framebuffers.clear();
    destroy(depth);
    if(pipeline) vkDestroyPipeline(device,pipeline,nullptr);
    pipeline=VK_NULL_HANDLE;
    if(render_pass) vkDestroyRenderPass(device,render_pass,nullptr);
    render_pass=VK_NULL_HANDLE;
    for(const auto view:views) if(view) vkDestroyImageView(device,view,nullptr);
    views.clear();
    for(const auto semaphore:rendered) if(semaphore) vkDestroySemaphore(device,semaphore,nullptr);
    rendered.clear();
    if(swapchain) vkDestroySwapchainKHR(device,swapchain,nullptr);
    swapchain=VK_NULL_HANDLE;
  }
  bool rebuild(std::uint32_t width,std::uint32_t height) {
    recreate=true;
    check(vkDeviceWaitIdle(device),"wait before swapchain recreation");
    destroy_swapchain();
    VkSurfaceCapabilitiesKHR caps{};
    check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical,surface,&caps),"query surface capabilities");
    if(caps.currentExtent.width!=std::numeric_limits<std::uint32_t>::max()) extent=caps.currentExtent;
    else extent={std::clamp(width,caps.minImageExtent.width,caps.maxImageExtent.width),
                 std::clamp(height,caps.minImageExtent.height,caps.maxImageExtent.height)};
    if(extent.width==0U || extent.height==0U) return false;
    if((caps.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)==0U)
      throw std::runtime_error("surface cannot be a color attachment");
    const auto formats=enumerate<VkSurfaceFormatKHR>([&](auto* count,auto* data){
      return vkGetPhysicalDeviceSurfaceFormatsKHR(physical,surface,count,data);
    });
    VkSurfaceFormatKHR selected{VK_FORMAT_UNDEFINED,VK_COLOR_SPACE_SRGB_NONLINEAR_KHR};
    for(const auto& format:formats) {
      if(format.colorSpace!=VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) continue;
      if(format.format==VK_FORMAT_B8G8R8A8_SRGB || format.format==VK_FORMAT_UNDEFINED) {
        selected={VK_FORMAT_B8G8R8A8_SRGB,format.colorSpace};break;
      }
      if(format.format==VK_FORMAT_R8G8B8A8_SRGB) selected=format;
    }
    if(selected.format==VK_FORMAT_UNDEFINED) throw std::runtime_error("sRGB swapchain unavailable");
    color_format=selected.format;
    auto count=caps.minImageCount;
    if(count<std::numeric_limits<std::uint32_t>::max()) ++count;
    if(caps.maxImageCount!=0U) count=std::min(count,caps.maxImageCount);
    auto alpha=VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    for(const auto candidate:{VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR,
                              VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR,VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR}) {
      if((caps.supportedCompositeAlpha&static_cast<VkCompositeAlphaFlagsKHR>(candidate))!=0U) {alpha=candidate;break;}
    }
    const std::array families{graphics_family,present_family};
    auto info=structure<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
    info.surface=surface;info.minImageCount=count;info.imageFormat=color_format;info.imageColorSpace=selected.colorSpace;
    info.imageExtent=extent;info.imageArrayLayers=1;info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    info.imageSharingMode=graphics_family==present_family?VK_SHARING_MODE_EXCLUSIVE:VK_SHARING_MODE_CONCURRENT;
    if(graphics_family!=present_family) {info.queueFamilyIndexCount=2;info.pQueueFamilyIndices=families.data();}
    info.preTransform=caps.currentTransform;info.compositeAlpha=alpha;info.presentMode=VK_PRESENT_MODE_FIFO_KHR;info.clipped=VK_TRUE;
    check(vkCreateSwapchainKHR(device,&info,nullptr,&swapchain),"create swapchain");
    const auto images=enumerate<VkImage>([&](auto* n,auto* data){return vkGetSwapchainImagesKHR(device,swapchain,n,data);});
    views.resize(images.size());framebuffers.resize(images.size());rendered.resize(images.size());
    for(std::size_t i=0;i<images.size();++i) views[i]=make_view(images[i],color_format,VK_IMAGE_ASPECT_COLOR_BIT);
    depth=make_image(extent,depth_format,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
    create_render_pass();create_pipeline();
    auto sync=structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
    for(std::size_t i=0;i<images.size();++i) {
      const std::array attachments{views[i],depth.view};
      auto fb=structure<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
      fb.renderPass=render_pass;fb.attachmentCount=2;fb.pAttachments=attachments.data();
      fb.width=extent.width;fb.height=extent.height;fb.layers=1;
      check(vkCreateFramebuffer(device,&fb,nullptr,&framebuffers[i]),"create framebuffer");
      check(vkCreateSemaphore(device,&sync,nullptr,&rendered[i]),"create present semaphore");
    }
    requested={width,height};recreate=false;
    return true;
  }

  void create_render_pass() {
    std::array<VkAttachmentDescription,2> attachments{};
    auto& color=attachments[0];color.format=color_format;color.samples=VK_SAMPLE_COUNT_1_BIT;
    color.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;color.storeOp=VK_ATTACHMENT_STORE_OP_STORE;
    color.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;color.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    color.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;color.finalLayout=VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    auto& depth_desc=attachments[1];depth_desc.format=depth_format;depth_desc.samples=VK_SAMPLE_COUNT_1_BIT;
    depth_desc.loadOp=VK_ATTACHMENT_LOAD_OP_CLEAR;depth_desc.storeOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_desc.stencilLoadOp=VK_ATTACHMENT_LOAD_OP_DONT_CARE;depth_desc.stencilStoreOp=VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depth_desc.initialLayout=VK_IMAGE_LAYOUT_UNDEFINED;depth_desc.finalLayout=VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
    const VkAttachmentReference color_ref{0,VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth_ref{1,VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint=VK_PIPELINE_BIND_POINT_GRAPHICS;subpass.colorAttachmentCount=1;
    subpass.pColorAttachments=&color_ref;subpass.pDepthStencilAttachment=&depth_ref;
    VkSubpassDependency dependency{};
    dependency.srcSubpass=VK_SUBPASS_EXTERNAL;dependency.dstSubpass=0;
    dependency.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|
      VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependency.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|
      VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    auto info=structure<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
    info.attachmentCount=2;info.pAttachments=attachments.data();info.subpassCount=1;info.pSubpasses=&subpass;
    info.dependencyCount=1;info.pDependencies=&dependency;
    check(vkCreateRenderPass(device,&info,nullptr,&render_pass),"create render pass");
  }
  void create_pipeline() {
    std::array<VkPipelineShaderStageCreateInfo,2> stages{};
    stages[0]=structure<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
    stages[0].stage=VK_SHADER_STAGE_VERTEX_BIT;stages[0].module=vertex_shader;stages[0].pName="main";
    stages[1]=stages[0];stages[1].stage=VK_SHADER_STAGE_FRAGMENT_BIT;stages[1].module=fragment_shader;
    const VkVertexInputBindingDescription binding{0,static_cast<std::uint32_t>(sizeof(Vertex)),VK_VERTEX_INPUT_RATE_VERTEX};
    const std::array<VkVertexInputAttributeDescription,3> attributes{{
      {0,0,VK_FORMAT_R32G32B32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,position))},
      {1,0,VK_FORMAT_R32G32B32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,normal))},
      {2,0,VK_FORMAT_R32G32_SFLOAT,static_cast<std::uint32_t>(offsetof(Vertex,uv))}
    }};
    auto vertex=structure<VkPipelineVertexInputStateCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO);
    vertex.vertexBindingDescriptionCount=1;vertex.pVertexBindingDescriptions=&binding;
    vertex.vertexAttributeDescriptionCount=3;vertex.pVertexAttributeDescriptions=attributes.data();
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
    check(vkCreateGraphicsPipelines(device,VK_NULL_HANDLE,1,&info,nullptr,&pipeline),"create depth pipeline");
  }

  FrameResult render(const Frame& frame,std::uint32_t width,std::uint32_t height) {
    if(width==0U || height==0U) return FrameResult::Deferred;
    // Reject stale handles before acquiring an image or modifying synchronization.
    for(const auto& draw:frame.draws) { (void)mesh_for(draw.mesh);(void)texture_for(draw.texture); }
    if(recreate || width!=requested.width || height!=requested.height)
      if(!rebuild(width,height)) return FrameResult::Deferred;
    check(vkWaitForFences(device,1,&frame_fence,VK_TRUE,timeout),"wait for frame");
    std::uint32_t index{};
    const auto acquisition=vkAcquireNextImageKHR(device,swapchain,timeout,acquired,VK_NULL_HANDLE,&index);
    if(acquisition==VK_ERROR_OUT_OF_DATE_KHR) {recreate=true;return FrameResult::Deferred;}
    if(acquisition!=VK_SUBOPTIMAL_KHR) check(acquisition,"acquire swapchain image");
    check(vkResetCommandBuffer(command,0),"reset frame command");
    auto begin=structure<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO);
    begin.flags=VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(vkBeginCommandBuffer(command,&begin),"begin frame");
    std::array<VkClearValue,2> clear{};
    std::copy(frame.clear.begin(),frame.clear.end(),clear[0].color.float32);
    clear[1].depthStencil={1.0F,0U};
    auto pass=structure<VkRenderPassBeginInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO);
    pass.renderPass=render_pass;pass.framebuffer=framebuffers[index];pass.renderArea={{0,0},extent};
    pass.clearValueCount=2;pass.pClearValues=clear.data();
    vkCmdBeginRenderPass(command,&pass,VK_SUBPASS_CONTENTS_INLINE);
    vkCmdBindPipeline(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline);
    const VkViewport viewport{0.0F,0.0F,static_cast<float>(extent.width),static_cast<float>(extent.height),0.0F,1.0F};
    const VkRect2D scissor{{0,0},extent};
    vkCmdSetViewport(command,0,1,&viewport);vkCmdSetScissor(command,0,1,&scissor);
    const Mat4 vp=frame.camera.view_projection();
    const VkDeviceSize offset=0;
    for(const auto& draw:frame.draws) {
      const auto& mesh=mesh_for(draw.mesh);
      const auto& texture=texture_for(draw.texture);
      const Push push{vp*draw.transform,draw.transform};
      vkCmdPushConstants(command,pipeline_layout,VK_SHADER_STAGE_VERTEX_BIT,0,static_cast<std::uint32_t>(sizeof(push)),&push);
      vkCmdBindVertexBuffers(command,0,1,&mesh.vertices.handle,&offset);
      vkCmdBindIndexBuffer(command,mesh.indices.handle,0,VK_INDEX_TYPE_UINT32);
      vkCmdBindDescriptorSets(command,VK_PIPELINE_BIND_POINT_GRAPHICS,pipeline_layout,0,1,&texture.descriptor,0,nullptr);
      vkCmdDrawIndexed(command,mesh.count,1,0,0,0);
    }
    vkCmdEndRenderPass(command);
    check(vkEndCommandBuffer(command),"end frame");
    check(vkResetFences(device,1,&frame_fence),"reset frame fence");
    const VkPipelineStageFlags wait_stage=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    auto submit=structure<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO);
    submit.waitSemaphoreCount=1;submit.pWaitSemaphores=&acquired;submit.pWaitDstStageMask=&wait_stage;
    submit.commandBufferCount=1;submit.pCommandBuffers=&command;
    submit.signalSemaphoreCount=1;submit.pSignalSemaphores=&rendered[index];
    check(vkQueueSubmit(graphics_queue,1,&submit,frame_fence),"submit frame");
    auto present=structure<VkPresentInfoKHR>(VK_STRUCTURE_TYPE_PRESENT_INFO_KHR);
    present.waitSemaphoreCount=1;present.pWaitSemaphores=&rendered[index];
    present.swapchainCount=1;present.pSwapchains=&swapchain;present.pImageIndices=&index;
    const auto status=vkQueuePresentKHR(present_queue,&present);
    if(status==VK_ERROR_OUT_OF_DATE_KHR) {recreate=true;return FrameResult::Deferred;}
    if(status==VK_SUBOPTIMAL_KHR || acquisition==VK_SUBOPTIMAL_KHR) recreate=true;
    if(status!=VK_SUBOPTIMAL_KHR) check(status,"present frame");
    return FrameResult::Presented;
  }
};

Renderer::Renderer(const RendererConfig& config):impl_(std::make_unique<Impl>()) {impl_->init(config);}
Renderer::~Renderer()=default;
MeshHandle Renderer::upload_mesh(MeshData data) {return impl_->upload(data);}
TextureHandle Renderer::upload_texture(TextureData data) {return impl_->upload(data);}
void Renderer::release(MeshHandle handle) {
  auto& mesh=impl_->mesh_for(handle);
  check(vkDeviceWaitIdle(impl_->device),"wait before mesh release");
  impl_->destroy(mesh);
}
void Renderer::release(TextureHandle handle) {
  auto& texture=impl_->texture_for(handle);
  check(vkDeviceWaitIdle(impl_->device),"wait before texture release");
  impl_->destroy(texture);
}
FrameResult Renderer::render(const Frame& frame,std::uint32_t width,std::uint32_t height) {
  return impl_->render(frame,width,height);
}
const char* Renderer::device_name() const noexcept {return impl_->properties.deviceName;}
} // namespace parallax
