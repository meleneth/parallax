#pragma once

// Private Vulkan backend; no SDL, simulation or game-specific dependencies.
// Each owner has one lifetime. Renderer::Impl composes them in dependency order.
#include "parallax/renderer.hpp"

#include <cstddef>
#include <functional>
#include <limits>
#include <vector>

namespace parallax::detail {

inline constexpr auto no_family=std::numeric_limits<std::uint32_t>::max();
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

// The only owner of the device, graphics/present queues and command pool.
// Resource allocation primitives do not know about materials or draw lists.
struct Device {
  Device()=default;
  ~Device();
  Device(const Device&)=delete;
  Device& operator=(const Device&)=delete;

  void init(VkInstance host_instance,VkSurfaceKHR host_surface);
  [[nodiscard]] Buffer make_buffer(VkDeviceSize bytes,VkBufferUsageFlags usage,VkMemoryPropertyFlags flags);
  [[nodiscard]] VkImageView make_view(VkImage image,VkFormat format,VkImageAspectFlags aspect);
  [[nodiscard]] Image make_image(VkExtent2D dimensions,VkFormat format,VkImageUsageFlags usage,VkImageAspectFlags aspect);
  void destroy(Buffer& buffer) noexcept;
  void destroy(Image& image) noexcept;
  void immediate(const std::function<void(VkCommandBuffer)>& record);
  void wait_idle(const char* operation) const;

  VkInstance instance{};
  VkSurfaceKHR surface{};
  VkPhysicalDevice physical{};
  VkPhysicalDeviceProperties properties{};
  VkDevice device{};
  std::uint32_t graphics_family{no_family},present_family{no_family};
  VkQueue graphics_queue{},present_queue{};
  VkCommandPool command_pool{};
private:
  void choose_device();
  [[nodiscard]] std::uint32_t memory_type(std::uint32_t allowed,VkMemoryPropertyFlags flags) const;
};

// Persistent mesh/texture ownership and staging uploads. These allocations
// survive resize and are independent of the swapchain.
struct Resources {
  explicit Resources(Device& owner):gpu(owner) {}
  ~Resources();
  Resources(const Resources&)=delete;
  Resources& operator=(const Resources&)=delete;
  void init();
  [[nodiscard]] MeshHandle upload(MeshData data);
  [[nodiscard]] TextureHandle upload(TextureData data);
  void release(MeshHandle handle);
  void release(TextureHandle handle);
  [[nodiscard]] Mesh& mesh_for(MeshHandle handle);
  [[nodiscard]] Texture& texture_for(TextureHandle handle);
  [[nodiscard]] VkDescriptorSetLayout layout() const noexcept {return texture_layout;}
private:
  Device& gpu;
  VkDescriptorSetLayout texture_layout{};
  VkDescriptorPool descriptors{};
  VkSampler sampler{};
  std::vector<Mesh> meshes;
  std::vector<Texture> textures;
  [[nodiscard]] Buffer stage(std::span<const std::byte> bytes);
  [[nodiscard]] Buffer upload_buffer(std::span<const std::byte> bytes,VkBufferUsageFlags usage,VkAccessFlags access);
  void destroy(Mesh& mesh) noexcept;
  void destroy(Texture& texture) noexcept;
};

// The persistent shader ABI and pipeline layout. A compatible graphics
// pipeline is built for each presentation render pass and owned by Swapchain.
struct MeshPipeline {
  explicit MeshPipeline(Device& owner):gpu(owner) {}
  ~MeshPipeline();
  MeshPipeline(const MeshPipeline&)=delete;
  MeshPipeline& operator=(const MeshPipeline&)=delete;
  void init(VkDescriptorSetLayout texture_layout,const RendererConfig& config);
  [[nodiscard]] VkPipeline build(VkRenderPass render_pass);
  [[nodiscard]] VkPipelineLayout layout() const noexcept {return pipeline_layout;}
private:
  Device& gpu;
  VkPipelineLayout pipeline_layout{};
  VkShaderModule vertex_shader{},fragment_shader{};
  [[nodiscard]] VkShaderModule create_shader(std::span<const std::uint32_t> words);
};

// Presentation owns only drawable-sized resources, and rebuilds them without
// touching persistent meshes, textures, descriptor layout or shader modules.
struct Swapchain {
  Swapchain(Device& owner,MeshPipeline& builder):gpu(owner),pipeline_builder(builder) {}
  ~Swapchain();
  Swapchain(const Swapchain&)=delete;
  Swapchain& operator=(const Swapchain&)=delete;
  void init();
  [[nodiscard]] bool rebuild(std::uint32_t width,std::uint32_t height);

  VkSwapchainKHR swapchain{};
  VkExtent2D extent{},requested{};
  VkRenderPass render_pass{};
  VkPipeline pipeline{};
  std::vector<VkFramebuffer> framebuffers;
  // Re-acquiring an image proves its previous presentation semaphore wait
  // completed. Do not use the frame fence as proof of present completion.
  std::vector<VkSemaphore> rendered;
  bool recreate{true};
private:
  Device& gpu;
  MeshPipeline& pipeline_builder;
  VkFormat color_format{VK_FORMAT_UNDEFINED},depth_format{VK_FORMAT_UNDEFINED};
  Image depth;
  std::vector<VkImageView> views;
  [[nodiscard]] VkFormat choose_depth() const;
  void destroy_swapchain() noexcept;
  void create_render_pass();
};

// Frame recording and synchronization, with no GPU allocation per draw.
struct FrameSubmission {
  FrameSubmission(Device& owner,Resources& store,MeshPipeline& builder,Swapchain& output)
    :gpu(owner),resources(store),pipeline_builder(builder),presenter(output) {}
  ~FrameSubmission();
  FrameSubmission(const FrameSubmission&)=delete;
  FrameSubmission& operator=(const FrameSubmission&)=delete;
  void init();
  [[nodiscard]] FrameResult render(const Frame& frame,std::uint32_t width,std::uint32_t height);
private:
  Device& gpu;
  Resources& resources;
  MeshPipeline& pipeline_builder;
  Swapchain& presenter;
  VkCommandBuffer command{};
  VkFence frame_fence{};
  VkSemaphore acquired{};
};

} // namespace parallax::detail
