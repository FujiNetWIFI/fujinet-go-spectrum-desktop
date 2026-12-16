if(NOT TARGET zx_session)
  return()
endif()
# The host keyboard on a running 48K with no card: NATURAL mode (symbols as
# SYMBOL SHIFT combos, Shift = CAPS SHIFT, arrows = CAPS 5-8, Backspace =
# CAPS 0), POSITIONAL through the bindings, the keypad joystick, paste, and
# release_all; plus the native key code tables.
zx_session_test(input_test input_test.c)
target_include_directories(input_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME input COMMAND input_test)
set_tests_properties(input PROPERTIES TIMEOUT 300)
