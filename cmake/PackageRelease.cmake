cmake_minimum_required(VERSION 3.25)

foreach(required IN ITEMS BUILD_DIR PACKAGE_DIR PLATFORM)
  if(NOT DEFINED ${required} OR "${${required}}" STREQUAL "")
    message(FATAL_ERROR "Set ${required} to package a native Release build.")
  endif()
endforeach()

get_filename_component(package_dir "${PACKAGE_DIR}" ABSOLUTE)
set(work "${package_dir}/package-${PLATFORM}")
set(root "${work}/Stalium")
set(archive_name "stalium-${PLATFORM}.zip")
set(archive "${package_dir}/${archive_name}")
set(source "${CMAKE_CURRENT_LIST_DIR}/..")
file(MAKE_DIRECTORY "${root}/examples")

execute_process(COMMAND "${CMAKE_COMMAND}" --install "${BUILD_DIR}" --config Release --prefix "${root}"
  COMMAND_ERROR_IS_FATAL ANY)
file(COPY_FILE "${source}/examples/hello.stl" "${root}/examples/hello.stl")
file(COPY_FILE "${source}/cmake/BinaryDistribution.md" "${root}/README.md")
execute_process(COMMAND "${CMAKE_COMMAND}" -E tar cf "${archive}" --format=zip Stalium
  WORKING_DIRECTORY "${work}" COMMAND_ERROR_IS_FATAL ANY)

file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${work}/extracted")
set(extracted "${work}/extracted/Stalium")
if(CMAKE_HOST_WIN32)
  set(suffix .exe)
endif()
set(compiler "${extracted}/bin/staliumc${suffix}")
set(program "${work}/hello${suffix}")
execute_process(COMMAND "${compiler}" --version COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${compiler}" build "${extracted}/examples/hello.stl" -o "${program}"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(COMMAND "${program}" OUTPUT_VARIABLE output COMMAND_ERROR_IS_FATAL ANY)
if(NOT output STREQUAL "Hello, Stalium!\n")
  message(FATAL_ERROR "Unexpected output from the packaged compiler's program: [${output}]")
endif()
file(SHA256 "${archive}" digest)
file(CONFIGURE OUTPUT "${archive}.sha256" CONTENT "${digest}  ${archive_name}\n"
  NEWLINE_STYLE UNIX)
message(STATUS "Verified ${archive_name}: ${digest}")
