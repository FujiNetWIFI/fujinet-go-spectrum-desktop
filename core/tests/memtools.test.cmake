if(NOT ZX_DEBUGGER_SOURCES)
  return()
endif()
# The debugger's memory tools (core/include/zxmemtools.h) and the trace
# filter/text, with no machine: search parsing, the space-aware range parser,
# the watch list, breakpoint descriptions, region names.
zx_test(memtools_test memtools_test.c)
add_test(NAME memtools COMMAND memtools_test)
