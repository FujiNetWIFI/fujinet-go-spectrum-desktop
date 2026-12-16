# zx_session_test(): a test linked against the session layer. session.test.cmake
# defines the same function; this copy sorts first so the fragments that sort
# before "session" can use it. Skipped with no SDL3 (no zx_session target).
if(NOT TARGET zx_session)
  return()
endif()

function(zx_session_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE zx_session)
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/core/src"
    "${CMAKE_SOURCE_DIR}/core/debugger")
  target_compile_definitions(${name} PRIVATE _GNU_SOURCE _DEFAULT_SOURCE
    ZX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  set_target_properties(${name} PROPERTIES C_STANDARD 11)
  if(WIN32)
    target_link_options(${name} PRIVATE -static)
  endif()
endfunction()
