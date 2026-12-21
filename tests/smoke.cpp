#include "parallax/renderer.hpp"
#include "parallax/batch_layer.hpp"
#include "parallax/canvas.hpp"

#include <catch2/catch_test_macros.hpp>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>

namespace {
using parallax::Mat4;
std::array<float,4> transform(const Mat4& matrix,const std::array<float,4>& input) {
  std::array<float,4> result{};
  for(std::size_t row=0;row<4U;++row)
    for(std::size_t col=0;col<4U;++col)
      result[row]+=matrix.values[col*4U+row]*input[col];
  return result;
}
bool close(float a,float b) {return std::abs(a-b)<1.0e-5F;}
}

TEST_CASE("model transforms compose as column vectors") {
  const auto model=parallax::translation({2,3,4})*parallax::rotation_z(1.57079632679F)*parallax::scaling({2,1,1});
  const auto result=transform(model,{1,0,0,1});
  REQUIRE(close(result[0],2));
  REQUIRE(close(result[1],5));
  REQUIRE(close(result[2],4));
  REQUIRE(close(result[3],1));
}

TEST_CASE("both cameras use Vulkan zero-to-one depth and invert screen Y") {
  constexpr float near_plane=.25F,far_plane=20.0F;
  const auto perspective=parallax::perspective(1.0F,1.5F,near_plane,far_plane);
  const auto ortho=parallax::orthographic(3.0F,1.5F,near_plane,far_plane);
  for(const auto& projection:{perspective,ortho}) {
    const auto near_clip=transform(projection,{0,0,-near_plane,1});
    const auto far_clip=transform(projection,{0,0,-far_plane,1});
    REQUIRE(close(near_clip[2]/near_clip[3],0));
    REQUIRE(close(far_clip[2]/far_clip[3],1));
    const auto upper=transform(projection,{0,1,-2,1});
    REQUIRE(upper[1]/upper[3]<0.0F);
  }
  const auto ortho_near=transform(ortho,{1,0,-1,1});
  const auto ortho_far=transform(ortho,{1,0,-5,1});
  REQUIRE(close(ortho_near[0]/ortho_near[3],ortho_far[0]/ortho_far[3]));
  const auto perspective_near=transform(perspective,{1,0,-1,1});
  const auto perspective_far=transform(perspective,{1,0,-5,1});
  REQUIRE(perspective_near[0]/perspective_near[3]>perspective_far[0]/perspective_far[3]);
}

