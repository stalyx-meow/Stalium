set(work "${CMAKE_CURRENT_BINARY_DIR}/ir-cli")
file(MAKE_DIRECTORY "${work}")
file(WRITE "${work}/control.stl" [=[
fn identity<T>(value: T) -> T { return value }
fn main() -> Int {
    if (identity(true)) { return identity(7) }
    return 0
}
]=])

function(dump command)
  execute_process(COMMAND "${COMPILER}" "${command}" "${work}/control.stl"
    RESULT_VARIABLE first_status OUTPUT_VARIABLE first ERROR_VARIABLE error)
  execute_process(COMMAND "${COMPILER}" "${command}" "${work}/control.stl"
    RESULT_VARIABLE second_status OUTPUT_VARIABLE second)
  if(NOT first_status STREQUAL "0" OR NOT second_status STREQUAL "0" OR NOT first STREQUAL second)
    message(FATAL_ERROR "${command}: status ${first_status}/${second_status}, output=[${first}], diagnostics=[${error}]")
  endif()
  foreach(fragment IN LISTS ARGN)
    string(FIND "${first}" "${fragment}" offset)
    if(offset EQUAL -1)
      message(FATAL_ERROR "${command}: missing [${fragment}] in [${first}]")
    endif()
  endforeach()
endfunction()

dump(hir "hir module" "identity<T>" "call" "if %" "return %")
dump(mir "mir module" "identity$" "bb0:" "branch %" "return %")

file(WRITE "${work}/invalid.stl" "fn main() { println(missing) }\n")
foreach(command hir mir)
  execute_process(COMMAND "${COMPILER}" "${command}" "${work}/invalid.stl"
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(NOT status STREQUAL "1" OR NOT output STREQUAL "" OR NOT error MATCHES "unknown name")
    message(FATAL_ERROR "${command}: exit ${status}, stdout=[${output}], stderr=[${error}]")
  endif()
endforeach()

dump(llvm "DICompileUnit" "DISubprogram(name: \"main\"" "DILocation(line: 3" "!dbg")

if(APPLE AND CLANG)
  find_program(DWARFDUMP dwarfdump)
  if(DWARFDUMP)
    execute_process(COMMAND "${COMPILER}" llvm "${work}/control.stl"
      OUTPUT_FILE "${work}/control.ll" RESULT_VARIABLE ir_status)
    execute_process(COMMAND "${CLANG}" -Wno-override-module -x ir -c
      "${work}/control.ll" -o "${work}/control.o"
      RESULT_VARIABLE object_status ERROR_VARIABLE object_error)
    execute_process(COMMAND "${DWARFDUMP}" --debug-line "${work}/control.o"
      RESULT_VARIABLE dwarf_status OUTPUT_VARIABLE lines ERROR_VARIABLE dwarf_error)
    if(NOT ir_status STREQUAL "0" OR NOT object_status STREQUAL "0"
        OR NOT dwarf_status STREQUAL "0" OR NOT lines MATCHES "control[.]stl"
        OR NOT lines MATCHES "0x[0-9a-f]+ +3 +9 ")
      message(FATAL_ERROR "DWARF source line test failed: ${object_error}${dwarf_error}\n${lines}")
    endif()
  endif()
endif()

file(WRITE "${work}/roots.stl" [=[
class Container { data: Int[] = [0] }
fn make(value: Int) -> Int[] { return [value] }
fn main() {
    const box = Container()
    box.data = make(7)
    println(box.data[0])
}
]=])
execute_process(COMMAND "${COMPILER}" llvm "${work}/roots.stl"
  RESULT_VARIABLE roots_status OUTPUT_VARIABLE roots_ir ERROR_VARIABLE roots_error)
if(NOT roots_status STREQUAL "0" OR NOT roots_ir MATCHES
    "call void [(]i64, i32, \\.\\.\\.[)] @llvm[.]experimental[.]stackmap[(]i64 [0-9]+, i32 0, ptr %gcroots, i64 [1-9][0-9]*[)]")
  message(FATAL_ERROR "Expected managed allocation stack map: ${roots_error}")
endif()
if(APPLE AND CLANG)
  file(WRITE "${work}/roots.ll" "${roots_ir}")
  execute_process(COMMAND "${CLANG}" -Wno-override-module -x ir -c
    "${work}/roots.ll" -o "${work}/roots.o"
    RESULT_VARIABLE roots_object_status ERROR_VARIABLE roots_object_error)
  execute_process(COMMAND /usr/bin/otool -l "${work}/roots.o"
    RESULT_VARIABLE roots_otool_status OUTPUT_VARIABLE roots_sections)
  if(NOT roots_object_status STREQUAL "0" OR NOT roots_otool_status STREQUAL "0"
      OR NOT roots_sections MATCHES "__llvm_stackmaps")
    message(FATAL_ERROR "Missing native stack map section: ${roots_object_error}\n${roots_sections}")
  endif()
endif()
