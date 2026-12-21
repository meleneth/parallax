function(parallax_configure_renderer target)
  target_sources(${target} PRIVATE
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/device.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/resources.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/pipeline.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/swapchain.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/frame.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/hdr.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/batch.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/math.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/materials.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/lighting.cpp"
    "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../src/parallax_renderer/canvas.cpp")
  target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../include")
  target_compile_features(${target} PUBLIC cxx_std_20)
  add_library(parallax::renderer ALIAS ${target})
endfunction()
