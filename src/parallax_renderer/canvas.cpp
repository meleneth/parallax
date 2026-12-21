#include "parallax/canvas.hpp"
#include <cmath>
#include <stdexcept>

namespace parallax {
namespace {
using Glyph=std::array<unsigned,7>;
Glyph glyph(char c) {
  if(c>='a'&&c<='z') c=static_cast<char>(c-'a'+'A');
  switch(c) {
    case 'A':return {14,17,17,31,17,17,17};case 'B':return {30,17,17,30,17,17,30};
    case 'C':return {14,17,16,16,16,17,14};case 'D':return {30,17,17,17,17,17,30};
    case 'E':return {31,16,16,30,16,16,31};case 'F':return {31,16,16,30,16,16,16};
    case 'G':return {14,17,16,23,17,17,15};case 'H':return {17,17,17,31,17,17,17};
    case 'I':return {31,4,4,4,4,4,31};case 'J':return {7,2,2,2,18,18,12};
    case 'K':return {17,18,20,24,20,18,17};case 'L':return {16,16,16,16,16,16,31};
    case 'M':return {17,27,21,21,17,17,17};case 'N':return {17,25,21,19,17,17,17};
    case 'O':return {14,17,17,17,17,17,14};case 'P':return {30,17,17,30,16,16,16};
    case 'Q':return {14,17,17,17,21,18,13};case 'R':return {30,17,17,30,20,18,17};
    case 'S':return {15,16,16,14,1,1,30};case 'T':return {31,4,4,4,4,4,4};
    case 'U':return {17,17,17,17,17,17,14};case 'V':return {17,17,17,17,17,10,4};
    case 'W':return {17,17,17,21,21,27,17};case 'X':return {17,17,10,4,10,17,17};
    case 'Y':return {17,17,10,4,4,4,4};case 'Z':return {31,1,2,4,8,16,31};
    case '0':return {14,17,19,21,25,17,14};case '1':return {4,12,4,4,4,4,14};
    case '2':return {14,17,1,2,4,8,31};case '3':return {30,1,1,14,1,1,30};
    case '4':return {2,6,10,18,31,2,2};case '5':return {31,16,16,30,1,1,30};
    case '6':return {14,16,16,30,17,17,14};case '7':return {31,1,2,4,8,8,8};
    case '8':return {14,17,17,14,17,17,14};case '9':return {14,17,17,15,1,1,14};
    case '-':return {0,0,0,31,0,0,0};case '+':return {0,4,4,31,4,4,0};
    case '/':return {1,1,2,4,8,16,16};case '|':return {4,4,4,4,4,4,4};
    case '.':return {0,0,0,0,0,6,6};case ':':return {0,6,6,0,6,6,0};
    case '_':return {0,0,0,0,0,0,31};case ' ':return {};
    default:return {14,17,1,2,4,0,4};
  }
}
float linear(std::uint8_t byte) {
  const float value=static_cast<float>(byte)/255.0F;
  return value<=.04045F?value/12.92F:std::pow((value+.055F)/1.055F,2.4F);
}
}
Canvas::Canvas(float width,float height):width_(width),height_(height) {
  if(!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0)
    throw std::invalid_argument("invalid canvas dimensions");
}
void Canvas::color(std::uint8_t r,std::uint8_t g,std::uint8_t b,std::uint8_t a) {
  color_={linear(r),linear(g),linear(b),static_cast<float>(a)/255.0F};
}
void Canvas::scale(float value) {
  if(!std::isfinite(value)||value<=0) throw std::invalid_argument("invalid canvas scale");
  scale_=value;
}
void Canvas::quad(float x0,float y0,float x1,float y1,float x2,float y2,float x3,float y3) {
  const auto push=[&](float x,float y){vertices_.push_back({2.0F*x*scale_/width_-1.0F,2.0F*y*scale_/height_-1.0F,
    color_[0],color_[1],color_[2],color_[3]});};
  push(x0,y0);push(x1,y1);push(x2,y2);push(x0,y0);push(x2,y2);push(x3,y3);
}
void Canvas::rect(float x,float y,float width,float height) {
  if(width<=0||height<=0) return;
  quad(x,y,x+width,y,x+width,y+height,x,y+height);
}
void Canvas::line(float x0,float y0,float x1,float y1,float thickness) {
  const float dx=x1-x0,dy=y1-y0,length=std::hypot(dx,dy);
  if(length<=0||thickness<=0) return;
  const float nx=-dy*thickness*.5F/length,ny=dx*thickness*.5F/length;
  quad(x0+nx,y0+ny,x1+nx,y1+ny,x1-nx,y1-ny,x0-nx,y0-ny);
}
void Canvas::text(float x,float y,std::string_view value) {
  for(char c:value) {
    const auto rows=glyph(c);
    for(std::size_t row=0;row<rows.size();++row) for(unsigned col=0;col<5U;++col)
      if((rows[row]&(1U<<(4U-col)))!=0U) rect(x+1.0F+static_cast<float>(col),y+static_cast<float>(row),1,1);
    x+=8.0F;
  }
}
} // namespace parallax
