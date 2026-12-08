cmake_minimum_required(VERSION 3.25)
project(Stalium VERSION 0.1.0 LANGUAGES CXX)

option(STALIUM_BUILD_TESTS "Build Stalium tests" ON)
option(STALIUM_PIN_TEST_DEPENDENCIES "Use the pinned GoogleTest release" OFF)
option(STALIUM_REQUIRE_NATIVE "Require native build and run support" OFF)
option(STALIUM_PORTABLE_TOOLCHAIN "Find external native build tools on PATH at runtime" OFF)
option(STALIUM_ENABLE_LLVM "Use LLVM 21.1 SDK for native object emission" OFF)
option(STALIUM_ENABLE_CLANG_TIDY "Enable clang-tidy when available" OFF)

# Keep extensions disabled even when the compiler defaults to GNU mode.
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(MSVC)
  add_compile_options(/utf-8)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

set(STALIUM_NATIVE_AVAILABLE OFF)
if(WIN32 AND MSVC AND MSVC_CXX_ARCHITECTURE_ID STREQUAL "x64" AND CMAKE_LINKER)
  find_program(STALIUM_NATIVE_CLANG NAMES clang HINTS "$ENV{ProgramFiles}/LLVM/bin")
  if(STALIUM_NATIVE_CLANG)
    set(STALIUM_NATIVE_AVAILABLE ON)
  endif()
elseif(UNIX)
  find_program(STALIUM_NATIVE_CLANG NAMES clang)
  if(STALIUM_NATIVE_CLANG)
    set(STALIUM_NATIVE_AVAILABLE ON)
  endif()
endif()

if(STALIUM_REQUIRE_NATIVE AND NOT STALIUM_NATIVE_AVAILABLE)
  message(FATAL_ERROR "Native build and run require clang on POSIX or clang and an MSVC x64 toolchain on Windows.")
endif()

if(STALIUM_ENABLE_LLVM)
  if(NOT UNIX OR NOT STALIUM_NATIVE_CLANG)
    message(FATAL_ERROR "The LLVM SDK backend currently needs POSIX and clang for linking.")
  endif()
  enable_language(C)
  find_package(LLVM 21.1 CONFIG REQUIRED)
  message(STATUS "Stalium LLVM SDK: ${LLVM_PACKAGE_VERSION} (${LLVM_DIR})")
endif()

# Apple ar and ranlib include member timestamps by default.
if(APPLE)
  foreach(rule IN ITEMS CMAKE_CXX_ARCHIVE_CREATE CMAKE_CXX_ARCHIVE_APPEND)
    if(${rule})
      set(${rule} "\"${CMAKE_COMMAND}\" -E env ZERO_AR_DATE=1 ${${rule}}")
    endif()
  endforeach()
  string(REPLACE "<CMAKE_RANLIB> " "<CMAKE_RANLIB> -D " CMAKE_CXX_ARCHIVE_FINISH
    "${CMAKE_CXX_ARCHIVE_FINISH}")
endif()

add_subdirectory(runtime)
add_subdirectory(compiler)

include(DeveloperTools)
if(STALIUM_ENABLE_CLANG_TIDY)
  if(NOT STALIUM_CLANG_TIDY)
    message(FATAL_ERROR "STALIUM_ENABLE_CLANG_TIDY requires clang-tidy. Set STALIUM_CLANG_TIDY.")
  endif()
  set_property(TARGET stalium_diagnostics stalium_lexer stalium_ast stalium_parser
    stalium_semantic stalium_hir stalium_mir stalium_codegen staliumc stalium_runtime
    PROPERTY CXX_CLANG_TIDY "${STALIUM_CLANG_TIDY}")
endif()

if(STALIUM_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
