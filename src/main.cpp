#include "parallax/renderer.hpp"

#include <SDL3/SDL_error.h>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_init.h>
#include <SDL3/SDL_timer.h>
#include <SDL3/SDL_video.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using parallax::Vec3;
using parallax::Vertex;
using parallax::Mat4;

void sdl_check(bool success,const char* operation) {
  if(!success) throw std::runtime_error(std::string(operation)+": "+SDL_GetError());
}
struct Host {
  SDL_Window* window{};
  VkInstance instance{};
  VkSurfaceKHR surface{};
  bool initialized{};
  ~Host() {
    if(surface) SDL_Vulkan_DestroySurface(instance,surface,nullptr);
    if(instance) vkDestroyInstance(instance,nullptr);
    if(window) SDL_DestroyWindow(window);
    if(initialized) SDL_Quit();
  }
  void open() {
    sdl_check(SDL_Init(SDL_INIT_VIDEO),"initialize SDL");
    initialized=true;
    window=SDL_CreateWindow("Parallax | native mesh inspection",1280,800,
      SDL_WINDOW_VULKAN|SDL_WINDOW_RESIZABLE|SDL_WINDOW_HIGH_PIXEL_DENSITY);
    sdl_check(window!=nullptr,"create Vulkan window");
    Uint32 count{};
    const char* const* extensions=SDL_Vulkan_GetInstanceExtensions(&count);
    sdl_check(extensions!=nullptr,"get Vulkan instance extensions");
    VkApplicationInfo app{};
    app.sType=VK_STRUCTURE_TYPE_APPLICATION_INFO;app.pApplicationName="Parallax gallery";
    app.applicationVersion=VK_MAKE_VERSION(0,1,0);app.apiVersion=VK_API_VERSION_1_2;
    VkInstanceCreateInfo info{};
    info.sType=VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;info.pApplicationInfo=&app;
    info.enabledExtensionCount=count;info.ppEnabledExtensionNames=extensions;
    if(vkCreateInstance(&info,nullptr,&instance)!=VK_SUCCESS) throw std::runtime_error("cannot create Vulkan 1.2 instance");
    sdl_check(SDL_Vulkan_CreateSurface(window,instance,nullptr,&surface),"create Vulkan surface");
  }
};
std::vector<std::uint32_t> load_spirv(const std::filesystem::path& file) {
  std::ifstream stream(file,std::ios::binary|std::ios::ate);
  if(!stream) throw std::runtime_error("cannot open shader "+file.string());
  const auto bytes=stream.tellg();
  if(bytes<=0 || bytes%4!=0) throw std::runtime_error("invalid SPIR-V size "+file.string());
  const auto count=static_cast<std::size_t>(bytes)/sizeof(std::uint32_t);
  std::vector<std::uint32_t> words(count);
  stream.seekg(0);
  if(!stream.read(reinterpret_cast<char*>(words.data()),static_cast<std::streamsize>(bytes)))
    throw std::runtime_error("cannot read shader "+file.string());
  return words;
}
struct Cube {
  std::vector<Vertex> vertices;
  std::vector<std::uint32_t> indices;
  void face(Vec3 normal,const std::array<Vec3,4>& positions) {
    constexpr std::array<std::array<float,2>,4> uv{{{0,0},{1,0},{1,1},{0,1}}};
    const auto base=static_cast<std::uint32_t>(vertices.size());
    for(std::size_t i=0;i<positions.size();++i) {
      const auto& p=positions[i];
      vertices.push_back({{p.x,p.y,p.z},{normal.x,normal.y,normal.z},uv[i]});
    }
    for(const auto index:{0U,1U,2U,0U,2U,3U}) indices.push_back(base+index);
  }
  Cube() {
    face({0,0,1},{{{-1,-1,1},{1,-1,1},{1,1,1},{-1,1,1}}});
    face({0,0,-1},{{{1,-1,-1},{-1,-1,-1},{-1,1,-1},{1,1,-1}}});
    face({1,0,0},{{{1,-1,1},{1,-1,-1},{1,1,-1},{1,1,1}}});
    face({-1,0,0},{{{-1,-1,-1},{-1,-1,1},{-1,1,1},{-1,1,-1}}});
    face({0,1,0},{{{-1,1,1},{1,1,1},{1,1,-1},{-1,1,-1}}});
    face({0,-1,0},{{{-1,-1,-1},{1,-1,-1},{1,-1,1},{-1,-1,1}}});
  }
};
constexpr std::uint32_t texture_side=128U;
std::vector<std::uint8_t> panels(std::array<std::uint8_t,3> base,std::array<std::uint8_t,3> accent) {
  std::vector<std::uint8_t> pixels(static_cast<std::size_t>(texture_side)*texture_side*4U);
  for(std::uint32_t y=0;y<texture_side;++y) {
    for(std::uint32_t x=0;x<texture_side;++x) {
      const auto offset=(static_cast<std::size_t>(y)*texture_side+x)*4U;
      const bool border=x<3U || y<3U || x>=texture_side-3U || y>=texture_side-3U;
      const bool rail=x==15U || x==16U || x==111U || x==112U;
      const bool marking=y>=15U && y<28U && x>=22U && x<106U && ((x+y)/8U)%2U==0U;
      const bool bolt=(x%32U>=4U && x%32U<=6U) && (y%32U>=4U && y%32U<=6U);
      const bool checker=((x/32U+y/32U)%2U)==0U;
      for(std::size_t channel=0;channel<3U;++channel) {
        const auto color=border?20U:rail||marking?static_cast<unsigned>(accent[channel]):
          bolt?205U:static_cast<unsigned>(base[channel])*(checker?100U:78U)/100U;
        pixels[offset+channel]=static_cast<std::uint8_t>(color);
      }
      pixels[offset+3U]=rail?180U:0U;
    }
  }
  return pixels;
}

