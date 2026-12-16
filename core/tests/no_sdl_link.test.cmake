# The core links and runs with no SDL and no session (zx_core alone).
zx_test(no_sdl_link_test no_sdl_link_test.c)
target_include_directories(no_sdl_link_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME no_sdl_link COMMAND no_sdl_link_test)
set_tests_properties(no_sdl_link PROPERTIES TIMEOUT 180)
