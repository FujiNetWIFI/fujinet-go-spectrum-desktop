if(NOT TARGET zx_session)
  return()
endif()
# The frontend contract against a private config tree, no FujiNet: defaults,
# paths and settings persistence, start / stop / restart, every model's first
# screen, the border, pause, the card's FujiNet / SpectraNet / No card round
# trip and its settings, the joystick interfaces, an external address, the
# system-action latch.
zx_session_test(session_test session_test.c)
add_test(NAME session COMMAND session_test)
set_tests_properties(session PROPERTIES TIMEOUT 600)
