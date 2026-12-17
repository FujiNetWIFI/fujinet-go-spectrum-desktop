# zx_core: the toolkit-agnostic, SDL-free ZX Spectrum core.
#
#   fuse.cmake         FUSE 1.10.2 and libspectrum 1.9.0, headless (fuse_core,
#                      zx_libspectrum), from the staged tree core/fuse-generated
#                      (cmake/StageFuse.cmake), with this app's display, sound
#                      and timer adapters (core/fuse/desktop/).
#
#   zx/                the host thread that owns FUSE (host.c), the FujiNet
#                      card's glue (card.c) and its TCP link (fujilink.c),
#                      slot 1's tapes and snapshots fetched for FUSE
#                      (slotboot.c), the dispatch of FUSE's patched hooks
#                      (hooks.c). The ROMs and
#                      the card's images are generated into the build tree from
#                      the FUSE release and the firmware (zx_roms.c).
#
#   zx/card-generated/ the card firmware's OWN sources -- zx_service.c,
#                      zx_w5100.c, zx_snflash.c (core0), zx_card.h (core1's bus
#                      decode), fujimail.c and fujibus.c (the mailbox and the
#                      wire codec) -- staged by cmake/StageFujiCard.cmake.
#                      Compiling these rather than reimplementing them is what
#                      makes the emulated card and the real one identical by
#                      construction.
#
#   debugger/          the debugger engine (core/include/zxdebug.h).
#
# Nothing here links SDL. The session layer (SDL3 audio + gamepad) is a
# separate target so that stays true; no_sdl_link guards it.

set(CARD_GEN "${CMAKE_SOURCE_DIR}/core/zx/card-generated")

set(THREADS_PREFER_PTHREAD_FLAG ON)
find_package(Threads REQUIRED)
find_package(Python3 COMPONENTS Interpreter REQUIRED)

include(fuse.cmake)

if(NOT EXISTS "${CARD_GEN}/zx_card.h")
  message(FATAL_ERROR
    "Staged FujiNet card sources are missing. cmake/StageFujiCard.cmake "
    "should have produced them; re-run with -DFUJI_RESTAGE=ON.")
endif()

set(ZX_CARD_SOURCES
  ${CARD_GEN}/zx_service.c
  ${CARD_GEN}/zx_snflash.c
  ${CARD_GEN}/zx_w5100.c
  ${CARD_GEN}/fujimail.c
  ${CARD_GEN}/fujibus.c)

# The ROMs and the card's images, checked and compiled in (COMPLIANCE.md).
set(ZX_ROMS_C "${CMAKE_CURRENT_BINARY_DIR}/zx_roms.c")
add_custom_command(
  OUTPUT "${ZX_ROMS_C}"
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/roms/embed-roms.py"
          "${ZX_ROMS_C}" "${FUSE_DIR}/roms" "${CARD_GEN}"
  DEPENDS "${CMAKE_SOURCE_DIR}/tools/roms/embed-roms.py"
          "${CARD_GEN}/config-zxspectrum.bin" "${CARD_GEN}/spectranet.bin"
  COMMENT "Embedding the Spectrum ROMs and the FujiNet card's images"
  VERBATIM)

set(ZX_EMU_SOURCES
  zx/host.c
  zx/card.c
  zx/hooks.c
  zx/fujilink.c
  zx/slotboot.c)

option(ZX_CORE_ONLY "Build only the emulator and its machine-level tests (no debugger, no session)" OFF)
set(ZX_DEBUGGER_SOURCES)
if(NOT ZX_CORE_ONLY AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/debugger/debugger.c")
  foreach(_f debugger.c expr.c fujitrace.c prompt.c symbols.c symbols_builtin.c vidview.c
             memtools.c vidtab.c z80dasm.c basicview.c zxmach.c)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/debugger/${_f}")
      list(APPEND ZX_DEBUGGER_SOURCES debugger/${_f})
    endif()
  endforeach()
endif()

set(ZX_PAD_ASSIGN_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/pad_assign.c")

add_library(zx_core STATIC
  ${ZX_EMU_SOURCES} ${ZX_CARD_SOURCES} ${ZX_DEBUGGER_SOURCES}
  ${ZX_PAD_ASSIGN_SOURCE} "${ZX_ROMS_C}")
set(ZX_DEBUG_SHIM "" CACHE FILEPATH "A debugger stand-in source (development only)")
if(ZX_DEBUG_SHIM AND NOT ZX_DEBUGGER_SOURCES)
  target_sources(zx_core PRIVATE "${ZX_DEBUG_SHIM}")
endif()
set_target_properties(zx_core PROPERTIES
  C_STANDARD 11
  POSITION_INDEPENDENT_CODE ON)

target_include_directories(zx_core PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/include"
  "${CMAKE_CURRENT_SOURCE_DIR}/zx"
  # public: the debugger and the tests read the card through zx_card.h
  "${CARD_GEN}")
target_include_directories(zx_core PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/debugger")
target_compile_definitions(zx_core PRIVATE _GNU_SOURCE _DEFAULT_SOURCE)

# The host, the card glue and the debugger's hooks talk to FUSE's internals;
# the card's own sources don't.
set_property(SOURCE ${ZX_EMU_SOURCES} ${ZX_DEBUGGER_SOURCES} APPEND PROPERTY
  INCLUDE_DIRECTORIES "${FUSE_BUILD_GEN}/fuse;${FUSE_SRC_DIR};${FUSE_DESKTOP_DIR}")
set_property(SOURCE ${ZX_EMU_SOURCES} ${ZX_DEBUGGER_SOURCES} APPEND PROPERTY
  COMPILE_DEFINITIONS HAVE_CONFIG_H)

target_link_libraries(zx_core PUBLIC fuse_core zx_libspectrum Threads::Threads)
if(WIN32)
  target_link_libraries(zx_core PUBLIC ws2_32)
else()
  target_link_libraries(zx_core PUBLIC m)
endif()

set(ZX_WARN_SOURCES ${ZX_EMU_SOURCES} ${ZX_DEBUGGER_SOURCES} ${ZX_PAD_ASSIGN_SOURCE})
list(REMOVE_ITEM ZX_WARN_SOURCES debugger/symbols_builtin.c)
set_property(SOURCE ${ZX_WARN_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
  "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall;-Wextra>")

# ---- zx_session: the frontend contract ----------------------------------
if(NOT ZX_CORE_ONLY AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/session.c"
   AND (ZX_DEBUGGER_SOURCES OR ZX_DEBUG_SHIM))
  find_package(SDL3 CONFIG QUIET)
  if(NOT SDL3_FOUND)
    message(STATUS "zx_session: SDL3 not found -- building the core and its "
                   "tests only (no audio, no gamepads, no frontends)")
  else()
    include(session.cmake)
  endif()
endif()

add_subdirectory(tests)