TEST_CASE("view matrix maps the eye to origin and target onto minus Z") {
  const auto view=parallax::look_at({2,3,6},{0,0,0},{0,1,0});
  const auto eye=transform(view,{2,3,6,1});
  const auto target=transform(view,{0,0,0,1});
  REQUIRE(close(eye[0],0));REQUIRE(close(eye[1],0));REQUIRE(close(eye[2],0));
  REQUIRE(close(target[0],0));REQUIRE(close(target[1],0));REQUIRE(target[2]<0.0F);
  REQUIRE_THROWS_AS(parallax::look_at({0,0,0},{0,0,0},{0,1,0}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::look_at({0,0,1},{0,0,0},{0,0,1}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::perspective(0,1,.1F,10),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::orthographic(1,1,10,1),std::invalid_argument);
}

TEST_CASE("mesh input rejects invalid indices, nonfinite attributes and zero normals") {
  std::array<parallax::Vertex,3> vertices{{
    {{0,0,0},{0,0,1},{0,0}},{{1,0,0},{0,0,1},{1,0}},{{0,1,0},{0,0,1},{0,1}}
  }};
  std::array<std::uint32_t,3> indices{0,1,2};
  REQUIRE_NOTHROW(parallax::validate_mesh({vertices,indices}));
  indices[2]=3;
  REQUIRE_THROWS_AS(parallax::validate_mesh({vertices,indices}),std::invalid_argument);
  indices[2]=2;
  vertices[0].position[0]=std::numeric_limits<float>::infinity();
  REQUIRE_THROWS_AS(parallax::validate_mesh({vertices,indices}),std::invalid_argument);
  vertices[0].position[0]=0;
  vertices[0].normal={0,0,0};
  REQUIRE_THROWS_AS(parallax::validate_mesh({vertices,indices}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::validate_mesh({{}, {}}),std::invalid_argument);
}

TEST_CASE("texture byte count and dimensions are checked") {
  const std::array<std::uint8_t,16> rgba{};
  REQUIRE_NOTHROW(parallax::validate_texture({2,2,rgba}));
  REQUIRE_THROWS_AS(parallax::validate_texture({1,2,rgba}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::validate_texture({0,2,rgba}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::validate_texture({std::numeric_limits<std::uint32_t>::max(),
    std::numeric_limits<std::uint32_t>::max(),rgba}),std::invalid_argument);
}

TEST_CASE("renderer rejects absent host Vulkan handles before allocating resources") {
  REQUIRE_THROWS_AS(parallax::Renderer({}),std::invalid_argument);
}

TEST_CASE("batch layers reject invalid capacity without a device") {
  REQUIRE_THROWS_AS(parallax::BatchLayer({}, {}, 0),std::invalid_argument);
  REQUIRE_NOTHROW(parallax::BatchLayer({}, {}, 12));
}

TEST_CASE("Material maps are deterministic, bounded and accept optional authored channels") {
  const std::array<std::uint8_t,8> rgba{10,20,30,0,220,200,180,0};
  const parallax::TextureData base{2,1,rgba};
  const auto maps=parallax::derive_material_maps(base,.4F,.8F,.6F);
  const auto again=parallax::derive_material_maps(base,.4F,.8F,.6F);
  REQUIRE(maps.surface==again.surface);
  REQUIRE(maps.normal==again.normal);
  REQUIRE(maps.normal.size()==rgba.size());
  REQUIRE(maps.normal[0]<128U);
  REQUIRE(maps.normal[2]>128U);
  REQUIRE_NOTHROW(parallax::validate_material({base,{2,1,maps.surface},{2,1,maps.normal}}));
  REQUIRE_THROWS_AS(parallax::validate_material({base,{1,1,{}},{}}),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::derive_material_maps(base,-1,.8F,.2F),std::invalid_argument);
}
TEST_CASE("Lighting validates the bounded per-frame point light budget") {
  parallax::SceneLighting lighting;
  REQUIRE_NOTHROW(parallax::validate_lighting(lighting));
  std::array<parallax::PointLight,parallax::max_point_lights+1U> points{};
  lighting.points=points;
  REQUIRE_THROWS_AS(parallax::validate_lighting(lighting),std::invalid_argument);
  lighting.points=std::span{points}.first(1);
  REQUIRE_NOTHROW(parallax::validate_lighting(lighting));
  points[0].radius=0;
  REQUIRE_THROWS_AS(parallax::validate_lighting(lighting),std::invalid_argument);
}

TEST_CASE("stream mesh updates validate capacities and allow clearing") {
  std::array<parallax::Vertex,3> vertices{{{{0,0,0},{0,0,1},{0,0}},{{1,0,0},{0,0,1},{1,0}},{{0,1,0},{0,0,1},{0,1}}}};
  const std::array<std::uint32_t,3> indices{0,1,2};
  REQUIRE_NOTHROW(parallax::validate_stream_update({vertices,indices},3,3));
  REQUIRE_NOTHROW(parallax::validate_stream_update({},3,3));
  REQUIRE_THROWS_AS(parallax::validate_stream_update({vertices,indices},2,3),std::invalid_argument);
  REQUIRE_THROWS_AS(parallax::validate_stream_update({vertices,indices},3,2),std::invalid_argument);
  vertices[0].tint[0]=std::numeric_limits<float>::quiet_NaN();
  REQUIRE_THROWS_AS(parallax::validate_stream_update({vertices,indices},3,3),std::invalid_argument);
}
TEST_CASE("Canvas uses physical viewport coordinates and logical scaling") {
  parallax::Canvas canvas(100,100);
  canvas.color(255,0,0);
  canvas.scale(2);
  canvas.rect(0,0,25,25);
  REQUIRE(canvas.vertices().size()==6);
  REQUIRE(close(canvas.vertices()[0].x,-1));
  REQUIRE(close(canvas.vertices()[2].x,0));
  REQUIRE(close(canvas.vertices()[2].y,0));
  canvas.text(0,0,"A");
  REQUIRE(canvas.vertices().size()>6);
}
