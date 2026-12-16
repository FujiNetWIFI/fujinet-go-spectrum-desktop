if(NOT TARGET zx_session)
  return()
endif()

function(zx_session_test name)
  add_executable(${name} ${ARGN})
  target_link_libraries(${name} PRIVATE zx_session)
  target_include_directories(${name} PRIVATE "${CMAKE_SOURCE_DIR}/core/src"
    "${CMAKE_SOURCE_DIR}/core/debugger")
  target_compile_definitions(${name} PRIVATE _GNU_SOURCE _DEFAULT_SOURCE
    ZX_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  set_target_properties(${name} PROPERTIES C_STANDARD 11)
  if(WIN32)
    target_link_options(${name} PRIVATE -static)
  endif()
endfunction()

zx_session_test(zx_headless zx_headless.c)

# CONFIG from the card, against the in-process FujiNet (skips with no runtime)
add_test(NAME config_boot
         COMMAND zx_headless --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/config_boot.steps")
set_tests_properties(config_boot PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 120 RUN_SERIAL ON)

# The FujiNet | SpectraNet switch back and forth, quick switches included:
# each power cycles into the other firmware and the card ends on CONFIG with
# its link up (a switch once hung the UI thread on the card's worker).
add_test(NAME mode_switch
         COMMAND zx_headless --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/mode_switch.steps")
set_tests_properties(mode_switch PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 240 RUN_SERIAL ON)

# 48 BASIC with no card and no FujiNet: typing, the NATURAL keyboard's symbols
add_test(NAME basic_typing
         COMMAND zx_headless --fujinet-lib "" --set card_mode=2
                 --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/basic_typing.steps")
set_tests_properties(basic_typing PROPERTIES TIMEOUT 120)
