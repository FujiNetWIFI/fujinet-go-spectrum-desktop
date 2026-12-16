# The remembered pad -> port table (core/src/pad_assign.c): pure, no SDL, no
# session. It is compiled into zx_core, so this links the core alone.
zx_test(pad_assign_test pad_assign_test.c)
target_include_directories(pad_assign_test PRIVATE "${CMAKE_SOURCE_DIR}/core/src")
add_test(NAME pad_assign COMMAND pad_assign_test)
