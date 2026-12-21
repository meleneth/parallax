include_guard(GLOBAL)
add_custom_target(lint
  COMMAND ruby "${CMAKE_CURRENT_LIST_DIR}/../tools/feral_source_tool.rb"
    lint "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}"
  USES_TERMINAL VERBATIM)
