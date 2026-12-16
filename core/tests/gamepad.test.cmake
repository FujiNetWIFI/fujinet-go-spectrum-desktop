if(NOT TARGET zx_session)
  return()
endif()
# The gamepad layer's pure helpers (the stick's hysteresis, its directions as
# joystick contacts, pads to joysticks, the SDL button tables), and SDL's
# gamepad subsystem starting and stopping with no hardware.
zx_session_test(gamepad_test gamepad_test.c)
add_test(NAME gamepad COMMAND gamepad_test)
set_tests_properties(gamepad PROPERTIES TIMEOUT 120)
