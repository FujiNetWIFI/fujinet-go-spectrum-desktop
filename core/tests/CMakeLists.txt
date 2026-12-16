# core tests (see each file's header). Network and ROM-dependent tests exit
# 77, which ctest reports as skipped.

function(zx_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE zx_core)
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/core/debugger")
  target_compile_definitions(${name} PRIVATE _GNU_SOURCE _DEFAULT_SOURCE
    ZX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  set_target_properties(${name} PROPERTIES C_STANDARD 11)
  if(WIN32)
    target_link_options(${name} PRIVATE -static)
  endif()
endfunction()

# Module tests live in <name>.test.cmake fragments, each registering its own
# tests with zx_test() / add_test(); they are picked up here so a module can
# land with its tests without touching this file.
file(GLOB _zx_test_fragments "${CMAKE_CURRENT_SOURCE_DIR}/*.test.cmake")
list(SORT _zx_test_fragments)
if(ZX_CORE_ONLY OR NOT ZX_DEBUGGER_SOURCES)
  list(FILTER _zx_test_fragments EXCLUDE REGEX "(debugger|vidtab)\\.test\\.cmake$")
endif()
foreach(_frag IN LISTS _zx_test_fragments)
  include("${_frag}")
endforeach()
