# The debugger engine's tests. They drive the host (core/zx/host.h) directly,
# with the built-in ROMs and a little program written into RAM through the
# engine, so they need neither a session nor SDL; they link zx_core only.

# The debugger contract (core/include/zxdebug.h) on a running 48K: attach
# stops it, registers and their edits, every step kind (over a CALL, out by
# RET), disassembly with labels, breakpoints of every class (exec, read,
# write with `old`, port in and out, a BASIC line) with conditions, stop
# reasons, run to, frame and scanline, the trace ring, the I/O and screen
# write logs, the cell readout, the video views and the Video tab, BASIC's
# listing, symbols, the memory map, search, the prompt, and detach.
zx_test(debug_test debug_test.c)
target_include_directories(debug_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME debug COMMAND debug_test)
set_tests_properties(debug PROPERTIES TIMEOUT 180)
