if(NOT TARGET zx_session)
  return()
endif()
# Local media through FUSE's loaders: a generated .tap LOADs and RUNs, the
# deck, snapshots (the model follows), a zip of a tape, refusals, Import to SD.
zx_session_test(media_test media_test.c)
add_test(NAME media COMMAND media_test)
set_tests_properties(media PROPERTIES TIMEOUT 600)
