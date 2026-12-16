if(NOT TARGET zx_session)
  return()
endif()
# The Controllers window's layout for every model and joystick interface: the
# parts per model, targets, the hit test, no overlaps, the stick's gesture.
zx_session_test(controls_test controls_test.c)
add_test(NAME controls COMMAND controls_test)
