# Regenerates keyboard_legends.c from tools/skins and compares it with the
# checked-in copy (run by the keyboard_legends_fresh test).
execute_process(
  COMMAND "${PY}" -I "${SRC}/tools/skins/legends2c.py"
          "${SRC}/tools/skins/legends.json" "${SRC}/tools/skins/palettes.json" "${OUT}"
  RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
  message(FATAL_ERROR "legends2c.py failed (${rc})")
endif()
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E compare_files "${OUT}" "${SRC}/core/src/keyboard_legends.c"
  RESULT_VARIABLE same)
if(NOT same EQUAL 0)
  message(FATAL_ERROR "core/src/keyboard_legends.c is not what legends2c.py makes of tools/skins/*.json")
endif()
