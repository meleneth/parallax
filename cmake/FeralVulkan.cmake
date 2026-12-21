include_guard(GLOBAL)
find_package(Vulkan 1.2 REQUIRED COMPONENTS glslangValidator)

function(feral_vulkan target)
  get_target_property(kind ${target} TYPE)
  if(kind STREQUAL "STATIC_LIBRARY" OR kind STREQUAL "SHARED_LIBRARY")
    target_link_libraries(${target} PUBLIC Vulkan::Vulkan)
  else()
    target_link_libraries(${target} PRIVATE Vulkan::Vulkan)
  endif()
endfunction()

# Explicit input, output and include dependencies. No shader compiler
# is invoked at runtime. Relative outputs live in the build tree.
function(feral_compile_shader target source output)
  get_filename_component(input "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
  get_filename_component(binary "${output}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_BINARY_DIR}")
  get_filename_component(directory "${binary}" DIRECTORY)
  add_custom_command(
    OUTPUT "${binary}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${directory}"
    COMMAND Vulkan::glslangValidator -V --target-env vulkan1.2 -o "${binary}" "${input}"
    DEPENDS "${input}" Vulkan::glslangValidator ${ARGN}
    VERBATIM)
  string(SHA256 shader_id "${binary}")
  add_custom_target(feral_shader_${shader_id} DEPENDS "${binary}")
  add_dependencies(${target} feral_shader_${shader_id})
endfunction()
