function(expect command fixture expected_status expected_out expected_err)
  execute_process(COMMAND "${COMPILER}" "${command}" "${FIXTURES}/${fixture}.stl"
    RESULT_VARIABLE status OUTPUT_VARIABLE out ERROR_VARIABLE err)
  if(NOT status STREQUAL expected_status OR NOT out STREQUAL expected_out
      OR NOT err MATCHES "${expected_err}")
    message(FATAL_ERROR "${command} ${fixture}: exit [${status}], stdout [${out}], stderr [${err}]")
  endif()
endfunction()

if(PROFILE STREQUAL "source")
  expect(check program 0 "" "^$")
  expect(parse syntax-error 1 "" "syntax-error[.]stl:2:[0-9]+: error:")
  expect(check type-error 1 "" "type-error[.]stl:3:[0-9]+: error: initializer type: expected Count, found Int")
elseif(PROFILE STREQUAL "native")
  expect(run program 0 "42\n" "^$")
else()
  message(FATAL_ERROR "Unknown conformance profile: ${PROFILE}")
endif()
