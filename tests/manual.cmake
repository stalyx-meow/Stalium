file(READ "${GUIDE}" guide)
string(REGEX MATCH "<!-- stalium-test: start -->\n```stalium\n([^`]+)```\n<!-- stalium-test: end -->"
  example "${guide}")
if(NOT example)
  message(FATAL_ERROR "The language manual has no runnable example")
endif()

set(source "${CMAKE_CURRENT_BINARY_DIR}/language-guide.stl")
file(WRITE "${source}" "${CMAKE_MATCH_1}")
execute_process(COMMAND "${COMPILER}" run "${source}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "Stalium\n10\n你\n6.25\ntrue\n20\n3\n60\ndefault\n10\ntrue\n40\ntrue\n7\n8\n"
    OR NOT error STREQUAL "")
  message(FATAL_ERROR "Manual example exited ${status}, output=[${output}], stderr=[${error}]")
endif()

string(REGEX MATCH "<!-- stalium-parse-test: start -->\n```stalium\n([^`]+)```\n<!-- stalium-parse-test: end -->"
  grammar "${guide}")
if(NOT grammar)
  message(FATAL_ERROR "The language manual has no parser example")
endif()

set(syntax_source "${CMAKE_CURRENT_BINARY_DIR}/language-guide-syntax.stl")
file(WRITE "${syntax_source}" "${CMAKE_MATCH_1}")
execute_process(COMMAND "${COMPILER}" parse "${syntax_source}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "" OR NOT error STREQUAL "")
  message(FATAL_ERROR "Manual syntax example exited ${status}, output=[${output}], stderr=[${error}]")
endif()

string(REGEX MATCH "<!-- stalium-native-types-test: start -->\n```stalium\n([^`]+)```\n<!-- stalium-native-types-test: end -->"
  native_types "${guide}")
if(NOT native_types)
  message(FATAL_ERROR "The language manual has no native types example")
endif()
set(native_source "${CMAKE_CURRENT_BINARY_DIR}/language-guide-native-types.stl")
file(WRITE "${native_source}" "${CMAKE_MATCH_1}")
execute_process(COMMAND "${COMPILER}" run "${native_source}"
  RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status STREQUAL "0" OR NOT output STREQUAL "42\nready\n" OR NOT error STREQUAL "")
  message(FATAL_ERROR "Manual native types example exited ${status}, output=[${output}], stderr=[${error}]")
endif()
