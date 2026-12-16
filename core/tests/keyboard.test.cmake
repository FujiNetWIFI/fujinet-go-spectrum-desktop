if(NOT TARGET zx_session)
  return()
endif()
# The Keyboard window's four layouts: key counts, all 40 matrix keys, the
# two-key caps, the ENTER join, legends against tools/skins/legends.json, the
# hit test, inks, the style per model, a cap pressed on a running +2A.
zx_session_test(keyboard_test keyboard_test.c)
add_test(NAME keyboard COMMAND keyboard_test)
set_tests_properties(keyboard PROPERTIES TIMEOUT 120)

# core/src/keyboard_legends.c is generated: it must be what legends2c.py makes
# of the two JSON files now, so an edit to either cannot go unregenerated.
add_test(NAME keyboard_legends_fresh
  COMMAND "${CMAKE_COMMAND}"
    -DPY=${Python3_EXECUTABLE}
    -DSRC=${CMAKE_SOURCE_DIR}
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/keyboard_legends.check.c
    -P "${CMAKE_CURRENT_SOURCE_DIR}/keyboard_legends_fresh.cmake")
