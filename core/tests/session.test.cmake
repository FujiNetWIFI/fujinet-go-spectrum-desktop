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

# CONFIG boots slot 1. The card boots a cartridge itself; a tape or a
# snapshot it can't take, the desktop fetches over the card's FujiNet link and
# FUSE loads (core/zx/slotboot.c). The images are made at build time from the
# 48 ROM's font (tools/tests/mkboottest.py): *.rom stays out of git.
set(ZX_BOOT_IMAGES_DIR "${CMAKE_CURRENT_BINARY_DIR}/boot-images")
set(ZX_BOOT_IMAGES "${ZX_BOOT_IMAGES_DIR}/tapeboot.tap" "${ZX_BOOT_IMAGES_DIR}/snapboot.sna"
                   "${ZX_BOOT_IMAGES_DIR}/cartboot.rom" "${ZX_BOOT_IMAGES_DIR}/mounttape.rom"
                   "${ZX_BOOT_IMAGES_DIR}/mountcart.rom")
add_custom_command(
  OUTPUT ${ZX_BOOT_IMAGES}
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/tests/mkboottest.py"
          --rom "${FUSE_DIR}/roms/48.rom" --out "${ZX_BOOT_IMAGES_DIR}"
  DEPENDS "${CMAKE_SOURCE_DIR}/tools/tests/mkboottest.py" "${FUSE_DIR}/roms/48.rom"
  COMMENT "Slot 1 boot test images"
  VERBATIM)
add_custom_target(zx_boot_images ALL DEPENDS ${ZX_BOOT_IMAGES})

function(zx_config_boot_test kind image model machine)
  add_test(NAME config_${kind}_${model}
           COMMAND zx_headless --set machine=${machine}
                   --import "${ZX_BOOT_IMAGES_DIR}/${image}"
                   --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/config_${kind}.steps")
  set_tests_properties(config_${kind}_${model} PROPERTIES
                       SKIP_RETURN_CODE 77 TIMEOUT 180 RUN_SERIAL ON)
endfunction()
zx_config_boot_test(tape tapeboot.tap 48k 1)
zx_config_boot_test(tape tapeboot.tap 128k 3)
zx_config_boot_test(tape tapeboot.tap plus3 6)
zx_config_boot_test(snap snapboot.sna 48k 1)
zx_config_boot_test(cart cartboot.rom 48k 1)

# A cartridge in slot 1 points slot 1 at another image and mounts it, as the
# game lobby (fujinet-lobby's lobby.rom) mounts a game's client: a tape is the
# desktop's to load, a cartridge the card's (the mount just answers).
function(zx_cart_mount_test kind cart image)
  add_test(NAME cart_mount_${kind}
           COMMAND zx_headless --set machine=1
                   --import "${ZX_BOOT_IMAGES_DIR}/${cart}"
                   --import "${ZX_BOOT_IMAGES_DIR}/${image}"
                   --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/cart_mount_${kind}.steps")
  set_tests_properties(cart_mount_${kind} PROPERTIES
                       SKIP_RETURN_CODE 77 TIMEOUT 180 RUN_SERIAL ON)
endfunction()
zx_cart_mount_test(tape mounttape.rom tapeboot.tap)
zx_cart_mount_test(cart mountcart.rom cartboot.rom)

# The card's BASIC % statements (its ROM, from the firmware's pico/roms) on
# FujiNet's SD, in 48 BASIC. The files are made at build time
# (tools/tests/mkbasictest.py).
set(ZX_BASIC_FILES_DIR "${CMAKE_CURRENT_BINARY_DIR}/basic-files")
set(ZX_BASIC_FILES hello.txt copy.txt long.txt big.bin test.json run.tap plain.tap bad.tap
                   short.tap hugeprog.tap)
list(TRANSFORM ZX_BASIC_FILES PREPEND "${ZX_BASIC_FILES_DIR}/" OUTPUT_VARIABLE _zx_basic_paths)
add_custom_command(
  OUTPUT ${_zx_basic_paths}
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/tests/mkbasictest.py"
          --out "${ZX_BASIC_FILES_DIR}"
  DEPENDS "${CMAKE_SOURCE_DIR}/tools/tests/mkbasictest.py"
  COMMENT "BASIC % statement test files"
  VERBATIM)
add_custom_target(zx_basic_files ALL DEPENDS ${_zx_basic_paths})

function(zx_basic_test name scenario machine)
  set(_imports "")
  foreach(_file IN LISTS ARGN)
    list(APPEND _imports --import "${ZX_BASIC_FILES_DIR}/${_file}")
  endforeach()
  add_test(NAME ${name}
           COMMAND zx_headless --set machine=${machine} ${_imports}
                   --steps "${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${scenario}.steps")
  set_tests_properties(${name} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300 RUN_SERIAL ON)
endfunction()
zx_basic_test(basic_files basic_files 1 hello.txt copy.txt)
zx_basic_test(basic_net basic_net 1 hello.txt long.txt test.json)
zx_basic_test(basic_tap_48k basic_tap 1 run.tap hello.txt big.bin)
zx_basic_test(basic_tap_128k basic_tap 3 run.tap hello.txt big.bin)
zx_basic_test(basic_tap_plus3 basic_tap 6 run.tap hello.txt big.bin)
zx_basic_test(basic_tap_edges basic_tap_edges 1 plain.tap bad.tap short.tap hugeprog.tap)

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
