# The host alone: FUSE prepared on its own thread with the built-in ROMs, each
# machine boots to its copyright line, model changes and power cycles re-power
# the one engine, the card attaches and pages its ROM in (no FujiNet needed).
zx_test(host_test host_test.c)
target_include_directories(host_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME host COMMAND host_test)
set_tests_properties(host PROPERTIES TIMEOUT 180)