struct Options {
  bool frozen{},perspective{},reverse{},hdr{};
  unsigned frames{};
};
Options options(int argc,char** argv) {
  Options settings{};
  for(int i=1;i<argc;++i) {
    const std::string_view arg=argv[i];
    if(arg=="--inspect") settings.frozen=true;
    else if(arg=="--perspective") settings.perspective=true;
    else if(arg=="--reverse") settings.reverse=true;
    else if(arg=="--hdr") settings.hdr=true;
    else if(arg=="--frames" && i+1<argc) {
      const std::string_view value=argv[++i];
      const auto result=std::from_chars(value.data(),value.data()+value.size(),settings.frames);
      if(result.ec!=std::errc{} || result.ptr!=value.data()+value.size() || settings.frames==0U)
        throw std::invalid_argument("--frames requires a positive integer");
    } else throw std::invalid_argument("usage: parallax [--inspect] [--perspective] [--reverse] [--hdr] [--frames N]");
  }
  return settings;
}
void title(SDL_Window* window,const Options& settings,const char* device) {
  std::string label="Parallax | ";
  label+=settings.perspective?"Perspective":"Orthographic";
  label+=settings.frozen?" | frozen":" | running";
  label+=settings.reverse?" | reverse order":" | forward order";
  label+=settings.hdr?" | HDR":" | direct";
  label+=" | P camera, Space freeze, R reorder, Esc quit | ";
  label+=device;
  (void)SDL_SetWindowTitle(window,label.c_str());
}

