#include "parallax/renderer.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace parallax {
namespace {
Vec3 subtract(Vec3 a,Vec3 b) noexcept {return {a.x-b.x,a.y-b.y,a.z-b.z};}
float dot(Vec3 a,Vec3 b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z;}
Vec3 cross(Vec3 a,Vec3 b) noexcept {
  return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
}
Vec3 normalize(Vec3 value) {
  const float length=std::sqrt(dot(value,value));
  if(!std::isfinite(length) || length<=1.0e-6F) throw std::invalid_argument("degenerate camera basis");
  return {value.x/length,value.y/length,value.z/length};
}
void validate_projection(float vertical,float aspect,float near_plane,float far_plane) {
  if(!std::isfinite(vertical) || !std::isfinite(aspect) || !std::isfinite(near_plane) ||
     !std::isfinite(far_plane) || vertical<=0.0F || aspect<=0.0F || near_plane<=0.0F || far_plane<=near_plane)
    throw std::invalid_argument("invalid camera projection");
}
}
Mat4 Mat4::identity() noexcept {
  Mat4 result{};
  result.values[0]=result.values[5]=result.values[10]=result.values[15]=1.0F;
  return result;
}
Mat4 operator*(const Mat4& a,const Mat4& b) noexcept {
  Mat4 result{};
  for(std::size_t column=0;column<4U;++column)
    for(std::size_t row=0;row<4U;++row)
      for(std::size_t k=0;k<4U;++k)
        result.values[column*4U+row]+=a.values[k*4U+row]*b.values[column*4U+k];
  return result;
}
Mat4 translation(Vec3 value) noexcept {
  auto result=Mat4::identity();
  result.values[12]=value.x;result.values[13]=value.y;result.values[14]=value.z;
  return result;
}
Mat4 scaling(Vec3 value) noexcept {
  auto result=Mat4::identity();
  result.values[0]=value.x;result.values[5]=value.y;result.values[10]=value.z;
  return result;
}
Mat4 rotation_x(float radians) noexcept {
  auto result=Mat4::identity();
  const float c=std::cos(radians),s=std::sin(radians);
  result.values[5]=c;result.values[6]=s;result.values[9]=-s;result.values[10]=c;
  return result;
}
Mat4 rotation_y(float radians) noexcept {
  auto result=Mat4::identity();
  const float c=std::cos(radians),s=std::sin(radians);
  result.values[0]=c;result.values[2]=-s;result.values[8]=s;result.values[10]=c;
  return result;
}
Mat4 rotation_z(float radians) noexcept {
  auto result=Mat4::identity();
  const float c=std::cos(radians),s=std::sin(radians);
  result.values[0]=c;result.values[1]=s;result.values[4]=-s;result.values[5]=c;
  return result;
}
Mat4 look_at(Vec3 eye,Vec3 target,Vec3 up) {
  const Vec3 forward=normalize(subtract(target,eye));
  const Vec3 right=normalize(cross(forward,up));
  const Vec3 vertical=cross(right,forward);
  Mat4 result{};
  result.values={right.x,vertical.x,-forward.x,0.0F,
    right.y,vertical.y,-forward.y,0.0F,right.z,vertical.z,-forward.z,0.0F,
    -dot(right,eye),-dot(vertical,eye),dot(forward,eye),1.0F};
  return result;
}
Mat4 perspective(float vertical_fov,float aspect,float near_plane,float far_plane) {
  validate_projection(vertical_fov,aspect,near_plane,far_plane);
  if(vertical_fov>=3.14159265F) throw std::invalid_argument("FOV must be less than pi");
  const float inv=1.0F/std::tan(vertical_fov*.5F);
  Mat4 result{};
  result.values[0]=inv/aspect;
  result.values[5]=-inv;
  result.values[10]=far_plane/(near_plane-far_plane);
  result.values[11]=-1.0F;
  result.values[14]=far_plane*near_plane/(near_plane-far_plane);
  return result;
}
Mat4 orthographic(float vertical_size,float aspect,float near_plane,float far_plane) {
  validate_projection(vertical_size,aspect,near_plane,far_plane);
  auto result=Mat4::identity();
  result.values[0]=2.0F/(vertical_size*aspect);
  result.values[5]=-2.0F/vertical_size;
  result.values[10]=1.0F/(near_plane-far_plane);
  result.values[14]=near_plane/(near_plane-far_plane);
  return result;
}
void validate_mesh(MeshData mesh) {
  if(mesh.vertices.empty() || mesh.indices.empty() || mesh.indices.size()%3U!=0U ||
     mesh.indices.size()>std::numeric_limits<std::uint32_t>::max())
    throw std::invalid_argument("mesh requires indexed triangles");
  for(const auto index:mesh.indices)
    if(index>=mesh.vertices.size()) throw std::invalid_argument("mesh index out of range");
  const auto finite=[](float value){return std::isfinite(value);};
  for(const auto& vertex:mesh.vertices) {
    if(!std::ranges::all_of(vertex.position,finite) || !std::ranges::all_of(vertex.normal,finite) ||
       !std::ranges::all_of(vertex.uv,finite) || !std::ranges::all_of(vertex.tint,finite))
      throw std::invalid_argument("nonfinite mesh vertex");
    const auto& n=vertex.normal;
    if(n[0]*n[0]+n[1]*n[1]+n[2]*n[2]<1.0e-12F)
      throw std::invalid_argument("mesh requires nonzero vertex normals");
  }
}
void validate_stream_update(MeshData data,std::size_t vertex_capacity,std::size_t index_capacity) {
  if(data.vertices.size()>vertex_capacity || data.indices.size()>index_capacity)
    throw std::invalid_argument("stream mesh capacity exceeded");
  if(data.vertices.empty() && data.indices.empty()) return;
  validate_mesh(data);
}
void validate_texture(TextureData texture) {
  if(texture.width==0U || texture.height==0U ||
     static_cast<std::uint64_t>(texture.width)*texture.height>std::numeric_limits<std::size_t>::max()/4U ||
     texture.rgba.size()!=static_cast<std::size_t>(texture.width)*texture.height*4U)
    throw std::invalid_argument("texture requires tightly packed nonempty RGBA8 data");
}
} // namespace parallax
