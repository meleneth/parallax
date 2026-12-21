#include "backend.hpp"

namespace parallax {

struct Renderer::Impl {
  detail::Device gpu;
  detail::Resources resources{gpu};
  detail::LightingBuffer lighting{gpu};
  detail::MeshPipeline pipeline{gpu};
  detail::HdrTarget hdr{gpu};
  detail::Swapchain swapchain{gpu,pipeline,hdr};
  detail::FrameSubmission frame{gpu,resources,pipeline,swapchain,lighting};

  // Member destruction runs in reverse dependency order after the GPU is idle.
  // This is also used if a partially initialized constructor throws.
  ~Impl() {
    if(gpu.device) (void)vkDeviceWaitIdle(gpu.device);
  }
  void init(const RendererConfig& config) {
    gpu.init(config.instance,config.surface);
    resources.init();
    lighting.init();
    pipeline.init(resources.layout(),lighting.layout,config);
    hdr.init(config.postprocess);
    swapchain.init();
    frame.init();
  }
};

Renderer::Renderer(const RendererConfig& config):impl_(std::make_unique<Impl>()) {impl_->init(config);}
Renderer::~Renderer()=default;
MeshHandle Renderer::upload_mesh(MeshData data) {return impl_->resources.upload(data);}
MeshHandle Renderer::create_stream_mesh(std::uint32_t vertex_capacity,std::uint32_t index_capacity) {return impl_->resources.create_stream(vertex_capacity,index_capacity);}
TextureHandle Renderer::upload_texture(TextureData data) {return impl_->resources.upload(data);}
TextureHandle Renderer::upload_material(MaterialData data) {return impl_->resources.upload(data);}
void Renderer::release(MeshHandle handle) {impl_->resources.release(handle);}
void Renderer::release(TextureHandle handle) {impl_->resources.release(handle);}
FrameResult Renderer::render(const Frame& frame,std::uint32_t width,std::uint32_t height) {
  return impl_->frame.render(frame,width,height,{});
}
FrameResult Renderer::render(const Frame& frame,std::uint32_t width,std::uint32_t height,const FrameLayers& layers) {
  return impl_->frame.render(frame,width,height,layers);
}
void Renderer::wait_idle() {impl_->gpu.wait_idle("wait for renderer");}
const char* Renderer::device_name() const noexcept {return impl_->gpu.properties.deviceName;}

} // namespace parallax
