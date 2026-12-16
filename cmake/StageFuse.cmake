# Provide FUSE and libspectrum (cmake/Dependencies.cmake) and stage them into
# core/fuse-generated, which core/fuse.cmake compiles into the emulator core.
#
# tools/fuse/stage-fuse.py copies the two release trees (sources only) and
# applies this app's edits (tools/fuse/patches.py: the FujiNet card's bus
# hooks, the debugger's hooks). Staging is automatic: it runs when the staged
# tree is missing, when a pin moves, when the script or the edits change, or
# on demand with -DFUSE_RESTAGE=ON.
#
# The per-platform headers are generated into the build tree instead
# (libspectrum.h by libspectrum's own perl generator, the two config.h from
# core/fuse/desktop/*.in), so one staged tree serves every build directory.

set(FUSE_GEN "${CMAKE_SOURCE_DIR}/core/fuse-generated")

option(FUSE_RESTAGE "Re-stage FUSE and libspectrum" OFF)

find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_package(Perl REQUIRED)

zx_provide_dependency(
  NAME fuse
  PATH third_party/fuse
  ARCHIVE "${FUSE_URL}"
  SHA256 "${FUSE_SHA256}"
  STRIP "fuse-${FUSE_VERSION}"
  SENTINEL fuse-host.h
  OVERRIDE FUSE_SRC
  RESULT FUSE_DIR)

zx_provide_dependency(
  NAME libspectrum
  PATH third_party/libspectrum
  ARCHIVE "${LIBSPECTRUM_URL}"
  SHA256 "${LIBSPECTRUM_SHA256}"
  STRIP "libspectrum-${LIBSPECTRUM_VERSION}"
  SENTINEL libspectrum.h.in
  OVERRIDE LIBSPECTRUM_SRC
  RESULT LIBSPECTRUM_DIR)

# third_party/ keeps an unpacked archive across pin bumps; the version file
# inside it says which release it is, and a mismatch re-provides it.
foreach(_dep fuse libspectrum)
  string(TOUPPER "${_dep}" _DEP)
  if(NOT DEFINED ${_DEP}_SRC AND NOT DEFINED ENV{${_DEP}_SRC})
    file(STRINGS "${${_DEP}_DIR}/configure.ac" _ver_line
         REGEX "^m4_define\\(\\[${_dep}_version\\]" LIMIT_COUNT 1)
    if(NOT _ver_line MATCHES "\\[${${_DEP}_VERSION}\\]")
      message(STATUS "${_dep}: third_party copy is not ${${_DEP}_VERSION}; re-providing")
      file(REMOVE_RECURSE "${${_DEP}_DIR}")
      zx_provide_dependency(
        NAME ${_dep}
        PATH third_party/${_dep}
        ARCHIVE "${${_DEP}_URL}"
        SHA256 "${${_DEP}_SHA256}"
        STRIP "${_dep}-${${_DEP}_VERSION}"
        SENTINEL configure.ac
        OVERRIDE ${_DEP}_SRC
        RESULT ${_DEP}_DIR)
    endif()
  endif()
endforeach()

file(SHA256 "${CMAKE_SOURCE_DIR}/tools/fuse/stage-fuse.py" _h1)
file(SHA256 "${CMAKE_SOURCE_DIR}/tools/fuse/patches.py" _h2)
file(SHA256 "${CMAKE_CURRENT_LIST_FILE}" _h3)
set(_fuse_want "fuse ${FUSE_VERSION} ${FUSE_DIR} libspectrum ${LIBSPECTRUM_VERSION} ${LIBSPECTRUM_DIR} ${_h1} ${_h2} ${_h3}")

set(_fuse_staged "")
if(EXISTS "${FUSE_GEN}/.source-info")
  file(READ "${FUSE_GEN}/.source-info" _fuse_staged)
  string(STRIP "${_fuse_staged}" _fuse_staged)
endif()

if(FUSE_RESTAGE OR NOT EXISTS "${FUSE_GEN}/fuse/fuse-host.h"
   OR NOT _fuse_staged STREQUAL _fuse_want)
  message(STATUS "Staging FUSE ${FUSE_VERSION} + libspectrum ${LIBSPECTRUM_VERSION}")
  execute_process(
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/fuse/stage-fuse.py"
            stage --fuse "${FUSE_DIR}" --libspectrum "${LIBSPECTRUM_DIR}"
            --out "${FUSE_GEN}"
    RESULT_VARIABLE _rc)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "Staging FUSE failed (tools/fuse/stage-fuse.py).")
  endif()
  file(WRITE "${FUSE_GEN}/.source-info" "${_fuse_want}\n")
endif()

# libspectrum.h: the system GLib on Linux (libspectrum's own g_* replacement
# would interpose GTK's and Qt's GLib in an ELF executable), libspectrum's
# replacement where there is no GLib (Windows, macOS).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(ZX_LIBSPECTRUM_GLIB glib)
else()
  set(ZX_LIBSPECTRUM_GLIB myglib)
endif()
set(FUSE_BUILD_GEN "${CMAKE_BINARY_DIR}/fuse-gen")
execute_process(
  COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/tools/fuse/stage-fuse.py"
          header --staged "${FUSE_GEN}" --variant ${ZX_LIBSPECTRUM_GLIB}
          --perl "${PERL_EXECUTABLE}" --out "${FUSE_BUILD_GEN}/libspectrum.h"
  RESULT_VARIABLE _rc)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "Generating libspectrum.h failed.")
endif()

message(STATUS "FUSE staged in ${FUSE_GEN} (libspectrum GLib: ${ZX_LIBSPECTRUM_GLIB})")
