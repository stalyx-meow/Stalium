if(NOT STALIUM_PIN_TEST_DEPENDENCIES)
  find_package(GTest 1.17 CONFIG QUIET)
endif()
if(STALIUM_PIN_TEST_DEPENDENCIES OR NOT GTest_FOUND)
  include(FetchContent)
  FetchContent_Declare(googletest
    URL https://codeload.github.com/google/googletest/tar.gz/refs/tags/v1.17.0
    URL_HASH SHA256=65fab701d9829d38cb77c14acdc431d2108bfdbf8979e40eb8ae567edf10b27c
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
  )
  set(INSTALL_GTEST OFF)
  set(BUILD_GMOCK OFF)
  # Match the default CMake runtime selection for MSVC consumers.
  set(gtest_force_shared_crt ON)
  FetchContent_MakeAvailable(googletest)
endif()

add_executable(stalium_tests
  diagnostics/source_test.cpp
  diagnostics/diagnostic_test.cpp
  lexer/lexer_test.cpp
  compiler/pipeline_test.cpp
  runtime/runtime_test.cpp
  runtime/concurrency_test.cpp
  runtime/async_io_test.cpp
)
target_link_libraries(stalium_tests PRIVATE stalium_parser stalium_semantic stalium_mir stalium_runtime GTest::gtest_main)
include(GoogleTest)
gtest_discover_tests(stalium_tests)

add_executable(stalium_parser_tests compiler/parser_snapshot_test.cpp compiler/variance_test.cpp)
target_include_directories(stalium_parser_tests PRIVATE "${PROJECT_SOURCE_DIR}/compiler/src")
target_link_libraries(stalium_parser_tests PRIVATE stalium_parser stalium_variance GTest::gtest_main)
gtest_discover_tests(stalium_parser_tests)

add_test(NAME StaliumCli COMMAND "${CMAKE_COMMAND}"
  "-DCOMPILER=$<TARGET_FILE:staliumc>"
  "-DEXAMPLES=${PROJECT_SOURCE_DIR}/examples"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/cli.cmake"
)

if(STALIUM_NATIVE_AVAILABLE)
  add_test(NAME StaliumNative COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/native.cmake"
  )
  add_test(NAME StaliumNativeConcurrency COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/native_concurrency.cmake"
  )
  set_tests_properties(StaliumNativeConcurrency PROPERTIES TIMEOUT 60)
  add_test(NAME StaliumTestRunner COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/test_runner.cmake"
  )
  add_test(NAME StaliumLanguageGuide COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    "-DGUIDE=${PROJECT_SOURCE_DIR}/docs/LANGUAGE_GUIDE.zh-CN.md"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/manual.cmake"
  )
endif()

if(WIN32 AND STALIUM_NATIVE_AVAILABLE)
  add_test(NAME StaliumWindowsExecutable COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/windows_executable.cmake"
  )
endif()

add_test(NAME StaliumModules COMMAND "${CMAKE_COMMAND}"
  "-DCOMPILER=$<TARGET_FILE:staliumc>"
  "-DNATIVE=${STALIUM_NATIVE_AVAILABLE}"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/modules.cmake"
)

add_test(NAME StaliumIr COMMAND "${CMAKE_COMMAND}"
  "-DCOMPILER=$<TARGET_FILE:staliumc>"
  "-DCLANG=${STALIUM_NATIVE_CLANG}"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/ir.cmake"
)

add_test(NAME StaliumVersion COMMAND "${CMAKE_COMMAND}"
  "-DCOMPILER=$<TARGET_FILE:staliumc>" "-DVERSION=${PROJECT_VERSION}"
  -P "${CMAKE_CURRENT_SOURCE_DIR}/version.cmake")
foreach(profile IN ITEMS source native)
  if(profile STREQUAL "native" AND NOT STALIUM_NATIVE_AVAILABLE)
    continue()
  endif()
  add_test(NAME StaliumConformance-${profile} COMMAND "${CMAKE_COMMAND}"
    "-DCOMPILER=$<TARGET_FILE:staliumc>"
    "-DFIXTURES=${CMAKE_CURRENT_SOURCE_DIR}/conformance" "-DPROFILE=${profile}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/conformance.cmake")
  set_tests_properties(StaliumConformance-${profile} PROPERTIES LABELS conformance)
endforeach()
