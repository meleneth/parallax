#include "parallax/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace parallax {
namespace {
std::uint8_t encode(float value) {
  return static_cast<std::uint8_t>(std::round(std::clamp(value,0.0F,1.0F)*255.0F));
}
void check_factor(float value) {
  if(!std::isfinite(value) || value<0.0F || value>1.0F)
    throw std::invalid_argument("material factors must be in [0,1]");
}
void optional_map(TextureData map) {
  if(map.width==0 && map.height==0 && map.rgba.empty()) return;
  validate_texture(map);
}
}
void validate_material(const MaterialData& material) {
  validate_texture(material.base);optional_map(material.surface);optional_map(material.normal);
}
MaterialMaps derive_material_maps(TextureData base,float roughness,float metallic,float relief) {
  validate_texture(base);check_factor(roughness);check_factor(metallic);check_factor(relief);
  MaterialMaps maps{std::vector<std::uint8_t>(base.rgba.size()),std::vector<std::uint8_t>(base.rgba.size())};
  const auto sample=[&](std::uint32_t x,std::uint32_t y) {
    const auto i=(static_cast<std::size_t>(y)*base.width+x)*4U;
    // Luminance proxy only. Emission is not interpreted as engraved geometry.
    return (.2126F*static_cast<float>(base.rgba[i])+.7152F*static_cast<float>(base.rgba[i+1U])+
      .0722F*static_cast<float>(base.rgba[i+2U]))/255.0F;
  };
  for(std::uint32_t y=0;y<base.height;++y) for(std::uint32_t x=0;x<base.width;++x) {
    const auto i=(static_cast<std::size_t>(y)*base.width+x)*4U;
    const float height=sample(x,y);
    const float emission=static_cast<float>(base.rgba[i+3U])/255.0F;
    const float dx=(sample(std::min(x+1U,base.width-1U),y)-sample(x==0U?0U:x-1U,y))*relief*2.0F*(1.0F-emission);
    const float dy=(sample(x,std::min(y+1U,base.height-1U))-sample(x,y==0U?0U:y-1U))*relief*2.0F*(1.0F-emission);
    const float length=std::sqrt(dx*dx+dy*dy+1.0F);
    maps.normal[i]=encode(.5F-.5F*dx/length);maps.normal[i+1U]=encode(.5F-.5F*dy/length);
    maps.normal[i+2U]=encode(.5F+.5F/length);maps.normal[i+3U]=255U;
    maps.surface[i]=encode(roughness+(0.5F-height)*.26F);
    maps.surface[i+1U]=encode(metallic*(1.0F-emission*.75F));
    maps.surface[i+2U]=encode(.65F+.35F*height);maps.surface[i+3U]=255U;
  }
  return maps;
}
} // namespace parallax