int gallery(Options settings) {
  Host host;
  host.open();
  const auto shader_folder=std::filesystem::path(PARALLAX_SHADER_DIRECTORY);
  const auto vertex_shader=load_spirv(shader_folder/"mesh.vert.spv");
  const auto fragment_shader=load_spirv(shader_folder/(settings.hdr?"mesh_hdr.frag.spv":"mesh.frag.spv"));
  const auto composite_vert=settings.hdr?load_spirv(shader_folder/"composite.vert.spv"):std::vector<std::uint32_t>{};
  const auto composite_frag=settings.hdr?load_spirv(shader_folder/"composite.frag.spv"):std::vector<std::uint32_t>{};
  const auto bloom_frag=settings.hdr?load_spirv(shader_folder/"bloom.frag.spv"):std::vector<std::uint32_t>{};
  parallax::Renderer renderer({host.instance,host.surface,vertex_shader,fragment_shader,
    {composite_vert,composite_frag,bloom_frag}});
  const Cube cube;
  const auto mesh=renderer.upload_mesh({cube.vertices,cube.indices});
  const auto blue_pixels=panels({65,112,163},{33,222,244});
  const auto orange_pixels=panels({178,80,35},{254,204,66});
  const auto steel_pixels=panels({108,122,144},{190,236,250});
  const auto material=[&](const std::vector<std::uint8_t>& pixels,float roughness,float metal) {
    const parallax::TextureData base{texture_side,texture_side,pixels};
    const auto maps=parallax::derive_material_maps(base,roughness,metal,.5F);
    return renderer.upload_material({base,{texture_side,texture_side,maps.surface},{texture_side,texture_side,maps.normal}});
  };
  const auto blue=material(blue_pixels,.32F,.65F);
  const auto orange=material(orange_pixels,.64F,.15F);
  const auto steel=material(steel_pixels,.23F,.94F);
  std::cout<<"Parallax GPU: "<<renderer.device_name()<<"\n";
  title(host.window,settings,renderer.device_name());
  bool running=true;
  unsigned presented=0U;
  float time=.85F;
  auto previous=std::chrono::steady_clock::now();
  while(running) {
    SDL_Event event{};
    bool changed=false;
    while(SDL_PollEvent(&event)) {
      if(event.type==SDL_EVENT_QUIT || event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED) running=false;
      if(event.type==SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        switch(event.key.key) {
          case SDLK_ESCAPE: running=false;break;
          case SDLK_P: settings.perspective=!settings.perspective;changed=true;break;
          case SDLK_SPACE: settings.frozen=!settings.frozen;changed=true;break;
          case SDLK_R: settings.reverse=!settings.reverse;changed=true;break;
          default: break;
        }
      }
    }
    if(!running) break;
    if(changed) title(host.window,settings,renderer.device_name());
    const auto now=std::chrono::steady_clock::now();
    const float delta=std::chrono::duration<float>(now-previous).count();
    previous=now;
    if(!settings.frozen) time+=std::min(delta,.1F);
    int width{},height{};
    sdl_check(SDL_GetWindowSizeInPixels(host.window,&width,&height),"query window size");
    if(width<=0 || height<=0) {SDL_Delay(20);continue;}
    const float aspect=static_cast<float>(width)/static_cast<float>(height);
    const auto view=parallax::look_at({4.3F,3.1F,7.5F},{0,0,0},{0,1,0});
    const Mat4 projection=settings.perspective?parallax::perspective(.85F,aspect,.1F,50.0F):
      parallax::orthographic(6.8F,aspect,.1F,50.0F);
    // Intersecting independently rotating meshes, submitted without sorting.
    // Reverse the submission with R to demonstrate per-pixel occlusion.
    const auto body=parallax::rotation_y(time*.52F)*parallax::rotation_x(-.22F);
    std::array<parallax::Draw,6> draws{{
      {mesh,steel,body*parallax::scaling({1.25F,.62F,.80F})},
      {mesh,blue,body*parallax::rotation_z(time*.75F)*parallax::scaling({2.35F,.19F,.34F})},
      {mesh,orange,body*parallax::rotation_z(-time*.63F+1.3F)*parallax::scaling({.24F,1.95F,.42F})},
      {mesh,blue,body*parallax::translation({0,0,.94F})*parallax::rotation_y(time*.43F)*parallax::scaling({.67F,.67F,.23F})},
      {mesh,orange,body*parallax::translation({-1.47F,0,-.23F})*parallax::scaling({.35F,.45F,.67F})},
      {mesh,steel,body*parallax::translation({1.47F,0,-.23F})*parallax::scaling({.35F,.45F,.67F})}
    }};
    if(settings.reverse) std::ranges::reverse(draws);
    const std::array lights{parallax::PointLight{{std::cos(time)*2.8F,1.1F,std::sin(time)*2.8F+2.0F},{.10F,.55F,1.0F},10.0F,6.0F}};
    parallax::SceneLighting lighting;
    lighting.eye={4.3F,3.1F,7.5F};lighting.view_direction=lighting.eye;
    lighting.orthographic=!settings.perspective;lighting.points=lights;
    const parallax::Frame frame{{view,projection},draws,{.025F,.035F,.065F,1.0F},lighting};
    const auto result=renderer.render(frame,static_cast<std::uint32_t>(width),static_cast<std::uint32_t>(height));
    if(result==parallax::FrameResult::Presented) {
      if(settings.frames!=0U && ++presented>=settings.frames) running=false;
    } else SDL_Delay(10);
  }
  renderer.release(steel);renderer.release(orange);renderer.release(blue);renderer.release(mesh);
  return 0;
}
} // namespace

int main(int argc,char** argv) {
  try {return gallery(options(argc,argv));}
  catch(const std::exception& error) {std::cerr<<"Parallax: "<<error.what()<<'\n';return 1;}
}
