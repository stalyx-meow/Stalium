set(work "${CMAKE_CURRENT_BINARY_DIR}/Windows executable")
file(MAKE_DIRECTORY "${work}")
file(REMOVE "${work}/main.exe" "${work}/custom name.exe")
file(WRITE "${work}/main.stl" [=[
fn main() -> Int {
    const values = [40, 2]
    println(values[0] + values[1])
    return 7
}
]=])

function(build expected_status)
  execute_process(COMMAND "${COMPILER}" build "main.stl" ${ARGN}
    WORKING_DIRECTORY "${work}" RESULT_VARIABLE status ERROR_VARIABLE error)
  if(NOT status STREQUAL expected_status)
    message(FATAL_ERROR "build returned ${status}, expected ${expected_status}: ${error}")
  endif()
endfunction()

function(check_executable name)
  set(exe "${work}/${name}")
  file(READ "${exe}" signature LIMIT 2 HEX)
  if(NOT signature STREQUAL "4d5a")
    message(FATAL_ERROR "${exe} has no Windows executable signature")
  endif()
  execute_process(COMMAND "${exe}" RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT status STREQUAL "7" OR NOT output STREQUAL "42\n" OR NOT error STREQUAL "")
    message(FATAL_ERROR "${exe} returned ${status}, stdout=[${output}], stderr=[${error}]")
  endif()
endfunction()

build(0)
check_executable("main.exe")
build(0 -o "custom name.exe")
build(0 -o "custom name.exe")
check_executable("custom name.exe")
file(WRITE "${work}/main.stl" "fn main() { println(missing) }\n")
build(1 -o "custom name.exe")
check_executable("custom name.exe")

file(WRITE "${work}/main.stl" "fn main() -> Int { return -1 }\n")
build(0 -o "exit status.exe")
execute_process(COMMAND "${work}/exit status.exe" RESULT_VARIABLE direct_status)
execute_process(COMMAND "${COMPILER}" run "${work}/main.stl" RESULT_VARIABLE driver_status)
if(direct_status STREQUAL "0" OR NOT driver_status STREQUAL direct_status)
  message(FATAL_ERROR "run returned ${driver_status}, direct execution returned ${direct_status}")
endif()
