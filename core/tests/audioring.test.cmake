# The audio ring (core/zx/audioring.h): rate control, the prime gate, the
# emergency trim. Header only; no SDL.
zx_test(audioring_test audioring_test.c)
target_include_directories(audioring_test PRIVATE "${CMAKE_SOURCE_DIR}/core/zx")
add_test(NAME audioring COMMAND audioring_test)
