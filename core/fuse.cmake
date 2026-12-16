# fuse_core + zx_libspectrum: FUSE 1.10.2 and libspectrum 1.9.0, built
# headless from the staged tree (cmake/StageFuse.cmake) with an explicit
# source list, no autotools. Included from core/CMakeLists.txt.
#
# The engine is what FUSE's own build puts in libfuse.la for a null-UI,
# null-audio configuration (`make print-legacy-engine-inputs`), less the
# networking peripherals' back ends (FUSE's SpectraNet, SpeccyBoot and
# TTX2000 S: the FujiNet card is this app's SpectraNet), plus the adapter
# objects a host links: FUSE's shared ui.c / menu.c / uimedia.c /
# ui/no_widget.c and this app's own display, sound and timer
# (core/fuse/desktop/). ui/scaler/scalers.c is compiled twice, as FUSE does.
#
# Both are GPL-2.0-or-later (COMPLIANCE.md).

set(FUSE_SRC_DIR "${FUSE_GEN}/fuse")
set(LS_SRC_DIR "${FUSE_GEN}/libspectrum")
set(FUSE_DESKTOP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fuse/desktop")

include(CheckIncludeFile)
include(CheckSymbolExists)
include(CheckTypeSize)

check_include_file(unistd.h HAVE_UNISTD_H)
check_include_file(strings.h HAVE_STRINGS_H)
check_include_file(libgen.h HAVE_LIBGEN_H)
check_include_file(fcntl.h HAVE_FCNTL_H)
check_symbol_exists(strcasecmp "strings.h" HAVE_STRINGS_STRCASECMP)
check_symbol_exists(strcasecmp "string.h" HAVE_STRING_STRCASECMP)
check_symbol_exists(strcasecmp "strings.h" HAVE_STRCASECMP)
check_symbol_exists(strncasecmp "strings.h" HAVE_STRNCASECMP)
check_symbol_exists(_stricmp "string.h" HAVE__STRICMP)
check_symbol_exists(_strnicmp "string.h" HAVE__STRNICMP)
check_symbol_exists(dirname "libgen.h" HAVE_DIRNAME)
check_symbol_exists(fsync "unistd.h" HAVE_FSYNC)
check_symbol_exists(geteuid "unistd.h" HAVE_GETEUID)
check_symbol_exists(mkstemp "stdlib.h" HAVE_MKSTEMP)
check_symbol_exists(fseeko "stdio.h" HAVE_FSEEKO)
check_symbol_exists(ftello "stdio.h" HAVE_FTELLO)
check_symbol_exists(open "fcntl.h" HAVE_OPEN)
check_symbol_exists(fcntl "fcntl.h" HAVE_FCNTL)
check_symbol_exists(fstat "sys/stat.h" HAVE_FSTAT)
check_symbol_exists(fdopen "stdio.h" HAVE_FDOPEN)
check_symbol_exists(close "unistd.h" HAVE_CLOSE)
check_symbol_exists(unlink "unistd.h" HAVE_UNLINK)
check_symbol_exists(access "unistd.h" HAVE_ACCESS)
check_type_size(long ZX_SIZEOF_LONG)
if(ZX_SIZEOF_LONG GREATER_EQUAL 8)
  set(BLIP_BUFFER_ACCURACY 32)          # else blip_buffer.h's own 16
else()
  unset(BLIP_BUFFER_ACCURACY)
endif()

find_package(ZLIB REQUIRED)

set(HAVE_LIB_GLIB "")
if(ZX_LIBSPECTRUM_GLIB STREQUAL "glib")
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(ZX_GLIB REQUIRED IMPORTED_TARGET glib-2.0)
  set(HAVE_LIB_GLIB 1)
endif()

file(MAKE_DIRECTORY "${FUSE_BUILD_GEN}/fuse" "${FUSE_BUILD_GEN}/libspectrum")
configure_file("${FUSE_DESKTOP_DIR}/fuse-config.h.in" "${FUSE_BUILD_GEN}/fuse/config.h")
configure_file("${FUSE_DESKTOP_DIR}/libspectrum-config.h.in"
               "${FUSE_BUILD_GEN}/libspectrum/config.h")

# ---- libspectrum ------------------------------------------------------------
set(LS_SOURCES
  buffer.c bzip2.c creator.c crypto.c csw.c csw_write.c dck.c dsnap.c ezx.c
  file.c filesystem.c ide.c libspectrum.c memory.c microdrive.c mmc.c plusd.c
  pzx.c pzx_read.c pzx_write.c pzx_write_plan.c pzx_write_playback.c
  pzx_write_validate.c rzx.c sna.c snap_accessors.c snapshot.c snp.c sp.c
  symbol_table.c szx.c tap.c tap_pzx.c tape.c tape_accessors.c tape_block.c
  tape_set.c tape_text.c timings.c tzx_pzx.c tzx_read.c tzx_write.c
  utilities.c warajevo_read.c z80.c z80em.c zxs.c
  wav.c wav_pcm.c wav_write.c
  zip.c zlib.c)
if(NOT HAVE_LIB_GLIB)
  list(APPEND LS_SOURCES
    myglib/garray.c myglib/ghash.c myglib/gslist.c myglib/glock.c)
endif()
list(TRANSFORM LS_SOURCES PREPEND "${LS_SRC_DIR}/")

add_library(zx_libspectrum STATIC ${LS_SOURCES})
set_target_properties(zx_libspectrum PROPERTIES C_STANDARD 11 POSITION_INDEPENDENT_CODE ON)
target_include_directories(zx_libspectrum
  PRIVATE "${FUSE_BUILD_GEN}/libspectrum" "${LS_SRC_DIR}"
  PUBLIC "${FUSE_BUILD_GEN}")
target_compile_definitions(zx_libspectrum PRIVATE HAVE_CONFIG_H LIBSPECTRUM_EXPORTS
                           _GNU_SOURCE _DEFAULT_SOURCE)
# a static library: no dllimport/dllexport on Windows (tools/fuse/patches.py)
target_compile_definitions(zx_libspectrum PUBLIC LIBSPECTRUM_STATIC)
target_link_libraries(zx_libspectrum PUBLIC ZLIB::ZLIB)
if(HAVE_LIB_GLIB)
  target_link_libraries(zx_libspectrum PUBLIC PkgConfig::ZX_GLIB)
endif()
if(NOT WIN32)
  target_link_libraries(zx_libspectrum PUBLIC m)
endif()
# Third-party code: its warnings are upstream's.
target_compile_options(zx_libspectrum PRIVATE "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-w>")

# ---- FUSE -------------------------------------------------------------------
set(FUSE_ENGINE_SOURCES
  display.c
  display_border.c
  display_dirty.c
  display_render.c
  event.c
  fuse.c
  fuse-config.c
  fuse-filesystem.c
  fuse-host.c
  fuse-operations.c
  input.c
  input_refresh.c
  keyboard.c
  keyboard_refresh.c
  loader.c
  loader_detector.c
  machine.c
  memory_pages.c
  mempool.c
  movie.c
  module.c
  periph.c
  phantom_typist.c
  profile.c
  psg.c
  rectangle.c
  rzx.c
  rzx_recording.c
  screenshot.c
  settings.c
  slt.c
  snapshot.c
  sound.c
  spectrum.c
  svg.c
  tape.c
  tape_block.c
  tape_record.c
  tape_traps.c
  uidisplay.c
  utils.c
  utils_string.c
  debugger/breakpoint.c
  debugger/command.c
  debugger/debugger.c
  debugger/disassemble.c
  debugger/event.c
  debugger/expression.c
  debugger/system_variable.c
  debugger/variable.c
  infrastructure/startup_manager.c
  infrastructure/startup_files.c
  machines/machines_periph.c
  machines/pentagon.c
  machines/pentagon512.c
  machines/pentagon1024.c
  machines/scorpion.c
  machines/spec128.c
  machines/spec16.c
  machines/spec48.c
  machines/spec48_ntsc.c
  machines/specplus2.c
  machines/spec_se.c
  machines/specplus2a.c
  machines/specplus3.c
  machines/specplus3e.c
  machines/tc2048.c
  machines/tc2068.c
  machines/ts2068.c
  peripherals/dck.c
  peripherals/if1.c
  peripherals/if2.c
  peripherals/joystick.c
  peripherals/kempmouse.c
  peripherals/multiface.c
  peripherals/printer.c
  peripherals/scld.c
  peripherals/speccyboot.c
  peripherals/spectranet.c
  peripherals/ula.c
  peripherals/usource.c
  peripherals/ttx2000s.c
  peripherals/sound/ay.c
  peripherals/sound/covox.c
  peripherals/sound/fuller.c
  peripherals/sound/melodik.c
  peripherals/sound/sp0256.c
  peripherals/sound/specdrum.c
  peripherals/sound/uspeech.c
  peripherals/disk/beta.c
  peripherals/disk/crc.c
  peripherals/disk/didaktik.c
  peripherals/disk/disciple.c
  peripherals/disk/disk.c
  peripherals/disk/drive.c
  peripherals/disk/fdd.c
  peripherals/disk/opus.c
  peripherals/disk/plusd.c
  peripherals/disk/trdos.c
  peripherals/disk/upd_fdc.c
  peripherals/disk/wd_fdc.c
  peripherals/ide/divide.c
  peripherals/ide/divmmc.c
  peripherals/ide/divxxx.c
  peripherals/ide/ide.c
  peripherals/ide/media.c
  peripherals/ide/simpleide.c
  peripherals/ide/zxatasp.c
  peripherals/ide/zxcf.c
  peripherals/ide/zxmmc.c
  peripherals/ide/xxxmmc.c
  pokefinder/pokefinder.c
  pokefinder/pokemem.c
  sound/ay_engine.c
  sound/blipbuffer.c
  sound/dc_filter.c
  sound/output_mixer.c
  sound/source_synths.c
  sound/speaker_filter.c
  sound/tv_filter.c
  sound/ula_filter.c
  timer/timer.c
  ui/scaler/scaler.c
  ui/scaler/snes_ntsc.c
  z80/z80.c
  z80/z80_debugger_variables.c
  z80/z80_ops.c
  # the debugger's command parser, as the release tarball ships it
  # generated (no bison or flex needed here)
  debugger/commandy.c
  debugger/commandl.c
  # the peripherals' paging self-tests reference these helpers whether or not
  # FUSE's --unittests option is built in
  unittests/helpers.c
  unittests/floatingbus.c
  unittests/loader.c
  unittests/tape.c
  # the adapter objects FUSE's null host links (ui/null/null_ui.c is
  # replaced by core/fuse/desktop/ui_desktop.c)
  ui.c
  menu.c
  uimedia.c
  ui/no_widget.c
  ui/null/options.c)

# compat: the platform layer FUSE's configure would pick
if(WIN32)
  list(APPEND FUSE_ENGINE_SOURCES compat/unix/dir.c compat/win32/osname.c
       compat/win32/paths.c compat/win32/timer.c compat/win32/monotonic.c)
elseif(APPLE)
  list(APPEND FUSE_ENGINE_SOURCES compat/unix/dir.c compat/unix/osname.c
       compat/unix/relative_paths.c compat/unix/paths.c compat/unix/timer.c
       compat/unix/monotonic.c)
else()
  list(APPEND FUSE_ENGINE_SOURCES compat/unix/dir.c compat/unix/osname.c
       compat/linux/relative_paths.c compat/unix/paths.c compat/unix/timer.c
       compat/unix/monotonic.c)
endif()
list(TRANSFORM FUSE_ENGINE_SOURCES PREPEND "${FUSE_SRC_DIR}/")

set(FUSE_ADAPTER_SOURCES
  "${FUSE_DESKTOP_DIR}/ui_desktop.c"
  "${FUSE_DESKTOP_DIR}/sound_desktop.c"
  "${FUSE_DESKTOP_DIR}/timer_desktop.c")

# The scalers, twice (FUSE's LEGACY_SCALER_OBJECTS).
add_library(zx_fuse_scalers16 OBJECT "${FUSE_SRC_DIR}/ui/scaler/scalers.c")
add_library(zx_fuse_scalers32 OBJECT "${FUSE_SRC_DIR}/ui/scaler/scalers.c")
target_compile_definitions(zx_fuse_scalers16 PRIVATE SCALER_DATA_SIZE=2)
target_compile_definitions(zx_fuse_scalers32 PRIVATE SCALER_DATA_SIZE=4)

add_library(fuse_core STATIC ${FUSE_ENGINE_SOURCES} ${FUSE_ADAPTER_SOURCES}
            $<TARGET_OBJECTS:zx_fuse_scalers16> $<TARGET_OBJECTS:zx_fuse_scalers32>)

foreach(_t fuse_core zx_fuse_scalers16 zx_fuse_scalers32)
  set_target_properties(${_t} PROPERTIES C_STANDARD 11 C_EXTENSIONS ON
                        POSITION_INDEPENDENT_CODE ON)
  target_include_directories(${_t} PRIVATE
    "${FUSE_BUILD_GEN}/fuse" "${FUSE_SRC_DIR}" "${FUSE_DESKTOP_DIR}")
  target_compile_definitions(${_t} PRIVATE HAVE_CONFIG_H _GNU_SOURCE _DEFAULT_SOURCE)
  target_link_libraries(${_t} PUBLIC zx_libspectrum)
  target_compile_options(${_t} PRIVATE "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-w>")
endforeach()
set_property(SOURCE ${FUSE_ADAPTER_SOURCES} APPEND PROPERTY COMPILE_OPTIONS
  "$<$<C_COMPILER_ID:GNU,Clang,AppleClang>:-Wall>")
# FUSE's headers (machine.h, settings.h, compat.h ...) share names with this
# app's own, so they are not on every consumer's path: only code that talks
# to the engine (the host, the card's glue, the debugger's hooks) links
# zx_fuse_headers.
add_library(zx_fuse_headers INTERFACE)
target_include_directories(zx_fuse_headers INTERFACE
  "${FUSE_BUILD_GEN}/fuse" "${FUSE_SRC_DIR}" "${FUSE_DESKTOP_DIR}")
target_compile_definitions(zx_fuse_headers INTERFACE HAVE_CONFIG_H)
target_link_libraries(zx_fuse_headers INTERFACE zx_libspectrum)
if(WIN32)
  target_link_libraries(fuse_core PUBLIC winmm ws2_32)
endif()
