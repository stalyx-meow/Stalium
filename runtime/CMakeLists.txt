find_package(Threads REQUIRED)

add_library(stalium_runtime STATIC
  src/runtime.cpp
  src/concurrency.cpp
  src/async_io.cpp
)
target_include_directories(stalium_runtime PUBLIC include)
target_compile_features(stalium_runtime PUBLIC cxx_std_20)
target_link_libraries(stalium_runtime PRIVATE Threads::Threads)

# The archive already has a symbol table. Copy it without rerunning ranlib.
install(FILES "$<TARGET_FILE:stalium_runtime>" DESTINATION lib)
