# libspectrum's own GLib replacement (myglib) must not be linked on Linux: it
# would interpose GTK's and Qt's real GLib. No archive or test executable may
# define a global g_* symbol; libspectrum must call the system GLib instead.
if(UNIX AND NOT APPLE)
  set(_zx_glib_files "$<TARGET_FILE:zx_libspectrum>" "$<TARGET_FILE:fuse_core>"
      "$<TARGET_FILE:zx_core>" "$<TARGET_FILE:no_sdl_link_test>")
  if(TARGET zx_session)
    list(APPEND _zx_glib_files "$<TARGET_FILE:zx_session>")
  endif()
  add_test(NAME glib_clash
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_CURRENT_SOURCE_DIR}/no_glib_symbols.py"
            ${_zx_glib_files})
  set_tests_properties(glib_clash PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 60)
endif()
