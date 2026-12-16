if(NOT ZX_DEBUGGER_SOURCES)
  return()
endif()
# The debugger's FujiNet trace (core/debugger/fujitrace.c): pure byte streams in.
zx_test(fujitrace_test fujitrace_test.c)
add_test(NAME fujitrace COMMAND fujitrace_test)
