# Provide the fujinet-firmware checkout (see cmake/Dependencies.cmake) and
# stage the FujiNet ZX Spectrum card's own sources into core/zx/card-generated,
# which core/CMakeLists.txt compiles into the emulator core.
#
# These are the card firmware's OWN sources, from two roots:
#
#   pico/zxspectrum/firmware  zx_service.c (core0: the window's pages, the
#                      card commands, the printers, SpectraNet mode, resets),
#                      zx_w5100.c (SpectraNet's W5100 over FujiNet's N:
#                      devices), zx_snflash.c (its Am29F010 flash), zx_card.h
#                      (core1's bus decode: the window, the traps, the ports,
#                      the snoops, inline) and their headers
#   pico/common         fujimail.c / fujimail.h (the Spectrum's mailbox into
#                      FujiBus transactions), fujibus.c / fujibus.h (the SLIP +
#                      FujiBus wire codec), fuji_mailbox_proto.h and
#                      fuji_mailbox_check.h
#   pico/roms           fujizx-zxspectrum.bin (the card's ROM, made into
#                      fujizxrom.h by pico/common/tools/mkromh.py with the
#                      arguments the firmware's CMakeLists.txt gives it),
#                      config-zxspectrum.bin (CONFIG, which the card's ROM
#                      copies into RAM), spectranet.bin (the real SpectraNet
#                      firmware, MIT) and its notices
#
# The firmware's pico/zxspectrum/emu/apply.sh grafts the same set into a MAME
# tree; this file is that graft for this repository. Emulator and card stay
# identical by construction, not by discipline: nothing here is patched, only
# copied. The one port-specific file, the card's glue, is this repository's
# own core/zx/card.c (transposed from the firmware's MAME device,
# pico/zxspectrum/emu/fujinet.cpp), and its TCP link is core/zx/fujilink.c
# (pico/common/emu/fujitcp.c's contract, portable).
#
# Staging is automatic: it runs when the staged tree is missing, when the pin
# has moved, when this file changes, or on demand with -DFUJI_RESTAGE=ON
# (which is also how to pick up uncommitted edits in a working checkout
# pointed at by FUJINET_SRC).

set(FUJI_GEN "${CMAKE_SOURCE_DIR}/core/zx/card-generated")

option(FUJI_RESTAGE "Re-stage the FujiNet card sources from the firmware checkout" OFF)

find_package(Python3 COMPONENTS Interpreter REQUIRED)

zx_provide_dependency(
  NAME fujinet-firmware
  PATH third_party/fujinet-firmware
  URL "${FUJINET_URL}"
  COMMIT "${FUJINET_COMMIT}"
  SENTINEL build.sh
  OVERRIDE FUJINET_SRC
  RESULT FUJINET_DIR)

set(FUJI_PICO_DIR "${FUJINET_DIR}/pico")
if(NOT EXISTS "${FUJI_PICO_DIR}/zxspectrum/firmware/include/zx_card.h")
  message(FATAL_ERROR
    "${FUJINET_DIR} has no pico/zxspectrum/firmware/include/zx_card.h -- "
    "see cmake/Dependencies.cmake.")
endif()

# The set apply.sh grafts into MAME, relative to pico/, plus the images.
set(FUJI_STAGE_FILES
  zxspectrum/firmware/src/zx_service.c
  zxspectrum/firmware/src/zx_snflash.c
  zxspectrum/firmware/src/zx_w5100.c
  zxspectrum/firmware/include/fuji_mailbox.h
  zxspectrum/firmware/include/fuji_store_cfg.h
  zxspectrum/firmware/include/zx_card.h
  zxspectrum/firmware/include/zx_inline.h
  zxspectrum/firmware/include/zx_service.h
  zxspectrum/firmware/include/zx_snflash.h
  zxspectrum/firmware/include/zx_w5100.h
  common/src/fujimail.c
  common/src/fujibus.c
  common/include/fujimail.h
  common/include/fujibus.h
  common/include/fuji_mailbox_proto.h
  common/include/fuji_mailbox_check.h
  roms/fujizx-zxspectrum.bin
  roms/config-zxspectrum.bin
  roms/spectranet.bin
  roms/spectranet-LICENSE.txt)

set(_fuji_head "")
if(GIT_EXECUTABLE)
  execute_process(
    COMMAND ${GIT_EXECUTABLE} -C "${FUJINET_DIR}" rev-parse HEAD
    OUTPUT_VARIABLE _fuji_head OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET)
endif()
if(NOT _fuji_head)
  set(_fuji_head "${FUJINET_COMMIT} ${FUJINET_DIR}")
endif()
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" _fuji_stage_hash)
set(_fuji_want "${_fuji_head} ${_fuji_stage_hash}")

set(_fuji_staged "")
if(EXISTS "${FUJI_GEN}/.source-info")
  file(READ "${FUJI_GEN}/.source-info" _fuji_staged)
  string(STRIP "${_fuji_staged}" _fuji_staged)
endif()

if(FUJI_RESTAGE OR NOT EXISTS "${FUJI_GEN}/zx_card.h"
   OR NOT _fuji_staged STREQUAL _fuji_want)
  message(STATUS "Staging the FujiNet ZX card from ${FUJI_PICO_DIR}")
  file(REMOVE_RECURSE "${FUJI_GEN}")
  file(MAKE_DIRECTORY "${FUJI_GEN}")
  foreach(_f IN LISTS FUJI_STAGE_FILES)
    if(NOT EXISTS "${FUJI_PICO_DIR}/${_f}")
      file(REMOVE_RECURSE "${FUJI_GEN}")
      message(FATAL_ERROR
        "FujiNet card staging failed: ${FUJI_PICO_DIR}/${_f} is missing "
        "(pin drift? see cmake/Dependencies.cmake).")
    endif()
    get_filename_component(_base "${_f}" NAME)
    file(COPY_FILE "${FUJI_PICO_DIR}/${_f}" "${FUJI_GEN}/${_base}")
  endforeach()
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -I "${FUJI_PICO_DIR}/common/tools/mkromh.py"
            --name zx_fujinet_rom --pad 4096 -o "${FUJI_GEN}/fujizxrom.h"
            "${FUJI_GEN}/fujizx-zxspectrum.bin"
    RESULT_VARIABLE _fuji_romh)
  if(NOT _fuji_romh EQUAL 0)
    file(REMOVE_RECURSE "${FUJI_GEN}")
    message(FATAL_ERROR "FujiNet card staging failed: mkromh.py could not make fujizxrom.h.")
  endif()
  file(WRITE "${FUJI_GEN}/.source-info" "${_fuji_want}\n")
endif()

message(STATUS "FujiNet ZX card staged from ${FUJI_PICO_DIR}")
