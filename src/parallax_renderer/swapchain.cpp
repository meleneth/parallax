#include "backend.hpp"
#include "vulkan_util.hpp"

#include <algorithm>
#include <array>

namespace parallax::detail {
Swapchain::~Swapchain() {
  if(gpu.device) destroy_swapchain();
}
void Swapchain::init() {
  depth_format=choose_depth();
}
VkFormat Swapchain::choose_depth() const {
  for(const auto format:{VK_FORMAT_D32_SFLOAT,VK_FORMAT_D24_UNORM_S8_UINT,VK_FORMAT_D16_UNORM}) {
    VkFormatProperties props{};
    vkGetPhysicalDeviceFormatProperties(gpu.physical,format,&props);
    if((props.optimalTilingFeatures&VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)!=0U) return format;
  }
  throw std::runtime_error("no supported depth attachment format");
}

void Swapchain::destroy_swapchain() noexcept {
  for(const auto framebuffer:framebuffers) if(framebuffer) vkDestroyFramebuffer(gpu.device,framebuffer,nullptr);
  framebuffers.clear();
  gpu.destroy(depth);
  if(pipeline) vkDestroyPipeline(gpu.device,pipeline,nullptr);
  pipeline=VK_NULL_HANDLE;
  hdr.reset();
  if(render_pass) vkDestroyRenderPass(gpu.device,render_pass,nullptr);
  render_pass=VK_NULL_HANDLE;
  for(const auto view:views) if(view) vkDestroyImageView(gpu.device,view,nullptr);
  views.clear();
  for(const auto semaphore:rendered) if(semaphore) vkDestroySemaphore(gpu.device,semaphore,nullptr);
  rendered.clear();
  if(swapchain) vkDestroySwapchainKHR(gpu.device,swapchain,nullptr);
  swapchain=VK_NULL_HANDLE;
}

bool Swapchain::rebuild(std::uint32_t width,std::uint32_t height) {
  recreate=true;
  check(vkDeviceWaitIdle(gpu.device),"wait before swapchain recreation");
  destroy_swapchain();
  VkSurfaceCapabilitiesKHR caps{};
  check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(gpu.physical,gpu.surface,&caps),"query surface capabilities");
  if(caps.currentExtent.width!=std::numeric_limits<std::uint32_t>::max()) extent=caps.currentExtent;
  else extent={std::clamp(width,caps.minImageExtent.width,caps.maxImageExtent.width),
               std::clamp(height,caps.minImageExtent.height,caps.maxImageExtent.height)};
  if(extent.width==0U || extent.height==0U) return false;
  if((caps.supportedUsageFlags&VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)==0U)
    throw std::runtime_error("surface cannot be a color attachment");
  const auto formats=enumerate<VkSurfaceFormatKHR>([&](auto* count,auto* data){
    return vkGetPhysicalDeviceSurfaceFormatsKHR(gpu.physical,gpu.surface,count,data);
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
  const std::array families{gpu.graphics_family,gpu.present_family};
  auto info=structure<VkSwapchainCreateInfoKHR>(VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR);
  info.surface=gpu.surface;info.minImageCount=count;info.imageFormat=color_format;info.imageColorSpace=selected.colorSpace;
  info.imageExtent=extent;info.imageArrayLayers=1;info.imageUsage=VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
  info.imageSharingMode=gpu.graphics_family==gpu.present_family?VK_SHARING_MODE_EXCLUSIVE:VK_SHARING_MODE_CONCURRENT;
  if(gpu.graphics_family!=gpu.present_family) {info.queueFamilyIndexCount=2;info.pQueueFamilyIndices=families.data();}
  info.preTransform=caps.currentTransform;info.compositeAlpha=alpha;info.presentMode=VK_PRESENT_MODE_FIFO_KHR;info.clipped=VK_TRUE;
  check(vkCreateSwapchainKHR(gpu.device,&info,nullptr,&swapchain),"create swapchain");
  const auto images=enumerate<VkImage>([&](auto* n,auto* data){return vkGetSwapchainImagesKHR(gpu.device,swapchain,n,data);});
  views.resize(images.size());framebuffers.resize(images.size());rendered.resize(images.size());
  for(std::size_t i=0;i<images.size();++i) views[i]=gpu.make_view(images[i],color_format,VK_IMAGE_ASPECT_COLOR_BIT);
  if(!hdr.enabled()) depth=gpu.make_image(extent,depth_format,VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,VK_IMAGE_ASPECT_DEPTH_BIT);
  create_render_pass();
  if(hdr.enabled()) hdr.rebuild(extent,depth_format,render_pass);
  pipeline=pipeline_builder.build(scene_pass());
  auto sync=structure<VkSemaphoreCreateInfo>(VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO);
  for(std::size_t i=0;i<images.size();++i) {
    const std::array attachments{views[i],depth.view};
    auto fb=structure<VkFramebufferCreateInfo>(VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO);
    fb.renderPass=render_pass;fb.attachmentCount=hdr.enabled()?1U:2U;fb.pAttachments=attachments.data();
    fb.width=extent.width;fb.height=extent.height;fb.layers=1;
    check(vkCreateFramebuffer(gpu.device,&fb,nullptr,&framebuffers[i]),"create framebuffer");
    check(vkCreateSemaphore(gpu.device,&sync,nullptr,&rendered[i]),"create present semaphore");
  }
  requested={width,height};recreate=false;++generation;
  return true;
}

void Swapchain::create_render_pass() {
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
  subpass.pColorAttachments=&color_ref;subpass.pDepthStencilAttachment=hdr.enabled()?nullptr:&depth_ref;
  VkSubpassDependency dependency{};
  dependency.srcSubpass=VK_SUBPASS_EXTERNAL;dependency.dstSubpass=0;
  dependency.srcStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|
    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  dependency.dstStageMask=VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT|VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT|
    VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
  dependency.dstAccessMask=VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT|VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
  auto info=structure<VkRenderPassCreateInfo>(VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO);
  info.attachmentCount=hdr.enabled()?1U:2U;info.pAttachments=attachments.data();info.subpassCount=1;info.pSubpasses=&subpass;
  info.dependencyCount=1;info.pDependencies=&dependency;
  check(vkCreateRenderPass(gpu.device,&info,nullptr,&render_pass),"create render pass");
}
} // namespace parallax::detail
