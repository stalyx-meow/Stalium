find_program(STALIUM_CLANG_FORMAT NAMES clang-format)
if(APPLE AND NOT STALIUM_CLANG_FORMAT)
  execute_process(COMMAND xcrun --find clang-format OUTPUT_VARIABLE xcode_format
    OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE xcode_format_result)
  if(xcode_format_result EQUAL 0)
    set(STALIUM_CLANG_FORMAT "${xcode_format}")
  endif()
endif()
find_program(STALIUM_CLANG_TIDY NAMES clang-tidy)

file(GLOB_RECURSE stalium_cpp_sources CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/compiler/*.cpp"
  "${PROJECT_SOURCE_DIR}/runtime/*.cpp"
)
file(GLOB_RECURSE stalium_headers CONFIGURE_DEPENDS
  "${PROJECT_SOURCE_DIR}/compiler/*.hpp"
  "${PROJECT_SOURCE_DIR}/runtime/*.hpp"
)
if(STALIUM_BUILD_TESTS)
  file(GLOB_RECURSE stalium_test_sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tests/*.cpp")
  list(APPEND stalium_cpp_sources ${stalium_test_sources})
endif()

if(STALIUM_CLANG_FORMAT)
  add_custom_target(format-check
    COMMAND "${STALIUM_CLANG_FORMAT}" --dry-run --Werror ${stalium_cpp_sources} ${stalium_headers}
    VERBATIM
  )
else()
  add_custom_target(format-check
    COMMAND "${CMAKE_COMMAND}" -E echo "clang-format was not found. Set STALIUM_CLANG_FORMAT."
    COMMAND "${CMAKE_COMMAND}" -E false
    VERBATIM
  )
endif()

if(STALIUM_CLANG_TIDY)
  if(NOT STALIUM_ENABLE_LLVM)
    list(FILTER stalium_cpp_sources EXCLUDE REGEX "/codegen/llvm_backend[.]cpp$")
  endif()
  add_custom_target(lint
    COMMAND "${STALIUM_CLANG_TIDY}" -p "${PROJECT_BINARY_DIR}" ${stalium_cpp_sources}
    VERBATIM
  )
else()
  add_custom_target(lint
    COMMAND "${CMAKE_COMMAND}" -E echo "clang-tidy was not found. Set STALIUM_CLANG_TIDY."
    COMMAND "${CMAKE_COMMAND}" -E false
    VERBATIM
  )
endif()
