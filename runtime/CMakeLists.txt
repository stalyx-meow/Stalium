add_library(stalium_runtime STATIC
  src/runtime.cpp
)
target_include_directories(stalium_runtime PUBLIC include)
target_compile_features(stalium_runtime PUBLIC cxx_std_20)

# The archive already has a symbol table. Copy it without rerunning ranlib.
install(FILES "$<TARGET_FILE:stalium_runtime>" DESTINATION lib)
