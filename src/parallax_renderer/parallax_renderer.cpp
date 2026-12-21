#include "backend.hpp"

namespace parallax {

struct Renderer::Impl {
  detail::Device gpu;
  detail::Resources resources{gpu};
  detail::MeshPipeline pipeline{gpu};
  detail::Swapchain swapchain{gpu,pipeline};
  detail::FrameSubmission frame{gpu,resources,pipeline,swapchain};

  // Member destruction runs in reverse dependency order after the GPU is idle.
  // This is also used if a partially initialized constructor throws.
  ~Impl() {
    if(gpu.device) (void)vkDeviceWaitIdle(gpu.device);
  }
  void init(const RendererConfig& config) {
    gpu.init(config.instance,config.surface);
    resources.init();
    pipeline.init(resources.layout(),config);
    swapchain.init();
    frame.init();
  }
};

Renderer::Renderer(const RendererConfig& config):impl_(std::make_unique<Impl>()) {impl_->init(config);}
Renderer::~Renderer()=default;
MeshHandle Renderer::upload_mesh(MeshData data) {return impl_->resources.upload(data);}
TextureHandle Renderer::upload_texture(TextureData data) {return impl_->resources.upload(data);}
void Renderer::release(MeshHandle handle) {impl_->resources.release(handle);}
void Renderer::release(TextureHandle handle) {impl_->resources.release(handle);}
FrameResult Renderer::render(const Frame& frame,std::uint32_t width,std::uint32_t height) {
  return impl_->frame.render(frame,width,height);
}
const char* Renderer::device_name() const noexcept {return impl_->gpu.properties.deviceName;}

} // namespace parallax
