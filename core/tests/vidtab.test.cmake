if(NOT ZX_DEBUGGER_SOURCES)
  return()
endif()
# The Video tab's controller (core/debugger/vidtab.c, zxvidtab.h) and the
# engine's video views under it: a stopped 48K with a screen written through
# the engine's own memory, and with no machine. Needs the debugger.
zx_test(vidtab_test vidtab_test.c)
target_include_directories(vidtab_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME vidtab COMMAND vidtab_test)
set_tests_properties(vidtab PROPERTIES TIMEOUT 180)
