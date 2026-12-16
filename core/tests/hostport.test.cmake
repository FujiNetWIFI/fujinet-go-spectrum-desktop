if(NOT TARGET zx_session)
  return()
endif()
# The external-FujiNet address field's parser (zxsession_parse_hostport).
zx_session_test(hostport_test hostport_test.c)
add_test(NAME hostport COMMAND hostport_test)
