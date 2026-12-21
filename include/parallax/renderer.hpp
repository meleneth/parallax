#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstdint>
#include <cstddef>
#include <memory>
#include <functional>
#include <span>
#include <vector>

namespace parallax {

struct Vec3 { float x{}, y{}, z{}; };
struct Mat4 {
  // Column-major, right-handed, column vectors. Matches GLSL mat4.
  std::array<float,16> values{};
  [[nodiscard]] static Mat4 identity() noexcept;
};
[[nodiscard]] Mat4 operator*(const Mat4& a,const Mat4& b) noexcept;
[[nodiscard]] Mat4 translation(Vec3 value) noexcept;
[[nodiscard]] Mat4 scaling(Vec3 value) noexcept;
[[nodiscard]] Mat4 rotation_x(float radians) noexcept;
[[nodiscard]] Mat4 rotation_y(float radians) noexcept;
[[nodiscard]] Mat4 rotation_z(float radians) noexcept;
[[nodiscard]] Mat4 look_at(Vec3 eye,Vec3 target,Vec3 up);
[[nodiscard]] Mat4 perspective(float vertical_fov,float aspect,float near_plane,float far_plane);
[[nodiscard]] Mat4 orthographic(float vertical_size,float aspect,float near_plane,float far_plane);

struct Camera {
  Mat4 view{Mat4::identity()};
  Mat4 projection{Mat4::identity()};
  [[nodiscard]] Mat4 view_projection() const noexcept { return projection*view; }
};

struct Vertex {
  std::array<float,3> position;
  std::array<float,3> normal;
  std::array<float,2> uv;
  // Linear RGB tint; alpha scales material emission (not transparency).
  std::array<float,4> tint{1,1,1,1};
};
struct MeshData {
  std::span<const Vertex> vertices;
  std::span<const std::uint32_t> indices;
};
struct TextureData {
  std::uint32_t width{},height{};
  // Tightly packed, top-left origin, sRGB RGBA8.
  std::span<const std::uint8_t> rgba;
};
// Base RGB is sRGB; alpha is emissive intensity for opaque HDR materials.
// Surface RGB is linear roughness, metallic, ambient occlusion. Normal RGB
// is linear tangent-space XYZ encoded in [0,255]. Empty maps use defaults.
struct MaterialData {
  TextureData base;
  TextureData surface{};
  TextureData normal{};
};
struct MaterialMaps {std::vector<std::uint8_t> surface,normal;};
void validate_material(const MaterialData& material);
// Explicit opt-in fallback for legacy color-only assets, not authored normals.
[[nodiscard]] MaterialMaps derive_material_maps(TextureData base,float roughness,float metallic,float relief);
void validate_mesh(MeshData mesh);
void validate_texture(TextureData texture);

struct MeshHandle { std::uint32_t value{}; };
struct TextureHandle { std::uint32_t value{}; };
struct Draw {
  MeshHandle mesh;
  TextureHandle texture;
  Mat4 transform{Mat4::identity()};
};
inline constexpr std::size_t max_point_lights=16;
struct PointLight {
  Vec3 position{};
  Vec3 color{1,1,1}; // linear RGB
  float intensity{1}, radius{1};
};
struct SceneLighting {
  Vec3 key_direction{-.48F,.68F,.55F};
  Vec3 key_color{1.0F,.91F,.80F};
  float key_intensity{3.0F};
  Vec3 ambient_color{.25F,.32F,.45F};
  float ambient_intensity{.7F};
  Vec3 eye{0,0,10};
  Vec3 view_direction{0,0,1}; // surface-to-camera, for orthographic views
  bool orthographic{true};
  std::span<const PointLight> points{};
};
void validate_lighting(const SceneLighting& lighting);
struct StreamUpdate {MeshHandle mesh;MeshData data;};
void validate_stream_update(MeshData data,std::size_t vertex_capacity,std::size_t index_capacity);
struct Frame {
  Camera camera;
  std::span<const Draw> draws;
  std::array<float,4> clear{.025F,.035F,.065F,1.0F};
  SceneLighting lighting{};
  std::span<const StreamUpdate> updates{};
};
enum class FrameResult { Presented, Deferred };

struct PostprocessShaders {
  std::span<const std::uint32_t> vertex, composite, bloom;
};
// Extension callbacks are synchronous, on the renderer thread. They may
// create game-specific pipelines and buffers, but never submit or end passes.
// Prepare runs with the previous frame finished, before acquisition.
struct LayerContext {
  VkPhysicalDevice physical{};
  VkDevice device{};
  VkRenderPass scene_pass{}, overlay_pass{};
  VkExtent2D extent{};
  std::uint64_t generation{};
};
struct FrameLayers {
  std::function<void(const LayerContext&)> prepare;
  std::function<void(VkCommandBuffer)> background, foreground, overlay;
};

struct RendererConfig {
  // Borrowed: both must outlive the Renderer. Parallax owns its VkDevice.
  VkInstance instance{};
  VkSurfaceKHR surface{};
  std::span<const std::uint32_t> vertex_shader;
  std::span<const std::uint32_t> fragment_shader;
  PostprocessShaders postprocess{}; // Empty: direct presentation; complete: HDR and bloom.
};

// One frame in flight. Only the owning thread can call this object. Meshes
// and textures are copied into persistent device-local allocations; upload
// and release are synchronous. Handles remain valid until explicitly released.
// Draws and camera matrices are borrowed only for the duration of render().
class Renderer {
public:
  explicit Renderer(const RendererConfig& config);
  ~Renderer();
  Renderer(const Renderer&)=delete;
  Renderer& operator=(const Renderer&)=delete;
  Renderer(Renderer&&)=delete;
  Renderer& operator=(Renderer&&)=delete;

  [[nodiscard]] MeshHandle upload_mesh(MeshData mesh);
  // Allocates a persistent host-visible mesh. Frame updates are copied only
  // after the prior frame fence, before acquire/record; no per-frame GPU allocation.
  [[nodiscard]] MeshHandle create_stream_mesh(std::uint32_t vertex_capacity,std::uint32_t index_capacity);
  [[nodiscard]] TextureHandle upload_texture(TextureData texture);
  [[nodiscard]] TextureHandle upload_material(MaterialData material);
  void release(MeshHandle mesh);
  void release(TextureHandle texture);
  // Pixel dimensions from the host. Zero dimensions defer presentation.
  [[nodiscard]] FrameResult render(const Frame& frame,std::uint32_t width,std::uint32_t height);
  [[nodiscard]] FrameResult render(const Frame& frame,std::uint32_t width,std::uint32_t height,const FrameLayers& layers);
  [[nodiscard]] const char* device_name() const noexcept;
  void wait_idle();
private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

} // namespace parallax
