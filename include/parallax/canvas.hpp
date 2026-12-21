#pragma once
#include "parallax/batch_layer.hpp"
#include <string_view>

namespace parallax {
// CPU-side reusable pixel-coordinate HUD and background geometry. Text is a
// small original 5x7 uppercase bitmap font, with eight logical pixels advance.
class Canvas {
public:
  Canvas(float width,float height);
  void color(std::uint8_t r,std::uint8_t g,std::uint8_t b,std::uint8_t a=255);
  void scale(float value);
  void rect(float x,float y,float width,float height);
  void line(float x0,float y0,float x1,float y1,float thickness=1.0F);
  void text(float x,float y,std::string_view value);
  [[nodiscard]] const std::vector<BatchVertex>& vertices() const noexcept {return vertices_;}
private:
  float width_,height_,scale_{1};
  std::array<float,4> color_{1,1,1,1};
  std::vector<BatchVertex> vertices_;
  void quad(float x0,float y0,float x1,float y1,float x2,float y2,float x3,float y3);
};
} // namespace parallax
