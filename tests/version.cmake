execute_process(COMMAND "${COMPILER}" --version
  RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
set(expected "staliumc ${VERSION}\nlanguage 0.1.0\npackage compatibility 0.1\n")
if(NOT status STREQUAL "0" OR NOT out STREQUAL expected OR NOT err STREQUAL "")
  message(FATAL_ERROR "Version check: exit [${status}], stdout [${out}], stderr [${err}]")
endif()
