# The Help covers the contexts, the settings, the models, the card, the
# prompt's commands and the shortcuts (core/tests/help_test.c). It needs the
# session (the Help is generated into it).
if(NOT TARGET zx_session)
  return()
endif()

add_executable(help_test help_test.c)
target_link_libraries(help_test PRIVATE zx_session)
target_include_directories(help_test PRIVATE "${CMAKE_SOURCE_DIR}/core/src")
target_compile_definitions(help_test PRIVATE _GNU_SOURCE _DEFAULT_SOURCE
  ZX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
set_target_properties(help_test PROPERTIES C_STANDARD 11)
if(WIN32)
  target_link_options(help_test PRIVATE -static)
endif()
add_test(NAME help COMMAND help_test)
