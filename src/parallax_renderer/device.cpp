#include "backend.hpp"
#include "vulkan_util.hpp"

#include <algorithm>
#include <array>
#include <cstring>

namespace parallax::detail {
Device::~Device() {
  if(!device) return;
  if(command_pool) vkDestroyCommandPool(device,command_pool,nullptr);
  vkDestroyDevice(device,nullptr);
}

void Device::init(VkInstance host_instance,VkSurfaceKHR host_surface) {
  if(!host_instance || !host_surface) throw std::invalid_argument("Vulkan instance and surface required");
  instance=host_instance;surface=host_surface;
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
}

void Device::choose_device() {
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

std::uint32_t Device::memory_type(std::uint32_t allowed,VkMemoryPropertyFlags flags) const {
  VkPhysicalDeviceMemoryProperties memory{};
  vkGetPhysicalDeviceMemoryProperties(physical,&memory);
  for(std::uint32_t i=0;i<memory.memoryTypeCount;++i)
    if((allowed&(1U<<i))!=0U && (memory.memoryTypes[i].propertyFlags&flags)==flags) return i;
  throw std::runtime_error("required Vulkan memory type unavailable");
}

Buffer Device::make_buffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkMemoryPropertyFlags flags) {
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

VkImageView Device::make_view(VkImage image,VkFormat format,VkImageAspectFlags aspect) {
  auto info=structure<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO);
  info.image=image;info.viewType=VK_IMAGE_VIEW_TYPE_2D;info.format=format;
  info.subresourceRange={aspect,0,1,0,1};
  VkImageView view{};
  check(vkCreateImageView(device,&info,nullptr,&view),"create image view");
  return view;
}

Image Device::make_image(VkExtent2D dimensions,VkFormat format,VkImageUsageFlags usage,VkImageAspectFlags aspect) {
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

void Device::destroy(Buffer& buffer) noexcept {
  if(buffer.handle) vkDestroyBuffer(device,buffer.handle,nullptr);
  if(buffer.memory) vkFreeMemory(device,buffer.memory,nullptr);
  buffer={};
}
void Device::destroy(Image& image) noexcept {
  if(image.view) vkDestroyImageView(device,image.view,nullptr);
  if(image.handle) vkDestroyImage(device,image.handle,nullptr);
  if(image.memory) vkFreeMemory(device,image.memory,nullptr);
  image={};
}

void Device::immediate(const std::function<void(VkCommandBuffer)>& record) {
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

void Device::wait_idle(const char* operation) const {
  check(vkDeviceWaitIdle(device),operation);
}
} // namespace parallax::detail
