include_guard(GLOBAL)
foreach(operation IN ITEMS format format-check)
  add_custom_target(${operation}
    COMMAND ruby "${CMAKE_CURRENT_LIST_DIR}/../tools/feral_source_tool.rb"
      "${operation}" "${CMAKE_SOURCE_DIR}" "${CMAKE_BINARY_DIR}"
    USES_TERMINAL VERBATIM)
endforeach()
