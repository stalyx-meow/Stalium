add_library(stalium_diagnostics
  src/diagnostics/source_file.cpp
  src/diagnostics/diagnostic.cpp
)
target_include_directories(stalium_diagnostics PUBLIC include)
target_compile_features(stalium_diagnostics PUBLIC cxx_std_20)

add_library(stalium_lexer src/lexer/lexer.cpp src/lexer/token.cpp)
target_include_directories(stalium_lexer PUBLIC include)
target_link_libraries(stalium_lexer PUBLIC stalium_diagnostics)

add_library(stalium_ast src/ast/ast.cpp)
target_include_directories(stalium_ast PUBLIC include)
target_link_libraries(stalium_ast PUBLIC stalium_diagnostics)

add_library(stalium_parser src/parser/parser.cpp)
target_include_directories(stalium_parser PUBLIC include)
target_link_libraries(stalium_parser PUBLIC stalium_lexer stalium_ast)

add_library(stalium_variance src/semantic/variance.cpp)
target_link_libraries(stalium_variance PUBLIC stalium_ast)

add_library(stalium_semantic src/semantic/analyzer.cpp)
target_include_directories(stalium_semantic PUBLIC include)
target_link_libraries(stalium_semantic PUBLIC stalium_hir PRIVATE stalium_variance)

add_library(stalium_hir src/hir/hir.cpp src/hir/specialize.cpp src/hir/defer.cpp)
target_include_directories(stalium_hir PUBLIC include)
target_link_libraries(stalium_hir PUBLIC stalium_ast)

add_library(stalium_mir src/mir/mir.cpp)
target_include_directories(stalium_mir PUBLIC include)
target_link_libraries(stalium_mir PUBLIC stalium_hir)

add_library(stalium_codegen src/codegen/codegen.cpp src/codegen/debug_info.cpp)
target_include_directories(stalium_codegen PUBLIC include)
target_link_libraries(stalium_codegen PUBLIC stalium_mir)

add_executable(staliumc src/driver/main.cpp src/driver/native.cpp src/driver/modules.cpp src/driver/dump.cpp)
target_compile_definitions(staliumc PRIVATE
  STALIUM_VERSION="${PROJECT_VERSION}"
  STALIUM_LANGUAGE_VERSION="0.1.0"
  STALIUM_PACKAGE_COMPATIBILITY="0.1"
)
if(STALIUM_NATIVE_AVAILABLE)
  add_dependencies(staliumc stalium_runtime)
  set(clang_command "${STALIUM_NATIVE_CLANG}")
  set(linker_command "${CMAKE_LINKER}")
  if(STALIUM_PORTABLE_TOOLCHAIN)
    if(WIN32)
      set(clang_command clang.exe)
      set(linker_command link.exe)
    else()
      set(clang_command clang)
    endif()
  endif()
  target_compile_definitions(staliumc PRIVATE
    STALIUM_NATIVE_CLANG="${clang_command}"
    STALIUM_NATIVE_RUNTIME="$<TARGET_FILE_NAME:stalium_runtime>"
  )
  if(WIN32)
    target_compile_definitions(staliumc PRIVATE STALIUM_NATIVE_LINKER=L"${linker_command}")
  endif()
endif()
target_link_libraries(staliumc PRIVATE stalium_parser stalium_semantic stalium_codegen)
target_compile_features(staliumc PRIVATE cxx_std_20)

if(STALIUM_ENABLE_LLVM)
  add_library(stalium_llvm_backend src/codegen/llvm_backend.cpp)
  target_include_directories(stalium_llvm_backend PUBLIC include)
  target_include_directories(stalium_llvm_backend SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
  target_compile_features(stalium_llvm_backend PUBLIC cxx_std_20)
  separate_arguments(stalium_llvm_definitions NATIVE_COMMAND "${LLVM_DEFINITIONS}")
  target_compile_options(stalium_llvm_backend PRIVATE ${stalium_llvm_definitions})
  if(TARGET LLVM)
    target_link_libraries(stalium_llvm_backend PRIVATE LLVM)
  else()
    llvm_map_components_to_libnames(stalium_llvm_libraries asmparser core native)
    target_link_libraries(stalium_llvm_backend PRIVATE ${stalium_llvm_libraries})
  endif()
  target_link_libraries(staliumc PRIVATE stalium_llvm_backend)
  target_compile_definitions(staliumc PRIVATE STALIUM_USE_LLVM_SDK)
endif()

install(TARGETS staliumc RUNTIME DESTINATION bin)
