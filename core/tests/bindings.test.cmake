if(NOT TARGET zx_session)
  return()
endif()
# The bindings: positional defaults, joystick 1, the pads' defaults, steal
# (keys, and buttons within a joystick's scope), persistence, the names.
zx_session_test(bindings_test bindings_test.c)
add_test(NAME bindings COMMAND bindings_test)
