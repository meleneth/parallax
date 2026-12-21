#pragma once
#include "parallax/renderer.hpp"
#include <array>
#include <cstddef>
#include <vector>

namespace parallax {
// Generic streamed XY + four shader parameters; color, trail and sprite
// materials can interpret the payload independently.
struct BatchVertex {float x,y,r,g,b,a;};
struct BatchPush {std::array<float,16> words{};bool overlay{};};
struct BatchRange {std::uint32_t first{},count{};};
struct BatchFrame {
  std::span<const BatchVertex> vertices;
  BatchRange background,foreground,trail,effect,glow,overlay;
  std::span<const BatchPush> pushes;
};
struct ShaderPair {std::vector<std::uint32_t> vertex,fragment;};
struct BatchShaders {ShaderPair color,trail,effect,glow,quad;};

// Renderer-thread extension. Provides streamed vertices, optional storage
// payload for custom material shaders, three additive batches, and procedural
// six-vertex quads with a 64-byte push constant. The host specifies shader
// programs and draw data, never Vulkan pipelines or commands.
// Must be destroyed before the parent Renderer, after Renderer::wait_idle().
class BatchLayer {
public:
  BatchLayer(BatchShaders shaders,std::vector<std::byte> material_data,std::size_t vertex_capacity);
  ~BatchLayer();
  BatchLayer(const BatchLayer&)=delete;
  BatchLayer& operator=(const BatchLayer&)=delete;
  void prepare(const LayerContext& context,const BatchFrame& frame);
  void background(VkCommandBuffer command) const;
  void foreground(VkCommandBuffer command) const;
  void overlay(VkCommandBuffer command) const;
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};
} // namespace parallax
